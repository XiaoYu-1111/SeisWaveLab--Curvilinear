"""Estimate saved first-arrival queue costs from completed same-size native runs.
No solver is launched; uncertainty bands are engineering margins, not CIs.
"""
import sys
sys.dont_write_bytecode=True
import argparse,csv,datetime as dt,json,math,statistics
from pathlib import Path

def predict(root):
    root=root.resolve()
    assert root.is_relative_to(Path(__file__).resolve().parents[2]/'out')
    plan=json.loads((root/'plan.json').read_text(encoding='utf-8'))
    cases=[e for e in plan['cases'] if e['stage']=='pilot']
    samples=[]
    for e in cases:
        if e['state']!='complete':continue
        s=json.loads((Path(e['output'])/'status.json').read_text())
        wall=(dt.datetime.fromisoformat(e['finished'])-dt.datetime.fromisoformat(e['started'])).total_seconds()
        # Exclude long external delays from I/O overhead calibration.
        if not s['elapsed_s']<=wall<=s['elapsed_s']*1.1:wall=s['elapsed_s']
        overhead=max(0,wall-s['mean_step_ms']*.001*s['total_steps'])
        samples.append(dict(case=e['id'],ms=s['mean_step_ms'],overhead_s=overhead,wall_s=wall,
                            nx=e['width']/e['spacing']+1,nz=e['depth']/e['spacing']+1,
                            precision=e['precision']))
    assert samples,'No completed scientific cases for calibration'
    per_step=statistics.median(s['ms'] for s in samples)
    overhead=statistics.median(s['overhead_s'] for s in samples)
    rows=[]
    for e in cases:
        assert all(e['width']/e['spacing']+1==s['nx'] and e['depth']/e['spacing']+1==s['nz'] and e['precision']==s['precision'] for s in samples)
        # All configurations here are flat, elastic, same 100m CPML, CFL=.5;
        # waveDt is restrictive. Native completed cases verify this model.
        vmax=max(4600,e['vp']);step=math.ceil(e['duration']*vmax*math.sqrt(2)/(.5*e['spacing']))
        expected=step*per_step*.001+overhead
        actual=None;remaining=expected;observed_steps=0
        status_file=Path(e['output'])/'status.json'
        if status_file.exists():
            status=json.loads(status_file.read_text())
            assert status['total_steps']==step,'Native step count disagrees with prediction'
            observed_steps=status['step']
            if e['state']=='complete':
                actual=next(s['wall_s'] for s in samples if s['case']==e['id']);remaining=0
            elif e['state']=='running':
                speed=status['mean_step_ms'] if observed_steps>=1000 else per_step
                remaining=max(0,step-observed_steps)*speed*.001+overhead
        rows.append(dict(model=e['id'],state=e['state'],h_m=e['h'],vp_m_s=e['vp'],max_vp_m_s=vmax,
                         expected_steps=step,estimated_total_min=expected/60,
                         low_min=.85*expected/60,high_min=1.15*expected/60,
                         actual_total_min=None if actual is None else actual/60,
                         observed_steps=observed_steps,estimated_remaining_min=remaining/60))
    now=dt.datetime.now(dt.timezone(dt.timedelta(hours=8)))
    remaining=sum(r['estimated_remaining_min'] for r in rows)*60
    result=dict(generated=now.isoformat(timespec='seconds'),calibration=samples,
                median_step_ms=per_step,median_io_validation_overhead_s=overhead,
                completed=sum(e['state']=='complete' for e in cases),total=len(cases),
                remaining_h=remaining/3600,remaining_low_h=.85*remaining/3600,remaining_high_h=1.15*remaining/3600,
                estimated_finish=(now+dt.timedelta(seconds=remaining)).isoformat(timespec='minutes'),
                caveat='±15% workload margin, not statistical CI; assumes serial uninterrupted runs and similar GPU performance',models=rows)
    output=root/'analysis'
    (output/'runtime_estimate.json').write_text(json.dumps(result,ensure_ascii=False,indent=2),encoding='utf-8')
    with (output/'runtime_estimate.csv').open('w',encoding='utf-8-sig',newline='') as f:
        w=csv.DictWriter(f,fieldnames=list(rows[0]));w.writeheader();w.writerows(rows)
    table='\n'.join(f"| {r['model']} | {r['state']} | {r['expected_steps']} | {r['estimated_total_min']:.1f} | {r['low_min']:.0f}–{r['high_min']:.0f} | "+
                    (f"{r['actual_total_min']:.1f}" if r['actual_total_min'] is not None else '—')+' |' for r in rows)
    text=f'''# 初至模型计算耗时预测

更新时间：{result['generated']}（北京时间）。已完成主模型 {result['completed']}/{result['total']}，本表不包含已完成的4个局部资格算例。

依据：相同10 km×2 km、1 m网格、FP32、30 Hz爆炸矩源、地表接收、20 m源深、3 s记录，已完成主模型实测校准。计算耗时包括模型/波场/记录导出，并估计完整性校验开销；不含用户暂停或休眠等待。

实测每步中位数 {per_step:.3f} ms，导出/校验等开销约 {overhead:.1f} s/组。最大Vp≤4600 m/s时预计39033步；Vp=5000 m/s时预计42427步。网格和节点数相同，后者多约8.7%的时间步。预测由现有原生步数交叉检查，不重新运行正演。

| 模型 | 状态 | 预计总步数 | 单组预计 min | 参考范围 min | 已完成实测 min |
|---|---|---:|---:|---:|---:|
{table}

队列剩余约 **{result['remaining_h']:.1f}小时**，参考范围 **{result['remaining_low_h']:.1f}–{result['remaining_high_h']:.1f}小时**；若不中断，点估计结束时间为 **{result['estimated_finish']}**。

±15%是工程余量，不是统计置信区间。显卡降频、其他任务占用、磁盘I/O、暂停及异常会改变耗时；当前模型计算超过1000步后采用其实测步速估计本组剩余时间，其余排队模型继续使用已完成两组的中位步速。状态和剩余时间为生成时快照，重新执行工具即可更新。
'''
    (output/'各模型耗时预测.md').write_text(text,encoding='utf-8')
    print(json.dumps({k:v for k,v in result.items() if k not in ['models','calibration']},ensure_ascii=False))

if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('--root',type=Path,required=True);a=p.parse_args();predict(a.root)
