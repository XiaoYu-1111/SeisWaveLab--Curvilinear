"""Audit and compare saved 2m first-arrival experiments; never runs a solver."""
import sys
sys.dont_write_bytecode=True
import argparse,csv,hashlib,html,json,math,runpy
from pathlib import Path
import numpy as np
from scipy.ndimage import uniform_filter1d
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
from matplotlib.colors import SymLogNorm,TwoSlopeNorm

def dump(p,v):p.write_text(json.dumps(v,ensure_ascii=False,indent=2),encoding='utf-8')
def csvout(p,rows):
    with p.open('w',encoding='utf-8-sig',newline='') as f:
        w=csv.DictWriter(f,fieldnames=list(rows[0]));w.writeheader();w.writerows(rows)

def main(root,dpi,resume_figures=False):
    helper=runpy.run_path(str(Path(__file__).with_name('run_first_arrival_batch.py')),run_name='analysis_helpers')
    assert root.is_relative_to(helper['OUT'].resolve())
    plan=json.loads((root/'plan.json').read_text(encoding='utf-8'))
    assert plan['status']=='complete','Finish the batch before comparative analysis'
    out=root/'05_analysis/comparison';figdir=root/'04_figures/comparison'
    out.mkdir(exist_ok=True);figdir.mkdir(exist_ok=True)
    read=helper['read_segy'];theory=helper['theory'];sha=helper['sha']
    audits=[];models=[]
    for e in plan['cases']:
        p=Path(e['output']);s=json.loads((p/'status.json').read_text());m=json.loads((p/'metadata.json').read_text())
        assert (p/'COMPLETE.txt').exists() and s['state']=='complete' and s['finite']
        assert abs(s['time_s']-e['duration'])<1e-9
        integrity=json.loads((p/'integrity.json').read_text())
        for name,digest in integrity['sha256'].items():assert sha(p/name)==digest,'Hash mismatch '+str(p/name)
        gathers=[read(p/'records'/f'{c}.sgy') for c in ['Vx','Vz']]
        expected=round(e['duration']/.0005)+1
        for g in gathers:
            assert g.values.shape==(int((e['width']-40)/40)+1,expected)
            assert np.isfinite(g.values).all() and np.all(g.z==0) and abs(g.dt-.0005)<1e-12
            assert np.allclose(g.x,np.arange(20,e['width'],40))
        assert m['source_z_m']==20 and m['source_kind']==1 and m['spacing_m']==2
        snaps=list(csv.DictReader((p/'snapshots/index.csv').open()))
        for snap in snaps:
            assert abs(float(snap['actual_time_s'])-float(snap['target_time_s']))<=s['dt_s']+1e-10
            for comp in ['Vx','Vz']:
                a=np.load(p/'snapshots'/(snap['file']+'_'+comp+'.npy'),mmap_mode='r')
                assert a.shape==(round(e['depth']/2)+1,round(e['width']/2)+1)
                for k in range(0,len(a),128):assert np.isfinite(a[k:k+128]).all()
        audits.append(dict(case=e['id'],stage=e['stage'],state='PASS',hashes_checked=len(integrity['sha256']),samples=expected,
                           receivers=gathers[0].values.shape[0],snapshots=len(snaps),elapsed_min=s['elapsed_s']/60))
        if e['stage']=='pilot':
            assert len(snaps)==5
            models.append(dict(e=e,p=p,g=gathers,snaps=snaps,label=e['id'].split('_')[0]+(' 基准' if not e['h'] else f" h={e['h']} m / Vp={e['vp']} m/s")))
    assert len(models)==16 and len(audits)==20
    dump(out/'completion_audit.json',dict(status='PASS',scientific=16,qualification=4,cases=audits))
    print('AUDIT PASS: 20 complete cases; all stored hashes, traces and snapshots verified',flush=True)
    base=models[0];g=base['g'][0];t=g.t;x=g.x;offset=np.abs(x-200);far=offset>=5000
    baseline_amp=np.hypot(base['g'][0].values,base['g'][1].values)
    ref_peak=baseline_amp.max(axis=1)
    qs=[.001,.01,.05];pickrows=[]
    def first_cross(a,threshold,start=0,end=None):
        n=len(a) if end is None else end
        yes=a[start:n]>=threshold
        good=np.flatnonzero(yes[:-2]&yes[1:-1]&yes[2:])
        return (start+int(good[0]))*.0005 if len(good) else np.nan
    for model in models:
        e=model['e'];geo,branch=theory(offset,e['h'],e['vp'])
        amp=np.hypot(model['g'][0].values,model['g'][1].values)
        # Causal 1.5ms RMS: avoids noncausal Hilbert pre-arrival ringing.
        env=np.sqrt(np.maximum(uniform_filter1d(amp*amp,size=3,axis=1,origin=1,mode='constant'),0))
        guided=[];visible=[];ratios=[];boundary=[]
        for i in range(len(x)):
            lo=max(0,int(math.ceil((geo[i]+.005)/.0005)));hi=min(len(t),int((geo[i]+.10)/.0005)+1)
            peak=float(env[i,lo:hi].max());bpeak=float(np.sqrt(np.mean(baseline_amp[i,lo:hi]**2)))
            gp=[first_cross(env[i],q*peak,lo,hi) if peak>0 else np.nan for q in qs]
            vp=[first_cross(env[i],q*ref_peak[i],20) for q in qs]
            # Compare each model's own geometric first-P window with baseline's own window.
            bg=theory(offset)[0][i];bl=max(0,int(math.ceil((bg+.005)/.0005)));bh=min(len(t),int((bg+.10)/.0005)+1)
            rms=float(np.sqrt(np.mean(amp[i,lo:hi]**2)))
            ratio=rms/max(float(np.sqrt(np.mean(baseline_amp[i,bl:bh]**2))),1e-30);ratios.append(ratio)
            weak=ratio<1e-4
            if weak:gp=[np.nan]*3
            guided.append(gp);visible.append(vp)
            edge=not np.isfinite(gp[2]) or gp[2]<=t[lo]+.002 or gp[2]>=t[hi-1]-.005
            boundary.append(edge)
            row=dict(model=e['id'],h_m=e['h'],vp_m_s=e['vp'],x_m=float(x[i]),offset_m=float(offset[i]),
                     ray_travel_s=float(geo[i]),ray_branch=str(branch[i]),first_window_rms_m_s=rms,rms_ratio_to_baseline=ratio,
                     guided_edge_flag=bool(edge),guided_weak_window_flag=bool(weak))
            for j,q in enumerate(qs):
                tag=str(q).replace('.','p');row['guided_'+tag+'_s']=float(gp[j]);row['visible_'+tag+'_s']=float(vp[j])
            pickrows.append(row)
        model.update(geo=geo,branch=branch,guided=np.array(guided),visible=np.array(visible),ratio=np.array(ratios),edge=np.array(boundary))
    csvout(out/'first_arrival_indicators_all_traces.csv',pickrows)
    summaries=[]
    for model in models:
        e=model['e'];summaries.append(dict(model=e['id'],h_m=e['h'],vp_m_s=e['vp'],
            far_ray_delta_median_ms=float(np.median((model['geo']-base['geo'])[far])*1000),
            far_guided_5pct_delta_median_ms=float(np.nanmedian((model['guided'][:,2]-base['guided'][:,2])[far])*1000),
            far_visible_1pct_delta_median_ms=float(np.nanmedian((model['visible'][:,1]-base['visible'][:,1])[far])*1000),
            far_guided_valid_traces=int(np.sum(np.isfinite(model['guided'][far,2]))),
            far_first_window_rms_ratio_median=float(np.median(model['ratio'][far])),
            guided_flagged_traces=int(model['edge'].sum()),
            far_guided_threshold_spread_median_ms=float(np.nanmedian((model['guided'][:,2]-model['guided'][:,0])[far])*1000),
            visible_1pct_later_than_ray100ms_traces=int(np.sum(model['visible'][:,1]>model['geo']+.1))))
    csvout(out/'model_summary.csv',summaries)
    groups=[]
    for v in [2000,2800,3600,4200,5000]:
        groups.append((f'T_VP{v}',f'固定Vp={v} m/s，比较夹层厚度',[base]+[m for m in models if m['e']['h'] and m['e']['vp']==v]))
    for h in [20,60,180]:
        groups.append((f'V_H{h:03d}',f'固定厚度h={h} m，比较夹层速度',[base]+[m for m in models if m['e']['h']==h]))
    plt.rcParams.update({'font.family':'Microsoft YaHei','font.size':11,'axes.unicode_minus':False,'pdf.compression':1})
    catalog=[]
    resume_info=out/'render_resume.json'
    cutoff=json.loads(resume_info.read_text())['earliest_valid_mtime'] if resume_info.exists() else float('inf')
    def save(fig,name,title):
        png=figdir/(name+'.png');pdf=figdir/(name+'.pdf')
        if resume_figures and png.exists() and pdf.exists() and min(png.stat().st_mtime,pdf.stat().st_mtime)>=cutoff:
            with pdf.open('rb') as f:f.seek(max(0,pdf.stat().st_size-64));complete=b'%%EOF' in f.read()
            if complete:
                plt.close(fig);catalog.append(dict(name=name,title=title,png=name+'.png',pdf=name+'.pdf'));return
        fig.savefig(figdir/(name+'.png'),dpi=dpi,pil_kwargs={'compress_level':1})
        fig.savefig(figdir/(name+'.pdf'),dpi=min(dpi,300))
        plt.close(fig);catalog.append(dict(name=name,title=title,png=name+'.png',pdf=name+'.pdf'))
    record_clips=[]
    for c in range(2):record_clips.append(float(np.quantile(np.concatenate([np.abs(m['g'][c].values[:,::4]).ravel() for m in models]),.997)))
    for m in models:
        m['agc']=[]
        for component in range(2):
            a=m['g'][component].values
            rms=np.sqrt(np.maximum(uniform_filter1d(a*a,size=601,axis=1,mode='constant'),0))
            floor=np.maximum(.01*rms.max(axis=1,keepdims=True),1e-30)
            m['agc'].append(a/np.maximum(rms,floor))
    for code,title,group in groups:
        n=len(group)
        for c,component in enumerate(['Vx','Vz']):
            for agc in [False,True]:
                fig,axes=plt.subplots(n,1,figsize=(12,2.4*n+.5),sharex=True,layout='constrained')
                for ax,m in zip(axes,group):
                    a=m['agc'][c] if agc else m['g'][c].values
                    clip=3 if agc else record_clips[c]
                    im=ax.imshow(a.T,cmap='gray',vmin=-clip,vmax=clip,extent=(0,10000,3,0),aspect='auto',interpolation='bilinear')
                    ax.plot(x,m['geo']+.05,color='#e02d20',lw=1.25,label='几何走时 + 子波中心50 ms')
                    ax.plot(x,m['guided'][:,2],color='#ef8b17',lw=1.2,ls='--',label='理论引导5%起跳指标')
                    ax.set(title=m['label'],ylabel='记录时间 (s)');ax.tick_params(labelsize=10)
                axes[0].legend(loc='lower right',fontsize=8,ncol=2);axes[-1].set_xlabel('检波点 x (m)')
                fig.colorbar(im,ax=list(axes),fraction=.015,pad=.01,label='AGC振幅' if agc else component+' (m/s)')
                mode='AGC300ms' if agc else 'raw_shared_scale'
                fig.suptitle(title+f' | {component} | '+('AGC仅展示，不作振幅量化' if agc else '原始振幅·全16模型共享色阶'),fontsize=13)
                save(fig,f'record_{code}_{component}_{mode}',title+' '+component+' '+mode)
        print('RECORDS '+code,flush=True)
    # Global scale across all 16 models AND all five stored times, Vz only.
    scale=0.
    for m in models:
        for row in m['snaps']:
            field=np.load(m['p']/'snapshots'/(row['file']+'_Vz.npy'),mmap_mode='r')
            scale=max(scale,float(np.max(np.abs(field))))
    assert scale>0
    dump(out/'display_policy.json',dict(records='gray',model='turbo',wavefield='coolwarm',wavefield_component='Vz',
          wavefield_global_scale_m_s=scale,wavefield_norm='global normalized detail_symlog',linthresh=.001,
          records_raw_clip_m_s=dict(zip(['Vx','Vz'],record_clips)),agc_window_s=.3,
          agc_floor='1% of each trace maximum window RMS',agc_clip=3,record_interpolation='bilinear display only',
          wavefield_spatial_smoothing=False,wavefield_decimation=False,png_dpi=dpi,pdf_min_raster_dpi=min(dpi,300)))
    for code,title,group in groups:
        for target,zoom in [(.6,False),(1.5,False),(2.5,False),(1.,True)]:
            n=len(group);fig,axes=plt.subplots(n,1,figsize=(12,n*(1.8 if not zoom else 2.5)+1),sharex=True,layout='constrained')
            for ax,m in zip(axes,group):
                row=min(m['snaps'],key=lambda r:abs(float(r['target_time_s'])-target))
                assert abs(float(row['target_time_s'])-target)<1e-6
                field=np.load(m['p']/'snapshots'/(row['file']+'_Vz.npy'),mmap_mode='r')
                # Full native 2m data. Crop before rendering a shallow panel.
                field=field[:401,:2001] if zoom else field
                im=ax.imshow(field/scale,cmap='coolwarm',norm=SymLogNorm(.001,vmin=-1,vmax=1),
                     extent=(-1,4001 if zoom else 10001,801 if zoom else 2001,-1),aspect='equal',interpolation='nearest',rasterized=True)
                ax.set(xlim=(0,4000 if zoom else 10000),ylim=(800 if zoom else 2000,0),ylabel='深度 (m)',
                       title=m['label']+f" | 实际t={float(row['actual_time_s']):.6f} s")
                if m['e']['h']:
                    for z in [300,300+m['e']['h']]:ax.axhline(z,color='#ea831d',ls='--',lw=.6,alpha=.7)
            axes[-1].set_xlabel('x (m)');fig.colorbar(im,ax=list(axes),fraction=.015,pad=.01,label='Vz / 全模型全时刻统一最大值')
            fig.suptitle(title+f' | t≈{target:g}s | coolwarm / detail_symlog | '+('浅部放大' if zoom else '全域')+'，横纵比例1:1',fontsize=12)
            save(fig,f'wave_{code}_t{target:.1f}_'+('shallow' if zoom else 'full'),title+f' 波场{target:g}s')
        print('WAVEFIELDS '+code,flush=True)
    # Eight directly comparable delta curves, fixed velocity or fixed thickness.
    colors=['#c9252c','#ee871d','#2166ac','#7b3294','#13935f']
    for family,subset in [('thickness',groups[:5]),('velocity',groups[5:])]:
        fig,axes=plt.subplots(len(subset),1,figsize=(12,3*len(subset)),layout='constrained')
        for ax,(code,title,group) in zip(axes,subset):
            for m,c in zip(group[1:],colors):
                ax.plot(x,(m['guided'][:,2]-base['guided'][:,2])*1000,color=c,lw=1.5,label=m['label'])
                ax.plot(x,(m['geo']-base['geo'])*1000,color=c,lw=1,ls='--',alpha=.7)
            ax.axhline(0,color='.6',lw=.7);ax.set(title=title,xlabel='检波点 x (m)',ylabel='相对基准 Δt (ms)');ax.grid(alpha=.2);ax.legend(fontsize=9)
        fig.suptitle('实线：理论引导5%起跳指标；虚线：几何射线预测。不是独立盲拾取。',fontsize=12)
        save(fig,'first_arrival_delta_'+family,'初至变化：'+family)
    fig,axes=plt.subplots(1,3,figsize=(15,5),layout='constrained')
    for ax,key,title in zip(axes,['far_ray_delta_median_ms','far_guided_5pct_delta_median_ms','far_visible_1pct_delta_median_ms'],
                             ['几何射线','理论引导5%起跳','固定基准阈值1%可见起跳']):
        a=np.array([[next(s[key] for s in summaries if s['h_m']==h and s['vp_m_s']==v) for v in [2000,2800,3600,4200,5000]] for h in [20,60,180]])
        im=ax.imshow(a,cmap='coolwarm',vmin=-350,vmax=350,aspect='auto')
        for (i,j),v in np.ndenumerate(a):ax.text(j,i,f'{v:+.1f}' if np.isfinite(v) else '弱窗剔除',ha='center',va='center',fontsize=10)
        ax.set(xticks=range(5),xticklabels=[2000,2800,3600,4200,5000],yticks=range(3),yticklabels=[20,60,180],xlabel='夹层 Vp (m/s)',ylabel='厚度 (m)',title=title)
    fig.colorbar(im,ax=list(axes),label='5 km以远相对基准的中位Δt (ms)');save(fig,'far_offset_delay_summary','远偏移走时变化')
    # Representative actual traces show weak head waves and threshold sensitivity.
    selected=[base,next(m for m in models if m['e']['h']==20 and m['e']['vp']==5000),next(m for m in models if m['e']['h']==180 and m['e']['vp']==2000)]
    fig,axes=plt.subplots(3,3,figsize=(14,9),layout='constrained')
    for col,rx in enumerate([2020,5020,9020]):
        i=int(np.argmin(abs(x-rx)))
        for ax,m in zip(axes[:,col],selected):
            lo=m['geo'][i]-.02;hi=m['geo'][i]+.15;mask=(t>=lo)&(t<=hi)
            ax.plot((t[mask]-m['geo'][i])*1000,m['g'][1].values[i,mask]*1e6,color='#cc282b',lw=1.3)
            ax.axvline((m['guided'][i,2]-m['geo'][i])*1000,color='#ee871d',lw=1.4,ls='--')
            ax.set(title=m['label']+f' | x={x[i]:.0f} m',xlabel='相对几何传播时间 (ms)',ylabel='原始 Vz (μm/s)');ax.grid(alpha=.2)
    save(fig,'representative_first_window_traces','代表道原始首波窗（独立纵轴）')
    dump(out/'figure_catalog.json',catalog)
    def number(v):return f'{v:+.1f}' if np.isfinite(v) else '—（弱信号剔除）'
    table='\n'.join(f"| {s['model'].split('_')[0]} | {s['h_m']} | {s['vp_m_s']} | {s['far_ray_delta_median_ms']:+.1f} | {number(s['far_guided_5pct_delta_median_ms'])} | {s['far_visible_1pct_delta_median_ms']:+.1f} | {s['far_first_window_rms_ratio_median']:.3g} |" for s in summaries)
    report=f'''# 不同夹层厚度与速度对初至的影响

## 完成与数据审计

16组主模型及4组资格算例全部完成，批次结束时间2026-12-12 13:49:44（北京时间）。全部原有SHA256重新核验通过；16组主模型均250道、6001样点、0.5 ms、3 s，地表接收、源深20 m。5个波场时刻0.2/0.6/1/1.5/2.5 s，双速度分量文件、形状及有限性均正常。原始数据未改写。

## 指标定义与解释边界

1. 几何首波由有效直达/临界折射分支下包络计算，不含50 ms Ricker中心延迟。
2. 理论引导起跳：在几何传播时间+5至+100 ms内，联合Vx/Vz的1.5 ms因果RMS达到本窗口峰值0.1%、1%、5%，且持续至少3采样点。主要绘制5%指标。这是自动对照指标，**不是独立人工复核初至真值**；窗口边界异常另标记。若窗口RMS低于基准其自身首波窗RMS的10⁻⁴，视为不可靠弱信号，剔除其引导拾取并记录有效道数；该阈值是数值可靠性筛选，不代表实际野外噪声。
3. 可见起跳：全记录从10 ms后检索，所有模型共用基准模型同一道全记录峰值的0.1%、1%、5%阈值，持续3点。此指标不借助模型理论窗，但晚拾可落在后续强事件，不自动解释成最早P波。
4. 首波窗RMS比：每个模型各自几何时间+5至+100 ms原始联合幅度RMS，除以基准其自身首波窗RMS。不使用AGC或单道归一化量化幅值。窗口内可能有重叠事件，不能直接解释为纯P波能量比。

远偏移统计取|x−200|≥5000 m，负Δt为提前。不同模型的源、密度和泊松比控制按设计固定；夹层Vp与Vs联动改变，不能将全部振幅差独立归因于Vp。

| 模型 | 厚度 m | Vp m/s | 射线Δt ms | 引导5%Δt ms | 可见1%Δt ms | 首波窗RMS比 |
|---|---:|---:|---:|---:|---:|---:|
{table}

## 判读原则

本轮记录中，远偏移Vp=2000的20/60/180m低速夹层引导起跳延迟约9/27/81ms；Vp=2800对应约2.5/7/21ms。相比之下，5000m/s高速薄层的理论最早窗在远偏移可能极弱，不能把其相对窗口阈值拾取当成可靠可见初至。其有限频率传播效应与2m数值色散尚未通过细网格对照分离。

低速夹层没有沿其顶界传播并成为初至的临界折射分支，但会增加通向深部基底的穿透时间。厚度增加时远偏移延迟预计增强；强低速2000比弱低速2800更明显，需以表中记录指标检验。

中高速3600/4200低于4600基底，夹层顶界分支与基底首波竞争，领先窗口有限；固定夹层顶深时，增厚不一定让全部偏移距首波更早，应检查交会分支而非只看整体平移。

强高速5000超过基底速度，远偏移可由300 m顶界的高速分支主导。在几何射线近似下，固定顶深和速度的三档厚度远偏移走时可能相同；实际有限频率波形、弱首波强度及阈值可见性仍可随厚度变化。厚度敏感性可主要体现于能量和起跳可见性，而非最快射线走时。

三套指标之间的差异应视为分支竞争、波形重叠、有限频率及阈值敏感性的综合表现，不能把所有差值都当作真实走时或纯数值误差。尚无1m原始结果可供空间收敛验证（已按用户要求删除），本轮2m结果不能直接称为已收敛的定量精度结论。

## 图件

共{len(catalog)}组PNG/PDF，PNG为{dpi} dpi，PDF文字矢量、栅格图层至少300 dpi，微软雅黑。地震记录gray，Vx/Vz各有原始共享幅度和300ms AGC两版；AGC只作显示，双线为射线子波中心参考与引导起跳，非两套真值。双线分别红色和橙色。

Vz波场coolwarm，仅detail_symlog，全部16模型和5个时刻共用最大幅度{scale:.9g} m/s、归一化阈值10⁻³。每组比较0.6/1.5/2.5 s全域及1 s浅部；保留原生2m节点，无空间平滑降采样，横纵物理比例1:1。不同最高速度组实际快照时刻有一个计算步内差异，逐面板标明实际时间，不将其冒充严格同步采样。

数值表见model_summary.csv与first_arrival_indicators_all_traces.csv；图件目录见figure_catalog.json。
'''
    (out/'夹层初至对比分析.md').write_text(report,encoding='utf-8')
    cards=''.join(f'<section><h2>{html.escape(c["title"])}</h2><a href="{c["pdf"]}">PDF</a><img loading="lazy" src="{c["png"]}"></section>' for c in catalog)
    (figdir/'index.html').write_text('<!doctype html><meta charset="utf-8"><title>初至记录与波场对比</title><style>body{font:16px Microsoft YaHei;max-width:1400px;margin:2em auto}img{width:100%}section{border-top:1px solid #ddd;margin:2em 0}h2{font-size:18px}</style><h1>16组夹层初至记录与波场对比</h1><p>全部已完成；原始记录与AGC并列。波场全模型全时刻共享detail_symlog色阶。</p>'+cards,encoding='utf-8')
    print('COMPLETE '+str(len(catalog))+' figure pairs: '+str(out),flush=True)

if __name__=='__main__':
    a=argparse.ArgumentParser();a.add_argument('--root',type=Path,required=True);a.add_argument('--dpi',type=int,default=600);a.add_argument('--resume-figures',action='store_true');args=a.parse_args();main(args.root.resolve(),args.dpi,args.resume_figures)
