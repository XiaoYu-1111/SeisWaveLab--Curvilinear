"""Finite exploratory batch, one GPU process at a time; no GUI automation.

prepare writes explicit configurations; run executes that exact saved plan.
Raw scientific cases are not certified as grid converged by this controller.
"""
import sys
sys.dont_write_bytecode = True
import argparse, csv, ctypes, datetime, hashlib, json, math, os, shutil, subprocess, time
from pathlib import Path
import numpy as np
REPO=Path(__file__).resolve().parents[1]
WORK=REPO.parent
OUT=WORK/'out'
EXE=OUT/'bin/Release/seis2d_first_arrival.exe'
sys.path.insert(0,str(REPO/'tools/seismic_plotting'))
from seisplot.io import read_segy

def now(): return datetime.datetime.now(datetime.timezone(datetime.timedelta(hours=8))).isoformat(timespec='seconds')
def write(p,v):
    p=Path(p); tmp=p.with_suffix(p.suffix+'.pending')
    tmp.write_text(json.dumps(v,ensure_ascii=False,indent=2),encoding='utf-8')
    os.replace(tmp,p)
def sha(p):
    h=hashlib.sha256()
    with Path(p).open('rb') as f:
        for b in iter(lambda:f.read(4*1024*1024),b''): h.update(b)
    return h.hexdigest()
def layer_list(h=0,v=3200,depth=2000):
    a=[(60,1600,800,1800),(140,2400,1300,2100),(100,3200,3200/math.sqrt(3),2300)]
    if h:a.append((h,v,v/math.sqrt(3),2300))
    a.extend([(300-h,3200,3200/math.sqrt(3),2300),(0,4600,2600,2550)])
    return a
def theory(x,h=0,v=3200):
    a=layer_list(h,v);ts=[np.sqrt(x*x+20**2)/1600]
    branches=['direct_P'];z=0
    for j,(th,vj,_,_) in enumerate(a):
        if j and vj>max(row[1] for row in a[:j]):
            d=[2*row[0] for row in a[:j]];d[0]-=20
            ti=sum(D*math.sqrt(1/row[1]**2-1/vj**2) for D,row in zip(d,a[:j]))
            xc=sum(D*row[1]/math.sqrt(vj*vj-row[1]**2) for D,row in zip(d,a[:j]))
            ts.append(np.where(x>=xc,ti+x/vj,np.inf));branches.append(f'head_z{z}_v{vj}')
        z+=th
    ts=np.array(ts);ix=ts.argmin(axis=0)
    return ts.min(axis=0),np.array(branches)[ix]
def cfg(e,terrain):
    count=int((e['width']-40)/40)+1
    lines=['FIRST_ARRIVAL 1','id '+e['id'],f"grid {e['width']} {e['depth']} {e['spacing']}",
           f"time 30 {e['duration']} 0.5 0.5",f"precision {e['precision']}",
           'source 200 20 2000000 0 0',f'receivers 20 {count} 40 0',
           f'terrain {terrain.as_posix()} 0 100','layers '+str(len(layer_list(e['h'],e['vp'])))]
    lines+=[' '.join(map(str,(*row,100,60))) for row in layer_list(e['h'],e['vp'])]
    snaps=[t for t in [.2,.6,1.,1.5,2.5] if t<=e['duration']]
    if e['width']<10000:snaps=[e['duration']]
    lines+=['attenuation 0 3 6 90 30',f"boundary {e['pml']} 1e-6 3 30",
            'snapshots '+str(len(snaps))+' '+' '.join(map(str,snaps)),'probes 0 400 100 10 0']
    return '\n'.join(lines)+'\n'
def verify_inputs(root, plan, cases=None):
    """Fail before starting a solver or modifying a previously prepared matrix."""
    if sha(EXE) != plan['exe_sha256']:
        raise ValueError('Executable changed since preparation')
    terrain = root/'configs/flat.csv'
    if 'terrain_sha256' in plan:
        if sha(terrain) != plan['terrain_sha256']:
            raise ValueError('Terrain changed since preparation')
    elif terrain.read_text(encoding='ascii') != 'x_m,elevation_m\n0,0\n10000,0\n':
        raise ValueError('Legacy plan does not use the expected flat terrain')
    for e in (plan['cases'] if cases is None else cases):
        path = Path(e['config'])
        if path.resolve() != (root/'configs'/f"{e['id']}.cfg").resolve():
            raise ValueError('Unexpected configuration path for ' + e['id'])
        if 'config_sha256' in e:
            valid = sha(path) == e['config_sha256']
        else:
            # Old plans have no baseline hash. Check against the saved case
            # parameters instead of silently certifying arbitrary current bytes.
            valid = 'terrain_sha256' not in plan and path.read_text(encoding='utf-8') == cfg(e, terrain)
        if not valid:
            raise ValueError('Configuration changed: '+e['id'])

def prepare(root):
    if root.exists() and any(root.iterdir()):raise FileExistsError('Refusing to replace an existing batch')
    for d in ['configs','logs','preflight','qualification','pilot','analysis','figures','source']:(root/d).mkdir(parents=True)
    terrain=root/'configs/flat.csv';terrain.write_text('x_m,elevation_m\n0,0\n10000,0\n',encoding='ascii')
    cases=[]
    def add(id,stage,h=0,vp=3200,width=10000,depth=2000,duration=3,precision=32,pml=100,spacing=1):
        e=dict(id=id,stage=stage,h=h,vp=vp,width=width,depth=depth,duration=duration,precision=precision,pml=pml,spacing=spacing,state='queued')
        e['config']=str(root/'configs'/f'{id}.cfg');e['output']=str(root/stage/id)
        Path(e['config']).write_text(cfg(e,terrain),encoding='utf-8')
        e['config_sha256'] = sha(e['config'])
        cases.append(e)
    add('Q_B00_FP32','qualification',width=1200,depth=800,duration=.8)
    add('Q_B00_FP64','qualification',width=1200,depth=800,duration=.8,precision=64)
    add('Q_B00_PML100','qualification',width=2000,depth=1200,duration=1.2)
    add('Q_B00_PML200','qualification',width=2000,depth=1200,duration=1.2,pml=200)
    for h in [20,60,180]:add(f'I{h:03d}_V2000_L','pilot',h=h,vp=2000)
    add('B00_L','pilot')
    for h,v in [(20,4200),(180,4200),(60,5000)]:add(f'I{h:03d}_V{v}_L','pilot',h=h,vp=v)
    # Baseline first; the rest remain grouped by scientific variable.
    cases=cases[:4]+[cases[7]]+cases[4:7]+cases[8:]
    source_files=['src/two_d/LoessPilot2D.cpp','include/Seis2D/CurvilinearSolver2D.hpp',
                  'src/two_d/CurvilinearSolver2D.cpp','src/two_d/PointKernels2D.hpp',
                  'src/two_d/CudaEngine2D.cu','src/two_d/MemoryBudget2D.hpp',
                  'tools/run_first_arrival_batch.py','cmake/Targets.cmake']
    for f in source_files:
        dst=root/'source'/f;dst.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(REPO/f,dst)
    write(root/'source/sha256.json',{f:sha(root/'source'/f) for f in source_files})
    def git(*args):
        return subprocess.check_output(['git','-c','safe.directory='+REPO.as_posix(),
                                        '--no-optional-locks',*args],cwd=REPO)
    (root/'source/worktree.patch').write_bytes(git('diff','--no-ext-diff','HEAD'))
    write(root/'source/revision.json',dict(commit=git('rev-parse','HEAD').decode().strip(),
          status=git('status','--porcelain','--untracked-files=all').decode('utf-8',errors='replace').splitlines()))
    plan=dict(status='prepared',created=now(),root=str(root),exe=str(EXE),exe_sha256=sha(EXE),cases=cases,
              terrain_sha256=sha(terrain),controller_sha256=sha(__file__),
              geometry=dict(source_depth_m=20,receiver_depth_m=0,frequency_Hz=30,receiver_spacing_m=40,source_x_m=200),
              data_class='exploratory; numerical precision and boundary gates, not a full mesh convergence certificate',
              plot_colors=dict(model='turbo',seismic='gray',wavefield='coolwarm'))
    write(root/'plan.json',plan)
    x=np.arange(20,10000,40);offset=np.abs(x-200)
    base=theory(offset)[0]
    with (root/'analysis/theoretical_first_arrivals.csv').open('w',newline='',encoding='utf-8-sig') as f:
        w=csv.writer(f);w.writerow(['case','receiver_x_m','offset_m','travel_time_s','ricker_centre_reference_s','branch','delta_to_baseline_ms'])
        for e in cases:
            if e['stage']!='pilot':continue
            t,b=theory(offset,e['h'],e['vp'])
            w.writerows(zip([e['id']]*len(x),x,offset,t,t+.05,b,(t-base)*1000))
    report='''# 初至夹层实验：首批执行参数

日期：2026-12-10。已按用户要求采用 **地表检波器 z=0、震源埋深 20 m**。本批为获授权的先导计算，尚无全网格收敛认证。

## 模型与采集

- 水平地表，二维各向同性弹性 P-SV，10 km×2 km，1 m 网格，10001×2001 逻辑节点。
- 背景：0–60 m 为 Vp/Vs/ρ=1600/800/1800；60–200 m 为 2400/1300/2100；200–600 m 为 3200/1847.52/2300；600 m 以下为 4600/2600/2550（m/s、kg/m³）。
- 夹层顶界固定 300 m，替换 L3；60、200、600 m 背景界面固定。夹层固定 ρ=2300，Vs=Vp/√3。
- 各向同性爆炸矩源 Mxx=Mzz、Mxz=0；每个对角矩分量单位线长矩 2×10⁶ N，不换算实际炸药公斤数。
- 30 Hz Ricker，程序子波中心延迟 50 ms；本批炮位 x=200 m，源深 20 m。二维线源振幅不能直接解释为真实三维球面扩散。
- 检波器 x=20:40:9980 m，共250道，全部 z=0；记录 Vx/Vz，采样0.5 ms，时长3 s（6001样点）。理论最远初至约2.6 s以内，留有子波及后续波形余量。
- 候选主数值精度 FP32；先做同网格同炮检 FP32/FP64 对照。该选择用于8 GB显卡上的探索批次，不将输出CSV中的float64容器误称为FP64计算。
- 外置CPML：左右/底部100 m，目标R=1e-6，κ=3，频率30 Hz，顶界自由表面。先做100/200 m带宽对照。
- CFL=0.5，maxSteps=0跑满记录，实际dt以初始化为准。每个模型独立进程串行运行，结束后释放显存。

## 首批主模型（各1炮，共7炮）

| 模型 | 夹层厚度 m | Vp m/s | 目的 |
|---|---:|---:|---|
| B00_L | 无 | 3200背景 | 基准与初至分支 |
| I020_V2000_L | 20 | 2000 | 薄低速夹层 |
| I060_V2000_L | 60 | 2000 | 低速厚度中档 |
| I180_V2000_L | 180 | 2000 | 厚低速延迟 |
| I020_V4200_L | 20 | 4200 | 薄高速有限频率可见性 |
| I180_V4200_L | 180 | 4200 | 高速厚度对照 |
| I060_V5000_L | 60 | 5000 | 强高速夹层主导远偏移 |

另外4炮数值资格数据与主模型分文件夹存放：1200×800 m精度对照两炮、2000×1200 m边界对照两炮。资格数据不是10 km主模型。

## 输出、检查与停止条件

原始Vx/Vz保存SEG-Y及CSV；保存炮检物理坐标、模型Vp/Vs/密度NPY、波场Vx/Vz NPY、快照实际时间、配置、源码快照和SHA256。标准NPY数组为[z,x]，C顺序，float32；x=i·h，z=k·h，地表z=0，不含吸收带。这样避免大规模ASCII VTS重复坐标占满磁盘。

全域快照0.2、0.6、1.0、1.5、2.5 s。地震记录gray，速度模型turbo，波场coolwarm；波场detail_symlog展示。AGC仅展示，拾取和量化使用原始记录。

控制器先验证同网格FP32/FP64记录联合相对L2≤0.1%；边界对照在理论初至前20 ms至其后80 ms窗口，RMS变化≤1%、互相关时差P95≤0.5 ms。逐炮核查有限性、时长、地表坐标、6001样点与模型/波场形状，生成校验摘要。任何失败停止后续队列，不自动粗化网格、改变速度或缩短记录。

本批沿用程序已有的网格定义爆炸核，所有主模型均1 m、同源核；尚未解决跨网格物理支持一致性，故不宣称完成空间收敛。后续精细定量或论文结论仍需全长网格收敛及有限频率拾取误差评估。

原16模型设计仍作完整矩阵候选；此次先7模型左炮，余下模型、中心炮和反向炮后续根据首批结果扩展。plan.json为本次实际执行清单，batch_status.json为运行状态；不能把prepared/queued误读为已完成。
'''
    (root/'首批实验参数与执行说明.md').write_text(report,encoding='utf-8')
    write(root.parent/'latest_batch.json',dict(root=str(root),plan=str(root/'plan.json'),created=now()))
    return plan

def validate_case(e):
    p=Path(e['output']);status=json.loads((p/'status.json').read_text())
    assert status['state']=='complete' and status['finite']
    assert abs(status['time_s']-e['duration'])<1e-8
    meta=json.loads((p/'metadata.json').read_text())
    assert meta['source_kind']==1 and meta['source_z_m']==20 and meta['receiver_depth_m']==0
    a=read_segy(p/'records/Vx.sgy');b=read_segy(p/'records/Vz.sgy')
    expected=int(round(e['duration']/.0005))+1
    assert a.values.shape==b.values.shape==(int((e['width']-40)/40)+1,expected)
    assert np.isfinite(a.values).all() and np.isfinite(b.values).all()
    assert np.all(a.z==0) and np.all(b.z==0)
    assert np.max(np.abs(b.values))>0
    # Prove named wavefields use the same component convention as SEG-Y.
    geometry=list(csv.DictReader((p/'geometry/receivers.csv').open()))
    assert all(float(r['z_m'])==0 and float(r['source_z_m'])==20 for r in geometry)
    arrays=[]
    for f in sorted(p.rglob('*.npy')):
        data=np.load(f,mmap_mode='r')
        assert data.shape==(int(e['depth']/e['spacing'])+1,int(e['width']/e['spacing'])+1)
        for k in range(0,data.shape[0],128):assert np.isfinite(data[k:k+128]).all()
        arrays.append(dict(file=str(f.relative_to(p)),shape=list(data.shape)))
    for row in csv.DictReader((p/'snapshots/index.csv').open()):
        assert abs(float(row['actual_time_s'])-float(row['target_time_s']))<=status['dt_s']+1e-9
        if abs(float(row['target_time_s'])-e['duration'])<1e-8:
            for comp,g in [('Vx',a),('Vz',b)]:
                f=np.load(p/'snapshots'/(row['file']+'_'+comp+'.npy'),mmap_mode='r')
                ix=np.rint(g.x/e['spacing']).astype(int)
                assert np.allclose(f[0,ix],g.values[:,-1],rtol=2e-4,atol=np.max(np.abs(g.values))*1e-8)
    hashes={str(f.relative_to(p)):sha(f) for f in sorted(p.rglob('*')) if f.is_file() and f.name!='integrity.json'}
    result=dict(state='PASS',arrays=arrays,samples=expected,receiver_count=len(geometry),sha256=hashes,
                precision=meta['precision'],surface_receiver_z_m=0,source_depth_m=20)
    write(p/'integrity.json',result)
    return dict(samples=expected,receivers=len(geometry),elapsed_s=status['elapsed_s'],mean_step_ms=status['mean_step_ms'])

def gate(root,precision=False):
    if precision:names=['Q_B00_FP32','Q_B00_FP64']
    else:names=['Q_B00_PML100','Q_B00_PML200']
    saved_plan=json.loads((root/'plan.json').read_text(encoding='utf-8'))
    outputs={e['id']:Path(e['output']) for e in saved_plan['cases']}
    analysis=root/saved_plan.get('layout',{}).get('analysis','analysis')
    aa=[]
    for name in names:
        aa.append([read_segy(outputs[name]/'records'/f'{c}.sgy') for c in ['Vx','Vz']])
    a=np.stack([v.values for v in aa[0]],axis=-1);b=np.stack([v.values for v in aa[1]],axis=-1)
    if precision:
        l2=float(np.linalg.norm(a-b)/np.linalg.norm(b));passed=l2<=.001
        result=dict(passed=bool(passed),relative_l2=l2,threshold=.001)
    else:
        g=aa[0][0];t0=theory(np.abs(g.x-200))[0]+.05
        changes=[];lags=[]
        for i,x in enumerate(g.x):
            if abs(x-200)<100:continue
            mask=(g.t>=t0[i]-.02)&(g.t<=t0[i]+.08)
            ar=a[i,mask];br=b[i,mask]
            na=np.linalg.norm(ar);nb=np.linalg.norm(br)
            if nb<1e-15:continue
            changes.append(abs(na/nb-1))
            c=sum(np.correlate(ar[:,j],br[:,j],'full') for j in range(2))
            lags.append((c.argmax()-(len(ar)-1))*g.dt)
        assert changes
        result=dict(passed=bool(max(changes)<=.01 and np.percentile(np.abs(lags),95)<=.0005),
                    max_first_window_rms_change=float(max(changes)),p95_lag_s=float(np.percentile(np.abs(lags),95)),
                    rms_threshold=.01,lag_threshold_s=.0005)
    write(analysis/('precision_gate.json' if precision else 'boundary_gate.json'),result)
    if not result['passed']:raise RuntimeError('Qualification gate failed: '+json.dumps(result))

def plot_case(root,e):
    import matplotlib
    matplotlib.use('Agg')
    import matplotlib.pyplot as plt
    from matplotlib.colors import SymLogNorm
    saved_plan=json.loads((root/'plan.json').read_text(encoding='utf-8'))
    figures=root/saved_plan.get('layout',{}).get('figures','figures')
    figures.mkdir(parents=True,exist_ok=True)
    plt.rcParams.update({'font.family':'Microsoft YaHei','axes.unicode_minus':False,'font.size':11})
    p=Path(e['output']);g=read_segy(p/'records/Vz.sgy');theo=theory(np.abs(g.x-200),e['h'],e['vp'])[0]
    fig,ax=plt.subplots(figsize=(12,5),layout='constrained');clip=np.quantile(np.abs(g.values),.997)
    im=ax.imshow(g.values.T,cmap='gray',vmin=-clip,vmax=clip,extent=(g.x[0],g.x[-1],g.t[-1],0),aspect='auto',interpolation='bilinear')
    ax.plot(g.x,theo+.05,color='#d62728',lw=1.5,label='射线传播时间 + 子波中心50 ms（不是首折拾取）')
    ax.set(xlabel='接收点 x (m)',ylabel='记录时间 (s)',title=e['id']+' · 原始 Vz · 地表接收 / 20 m 源深');ax.legend(loc='lower right',fontsize=9)
    fig.colorbar(im,ax=ax,label='Vz (m/s)');fig.savefig(figures/f"{e['id']}_Vz_raw.png",dpi=300);plt.close(fig)
    # One clearly labelled subsampled display; original full arrays stay intact.
    snaps=list(csv.DictReader((p/'snapshots/index.csv').open()))
    if snaps:
        row=min(snaps,key=lambda r:abs(float(r['target_time_s'])-1))
        field=np.load(p/'snapshots'/(row['file']+'_Vz.npy'),mmap_mode='r')
        step=max(1,round(2/e['spacing']));display=np.asarray(field[::step,::step]);scale=float(np.max(np.abs(field))) or 1
        fig,ax=plt.subplots(figsize=(12,4),layout='constrained')
        im=ax.imshow(display/scale,cmap='coolwarm',norm=SymLogNorm(1e-3,vmin=-1,vmax=1),origin='upper',
                     extent=(0,e['width'],e['depth'],0),aspect='equal',interpolation='nearest')
        ax.set(xlabel='x (m)',ylabel='深度 (m)',title=f"{e['id']} · Vz / 本帧最大振幅 · t={float(row['actual_time_s']):.6f} s")
        fig.colorbar(im,ax=ax,label='detail_symlog，本帧归一化预览，非跨模型振幅对比')
        fig.savefig(figures/f"{e['id']}_wavefield_preview.png",dpi=300);plt.close(fig)

def extend_matrix(root):
    plan=json.loads((root/'plan.json').read_text(encoding='utf-8'))
    if plan['status'] not in ['prepared','stopped_on_failure','complete'] or (root/'controller.lock').exists():
        raise ValueError('Cannot extend a running queue')
    verify_inputs(root, plan)
    backup=root/'source'/('plan_before_extend_'+datetime.datetime.now().strftime('%Y%m%d_%H%M%S')+'.json')
    shutil.copy2(root/'plan.json',backup)
    present={e['id'] for e in plan['cases']}
    added=[]
    for h in [20,60,180]:
        for v in [2000,2800,3600,4200,5000]:
            id=f'I{h:03d}_V{v}_L'
            if id in present:continue
            e=dict(id=id,stage='pilot',h=h,vp=v,width=10000,depth=2000,duration=3,
                   precision=32,pml=100,spacing=1,state='queued',config=str(root/'configs'/f'{id}.cfg'),output=str(root/'pilot'/id))
            assert not Path(e['config']).exists() and not Path(e['output']).exists(),'Refusing to overwrite matrix case'
            Path(e['config']).write_text(cfg(e,root/'configs/flat.csv'),encoding='utf-8')
            e['config_sha256'] = sha(e['config'])
            plan['cases'].append(e);added.append(id)
    for e in plan['cases']:
        if 'config_sha256' not in e:
            e['config_sha256'] = sha(e['config'])
            e['hash_origin'] = 'verified legacy configuration at extension'
    if 'terrain_sha256' not in plan:
        plan['terrain_sha256'] = sha(root/'configs/flat.csv')
    plan['matrix_extended']=now();plan['scientific_model_count']=sum(e['stage']=='pilot' for e in plan['cases'])
    assert plan['scientific_model_count']==16
    write(root/'plan.json',plan)
    write(root/'source/matrix_extension.json',dict(at=now(),added=added,source_sha256=sha(__file__),
          source_note='Raw qualification data retained; unchanged executable and unchanged existing case configurations'))
    x=np.arange(20,10000,40);offset=np.abs(x-200);base=theory(offset)[0]
    with (root/'analysis/theoretical_first_arrivals_full_matrix.csv').open('w',newline='',encoding='utf-8-sig') as f:
        w=csv.writer(f);w.writerow(['case','receiver_x_m','offset_m','travel_time_s','ricker_centre_reference_s','branch','delta_to_baseline_ms'])
        for e in plan['cases']:
            if e['stage']!='pilot':continue
            t,b=theory(offset,e['h'],e['vp'])
            w.writerows(zip([e['id']]*len(x),x,offset,t,t+.05,b,(t-base)*1000))
    print('Matrix extended: 16 scientific cases; added',len(added))

def run(root,resume=False):
    plan=json.loads((root/'plan.json').read_text(encoding='utf-8'))
    allowed=['prepared','stopped_on_failure','complete','paused'] if resume else ['prepared']
    if plan['status'] not in allowed: raise ValueError('Unexpected plan state')
    verify_inputs(root, plan)
    policy_file=root/'execution_policy.json'
    policy=json.loads(policy_file.read_text(encoding='utf-8')) if policy_file.exists() else {}
    model_limit=policy.get('max_scientific_models_per_run',0)
    if type(model_limit) is not int or model_limit < 0:
        raise ValueError('max_scientific_models_per_run must be a nonnegative integer')
    # Exclusive ownership avoids double GPU queues; never erase a stale lock silently.
    lock=root/'controller.lock'
    with lock.open('x') as f:f.write(str(os.getpid()))
    plan['status']='running';plan.setdefault('started',now());plan['resumed']=now();write(root/'plan.json',plan)
    ctypes.windll.kernel32.SetThreadExecutionState(0x80000001)
    state=dict(state='running',started=plan['started'],resumed=now(),completed=0,total=len(plan['cases']),active=None,
               scientific_completed=0,scientific_total=sum(e['stage']=='pilot' for e in plan['cases']))
    newly_completed=0
    try:
        for index,e in enumerate(plan['cases']):
            state['active']=e['id'];write(root/'batch_status.json',state)
            verify_inputs(root, plan, [e])
            if resume and e['state']=='complete':
                old=json.loads((Path(e['output'])/'integrity.json').read_text(encoding='utf-8'))
                for name,digest in old['sha256'].items():assert sha(Path(e['output'])/name)==digest,'Saved data changed: '+name
                e['validation']=validate_case(e)
                state['completed']+=1;state['scientific_completed']+=e['stage']=='pilot'
                write(root/'batch_status.json',state)
                if index==1:gate(root,precision=True)
                if index==3:gate(root,precision=False)
                continue
            assert not Path(e['output']).exists(),'Unfinished output must be inspected before recovery: '+e['output']
            if shutil.disk_usage(root).free<6*1024**3:raise RuntimeError('Less than 6 GiB disk space free')
            e['state']='running';e['started']=now();write(root/'plan.json',plan)
            with (root/'logs'/f"{e['id']}.log").open('w') as log:
                result=subprocess.run([str(EXE),'--config',e['config'],'--output',e['output']],stdout=log,stderr=subprocess.STDOUT)
            if result.returncode:raise RuntimeError(e['id']+' failed; see case log')
            e['validation']=validate_case(e);e['state']='complete';e['finished']=now()
            plot_case(root,e)
            state['completed']+=1;state['scientific_completed']+=e['stage']=='pilot'
            newly_completed+=e['stage']=='pilot'
            write(root/'plan.json',plan);write(root/'batch_status.json',state)
            if index==1:gate(root,precision=True)
            if index==3:gate(root,precision=False)
            request=root/'pause_after_current.json'
            if request.exists():
                pause=json.loads(request.read_text(encoding='utf-8'))
                if pause.get('state')=='requested' and pause.get('case_id')==e['id']:
                    state.update(state='paused',active=None,paused_after=e['id'],finished=now())
                    plan['status']='paused';pause.update(state='fulfilled',finished=now());write(request,pause)
                    return
            if model_limit and newly_completed>=model_limit and state['scientific_completed']<state['scientific_total']:
                state.update(state='paused',active=None,paused_after=e['id'],finished=now(),reason='single_model_batch_limit')
                plan['status']='paused';plan['paused_after']=e['id']
                return
        state.update(state='complete',active=None,finished=now());plan['status']='complete'
    except Exception as exc:
        state.update(state='stopped_on_failure',error=str(exc),finished=now());plan['status']='stopped_on_failure'
        if state['active']:
            active=next(e for e in plan['cases'] if e['id']==state['active'])
            if active['state']=='running':active['state']='failed'
        raise
    finally:
        write(root/'batch_status.json',state);write(root/'plan.json',plan)
        ctypes.windll.kernel32.SetThreadExecutionState(0x80000000)
        lock.unlink()

if __name__=='__main__':
    ap=argparse.ArgumentParser();ap.add_argument('action',choices=['prepare','run','resume','extend']);ap.add_argument('--root',type=Path,required=True);args=ap.parse_args()
    root=args.root.resolve()
    if not root.is_relative_to(OUT.resolve()): raise ValueError('All artifacts must stay below outer out')
    if args.action=='prepare':prepare(root);print(root)
    elif args.action=='extend':extend_matrix(root)
    else:run(root,resume=args.action=='resume')
