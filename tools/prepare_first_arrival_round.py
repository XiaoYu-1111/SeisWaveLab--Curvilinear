"""Prepare the explicit 2m round and deterministic model figures. No forward runs."""
import sys
sys.dont_write_bytecode=True
import argparse,csv,hashlib,html,json,math,runpy,shutil
from pathlib import Path
import numpy as np
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
from matplotlib.colors import Normalize

def main(root):
    helper=runpy.run_path(str(Path(__file__).with_name('run_first_arrival_batch.py')),run_name='design_helpers')
    assert root.is_relative_to(helper['OUT'].resolve())
    assert not root.exists(),'Refusing to overwrite a prepared round'
    for d in ['01_design/configs','02_models','03_simulations/qualification','03_simulations/models',
              '04_figures/models','04_figures/records','05_analysis','logs','source','provenance']: (root/d).mkdir(parents=True)
    terrain=root/'01_design/flat_surface.csv';terrain.write_text('x_m,elevation_m\n0,0\n10000,0\n',encoding='ascii')
    definitions=[('REF',0,3200,'无夹层基准')]
    for v in [2000,2800,3600,4200,5000]:
        group='LV' if v<3200 else 'SHV' if v>4600 else 'HV'
        for h in [20,60,180]:definitions.append((group,h,v,'低速夹层' if group=='LV' else '强高速通道' if group=='SHV' else '高速夹层'))
    models=[];cases=[]
    def case(id,h=0,v=3200,stage='pilot',width=10000,depth=2000,duration=3,precision=32,pml=100):
        e=dict(id=id,h=h,vp=v,stage=stage,width=width,depth=depth,duration=duration,precision=precision,pml=pml,spacing=2,state='queued')
        e['config']=str(root/'01_design/configs'/f'{id}.cfg')
        e['output']=str(root/'03_simulations'/('qualification' if stage=='qualification' else 'models')/id)
        Path(e['config']).write_text(helper['cfg'](e,terrain),encoding='utf-8')
        e['config_sha256']=helper['sha'](e['config']);cases.append(e);return e
    case('Q_B00_FP32',stage='qualification',width=1200,depth=800,duration=.8)
    case('Q_B00_FP64',stage='qualification',width=1200,depth=800,duration=.8,precision=64)
    case('Q_B00_PML100',stage='qualification',width=2000,depth=1200,duration=1.2)
    case('Q_B00_PML200',stage='qualification',width=2000,depth=1200,duration=1.2,pml=200)
    for n,(group,h,v,label) in enumerate(definitions):
        id=f'M{n:02d}_{group}_H{h:03d}_VP{v:04d}_G2m_F30Hz'
        e=case(id,h,v)
        profile=np.array(helper['layer_list'](h,v),dtype=float)
        md=root/'02_models'/id;md.mkdir()
        z=np.arange(0,2001,2,dtype=float)
        vp=np.empty(len(z));vs=vp.copy();rho=vp.copy();top=0.
        layers=[]
        for i,(th,p,s,r) in enumerate(profile):
            bottom=2000. if i==len(profile)-1 else top+th
            mask=(z>=top)&(z<bottom if i<len(profile)-1 else z<=bottom)
            vp[mask]=p;vs[mask]=s;rho[mask]=r
            layers.append(dict(top_m=top,bottom_m=bottom,input_thickness_m=th,vp_m_s=p,vs_m_s=s,density_kg_m3=r));top=bottom
        definition=dict(id=id,number=f'M{n:02d}',family=group,label=label,thickness_m=h,slot_top_m=300 if h else None,
                        slot_bottom_m=300+h if h else None,vp_m_s=v,vs_m_s=v/math.sqrt(3),density_kg_m3=2300,
                        spacing_m=2,length_m=10000,depth_m=2000,source_x_m=200,source_z_m=20,receiver_z_m=0,
                        layers=layers,config_sha256=e['config_sha256'],state='designed_not_simulated')
        (md/'model_definition.json').write_text(json.dumps(definition,ensure_ascii=False,indent=2),encoding='utf-8')
        with (md/'vertical_profile.csv').open('w',encoding='utf-8-sig',newline='') as f:
            w=csv.writer(f);w.writerow(['depth_m','Vp_m_s','Vs_m_s','density_kg_m3']);w.writerows(zip(z,vp,vs,rho))
        models.append(dict(**definition,profile_z=z,profile_vp=vp,profile_vs=vs))
    layout=dict(analysis='05_analysis',figures='04_figures/records')
    plan=dict(status='prepared',created=helper['now'](),root=str(root),exe=str(helper['EXE']),exe_sha256=helper['sha'](helper['EXE']),
              cases=cases,layout=layout,scientific_model_count=16,qualification_count=4,
              geometry=dict(source_x_m=200,source_depth_m=20,receiver_depth_m=0,frequency_Hz=30,receiver_spacing_m=40,receiver_count=250),
              plot_colors=dict(model='turbo',seismic='gray',wavefield='coolwarm'),data_class='2m exploratory first-arrival screening; no absolute spatial-convergence claim')
    helper['write'](root/'plan.json',plan)
    helper['write'](root/'batch_status.json',dict(state='prepared_not_started',scientific_completed=0,scientific_total=16,qualification_completed=0,active=None))
    helper['write'](root/'execution_policy.json',dict(max_scientific_models_per_run=1,note='One model per batch; retain completed data; do not automatically switch to 1m'))
    fields=['number','id','family','label','thickness_m','vp_m_s','vs_m_s','density_kg_m3','spacing_m']
    with (root/'01_design/model_index.csv').open('w',encoding='utf-8-sig',newline='') as f:
        w=csv.DictWriter(f,fieldnames=fields,extrasaction='ignore');w.writeheader();w.writerows(models)
    x=np.arange(20,10000,40);offset=np.abs(x-200)
    with (root/'01_design/theoretical_first_arrivals.csv').open('w',encoding='utf-8-sig',newline='') as f:
        w=csv.writer(f);w.writerow(['model','receiver_x_m','offset_m','ray_travel_time_s','ricker_centre_reference_s','branch'])
        for m in models:
            t,b=helper['theory'](offset,m['thickness_m'],m['vp_m_s']);w.writerows(zip([m['id']]*len(x),x,offset,t,t+.05,b))
    render_models(root,models,helper)
    table='\n'.join(f"| {m['number']} | {m['family']} | {m['thickness_m']} | {m['vp_m_s']} | {m['id']} |" for m in models)
    report=f'''# 首轮2m初至机制实验

状态：16组模型、配置及图件已准备；未启动正演。用户已要求删除原1m模拟结果。首轮固定2 m，后续如需1 m另建复核轮次，不覆盖2 m数据。

## 命名与模型索引

`M编号_组别_H厚度_VP纵波速度_G2m_F30Hz`。REF=基准，LV=低速夹层（Vp<3200），HV=中高速夹层（3200<Vp<4600），SHV=强高速通道（Vp>4600）。H000表示无夹层；Vp3200表示原背景，不额外添加零厚度界面。

| 编号 | 组别 | h m | Vp m/s | 唯一模型ID |
|---|---|---:|---:|---|
{table}

所有夹层顶界300 m，底界300+h；背景界面60/200/600 m固定，原位替换，不随厚度移动基底。夹层ρ=2300 kg/m³，Vs=Vp/√3。背景Vp/Vs/ρ依次1600/800/1800、2400/1300/2100、3200/1847.52/2300、4600/2600/2550，末层向下延续。

## 激发采集及数值参数

二维各向同性弹性P-SV；10 km×2 km，5001×1001逻辑节点。2 m间距，FP32、CFL=0.5。100 m外置CPML，R=1e-6、κ=3、频率30 Hz，顶面自由表面。3 s记录，0.5 ms输出采样，6001样点。

30 Hz Ricker各向同性爆炸矩源，Mxx=Mzz=2×10⁶ N（单位线长矩），源在x=200 m、z=20 m。地表z=0接收，x=20:40:9980 m，共250道。每个主模型首轮先做左炮；每批只算1个新模型，完整保存校验后暂停。4个2 m局部资格算例在第一主模型前完成，不复用已删除的1 m资格数据冒充2 m验证。

2 m预计普通模型约13–16 min/组，尚待原生计时；不能声称与1 m精度等价。爆炸源使用当前程序网格定义核，2 m源的物理宽度随网格变化，后续细网格波形复核须控制源影响。P波初至筛选可先探索，高频S波、薄层振幅和空间收敛仍需验证。

## 目录与图件

- 01_design：本轮参数、20份配置（16主模型+4资格）、模型索引、射线走时预测。
- 02_models：每模型定义JSON及2 m垂向物性剖面CSV，尚非正演结果。
- 03_simulations：后续资格数据及各模型输出，当前为空。
- 04_figures/models：16组单幅图与1张总览，600 dpi PNG+PDF；全域和局部图均保持横纵物理比例1:1。
- 04_figures/index.html：图件浏览入口。
- 05_analysis：后续原始记录、波场与初至指标的对比结果。
- source、provenance：工具/核心版本、清理清单和旧配置等轻量追溯信息。

模型turbo，后续地震记录gray、波场coolwarm。所有模型图共享Vp=1600–5000 m/s色阶；白线为界面，红星为20 m深震源，橙色点为地表排列。不能将图件已生成当作正演已完成。
'''
    (root/'README.md').write_text(report,encoding='utf-8')
    for f in ['prepare_first_arrival_round.py','run_first_arrival_batch.py','pause_first_arrival_after_current.py']:
        shutil.copy2(Path(__file__).with_name(f),root/'source'/f)
    helper['write'](root/'source/sha256.json',{p.name:helper['sha'](p) for p in (root/'source').iterdir() if p.is_file()})
    helper['write'](root.parent/'latest_batch.json',dict(root=str(root),plan=str(root/'plan.json'),created=helper['now'](),spacing_m=2,state='prepared_not_started'))
    helper['write'](root.parent/'latest_design.json',dict(root=str(root),report=str(root/'README.md'),source_depth_m=20,receiver_depth_m=0,spacing_m=2))
    print('Prepared 16 models, 4 qualification configs, 17 PNG/PDF figure pairs; no time stepping')


def render_models(root,models,helper):
    x=np.arange(20,10000,40)
    plt.rcParams.update({'font.family':'Microsoft YaHei','axes.unicode_minus':False,'font.size':11})
    cmap=plt.get_cmap('turbo');norm=Normalize(1600,5000);figs=root/'04_figures/models';catalog=[]
    def panel(ax,m,zoom=False):
        z=m['profile_z'];p=m['profile_vp']
        # Plot the cell-midpoint transitions of the actual 2m nodal assignments.
        mesh=ax.imshow(np.repeat(p[:,None],2,axis=1),origin='upper',extent=(0,10000,2001,-1),
                       cmap=cmap,norm=norm,interpolation='nearest',aspect='equal')
        for depth in [60,200,600]:ax.axhline(depth,color='white',lw=.7,alpha=.9,ls='--')
        if m['thickness_m']:
            for depth in [300,300+m['thickness_m']]:ax.axhline(depth,color='white',lw=1)
        visible=x[x<=2400] if zoom else x
        ax.scatter(visible,np.zeros(len(visible)),s=3,color='#f07818',clip_on=False,zorder=4)
        ax.scatter([200],[20],marker='*',s=90 if zoom else 60,color='#e52525',edgecolor='white',lw=.5,zorder=5)
        ax.set(xlim=(0,2400) if zoom else (0,10000),ylim=(800,0) if zoom else (2000,0),xlabel='水平距离 x (m)',ylabel='深度 z (m)')
        return mesh
    for m in models:
        fig=plt.figure(figsize=(12,7.5),layout='constrained');grid=fig.add_gridspec(2,2,height_ratios=[1,1.35],width_ratios=[2.6,1])
        ax=fig.add_subplot(grid[0,:]);im=panel(ax,m);ax.set_title('全长模型 · 横纵物理比例 1:1',fontsize=11)
        ax=fig.add_subplot(grid[1,0]);panel(ax,m,True);ax.set_title('浅部及夹层放大 · 横纵物理比例 1:1',fontsize=11)
        ax=fig.add_subplot(grid[1,1]);ax.step(m['profile_vp'],m['profile_z'],where='mid',color='#cb2929',lw=1.6,label='Vp')
        ax.step(m['profile_vs'],m['profile_z'],where='mid',color='#ef8119',lw=1.6,label='Vs')
        ax.set(ylim=(800,0),xlim=(500,5200),xlabel='速度 (m/s)',ylabel='深度 (m)',title='速度—深度剖面');ax.grid(alpha=.2);ax.legend(fontsize=9)
        fig.colorbar(im,ax=fig.axes,orientation='horizontal',fraction=.04,pad=.04,label='Vp (m/s) · turbo · 全模型统一色阶')
        detail='无夹层基准' if not m['thickness_m'] else f"{m['label']} · h={m['thickness_m']} m · Vp={m['vp_m_s']} m/s"
        fig.suptitle(m['id']+'\n'+detail+' | 2 m网格 / 30 Hz / 源深20 m / 地表接收',fontsize=13)
        for ext in ['png','pdf']:fig.savefig(figs/(m['id']+'_Vp_model.'+ext),dpi=600)
        plt.close(fig);catalog.append(dict(id=m['id'],png='models/'+m['id']+'_Vp_model.png',pdf='models/'+m['id']+'_Vp_model.pdf'))
    fig,axes=plt.subplots(4,4,figsize=(16,8),layout='constrained')
    for ax,m in zip(axes.flat,models):
        im=panel(ax,m);ax.set_title(f"{m['number']} {m['family']} | h={m['thickness_m']} m | Vp={m['vp_m_s']}",fontsize=10)
        ax.tick_params(labelsize=8);ax.set_xlabel('x (m)',fontsize=8);ax.set_ylabel('z (m)',fontsize=8)
    fig.colorbar(im,ax=list(axes.flat),orientation='horizontal',fraction=.035,pad=.02,label='Vp (m/s) · turbo · 统一色阶')
    fig.suptitle('首轮 2 m 网格 · 16组模型总览（设计图，未启动正演）',fontsize=15)
    for ext in ['png','pdf']:fig.savefig(figs/('M00-M15_all_models_Vp_overview.'+ext),dpi=600)
    plt.close(fig)
    helper['write'](root/'04_figures/figure_catalog.json',catalog)
    cards=''.join(f'<section><h2>{html.escape(c["id"])}</h2><a href="{c["pdf"]}">PDF</a><img loading="lazy" src="{c["png"]}"></section>' for c in catalog)
    (root/'04_figures/index.html').write_text('<!doctype html><meta charset="utf-8"><title>首轮2m模型图件</title><style>body{font:16px Microsoft YaHei;margin:2em auto;max-width:1300px;color:#222}img{width:100%}section{margin:2em 0;border-top:1px solid #ddd}h2{font-size:18px}</style><h1>首轮2m模型图件</h1><p>设计图件；全部尚未启动正演。统一turbo色阶；单幅图含全域与浅部局部放大。</p><a href="models/M00-M15_all_models_Vp_overview.pdf">总览PDF</a><img src="models/M00-M15_all_models_Vp_overview.png">'+cards,encoding='utf-8')

def redraw_existing(root):
    helper=runpy.run_path(str(Path(__file__).with_name('run_first_arrival_batch.py')),run_name='redraw_helpers')
    assert root.is_relative_to(helper['OUT'].resolve())
    models=[]
    for f in sorted((root/'02_models').glob('*/model_definition.json')):
        m=json.loads(f.read_text(encoding='utf-8'))
        profile=np.loadtxt(f.with_name('vertical_profile.csv'),delimiter=',',skiprows=1,encoding='utf-8-sig')
        m.update(profile_z=profile[:,0],profile_vp=profile[:,1],profile_vs=profile[:,2]);models.append(m)
    assert len(models)==16
    render_models(root,models,helper)
    shutil.copy2(__file__,root/'source'/Path(__file__).name)
    helper['write'](root/'source/sha256.json',{p.name:helper['sha'](p) for p in (root/'source').iterdir() if p.is_file() and p.name!='sha256.json'})
    print('Redrawn 17 model figures; definitions and simulation data unchanged')

if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('--root',type=Path,required=True);p.add_argument('--redraw',action='store_true');a=p.parse_args();(redraw_existing if a.redraw else main)(a.root.resolve())
