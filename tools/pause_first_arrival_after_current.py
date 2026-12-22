"""Bridge graceful pause into a legacy controller already loaded before pause support.

Only the queue controller is suspended. Its existing solver child runs unchanged.
After the child exits, finalize its exports using the normal validator and leave
the saved queue paused. Never start a solver or kill a running solver here.
"""
import sys
sys.dont_write_bytecode=True
import argparse,json,os,runpy,time
from pathlib import Path
import psutil

def main(root,inspect=False):
    module=runpy.run_path(str(Path(__file__).with_name('run_first_arrival_batch.py')),run_name='pause_helpers')
    write,now=module['write'],module['now']
    assert root.is_relative_to(module['OUT'].resolve())
    state=json.loads((root/'batch_status.json').read_text(encoding='utf-8'))
    plan=json.loads((root/'plan.json').read_text(encoding='utf-8'))
    pid=int((root/'controller.lock').read_text().strip())
    parent=psutil.Process(pid)
    command=' '.join(parent.cmdline())
    assert 'run_first_arrival_batch.py' in command and str(root).lower() in command.lower()
    assert state['state']=='running' and plan['status']=='running'
    entry=next(e for e in plan['cases'] if e['id']==state['active'])
    assert entry['state']=='running'
    children=[p for p in parent.children() if p.name().lower()=='seis2d_first_arrival.exe']
    assert len(children)==1,'Expected exactly one active solver child'
    child=children[0]
    assert entry['config'].lower() in ' '.join(child.cmdline()).lower()
    assert entry['output'].lower() in ' '.join(child.cmdline()).lower()
    request=dict(state='requested',created=now(),case_id=entry['id'],controller_pid=pid,
                 controller_create_time=parent.create_time(),solver_pid=child.pid,
                 solver_create_time=child.create_time(),guardian_pid=os.getpid(),
                 note='Suspend only legacy queue controller; solver continues to full completion')
    if inspect:print(json.dumps(request,ensure_ascii=False));return
    # All validation precedes suspension. Guardian takes responsibility first.
    write(root/'pause_after_current.json',request)
    suspended=False;terminated=False
    try:
        parent.suspend();suspended=True
        request['controller_suspended']=True;write(root/'pause_after_current.json',request)
        state.update(state='pause_pending',pause_after=entry['id']);write(root/'batch_status.json',state)
        print('ARMED: solver continues; next case blocked',flush=True)
        while True:
            try:code=child.wait(timeout=30);break
            except psutil.TimeoutExpired:
                request['last_checked']=now();write(root/'pause_after_current.json',request)
        # Original controller cannot launch a second solver while suspended.
        parent.terminate();parent.wait(timeout=15);terminated=True
        if code not in (0,None):raise RuntimeError('Solver exit code '+str(code))
        entry['validation']=module['validate_case'](entry)
        entry.update(state='complete',finished=now())
        try:module['plot_case'](root,entry)
        except Exception as exc:state['plot_warning']=str(exc)
        plan['status']='paused';plan['paused_after']=entry['id']
        state.update(state='paused',active=None,paused_after=entry['id'],finished=now(),
                     completed=sum(e['state']=='complete' for e in plan['cases']),
                     scientific_completed=sum(e['state']=='complete' and e['stage']=='pilot' for e in plan['cases']))
        request.update(state='fulfilled',finished=now())
    except Exception as exc:
        request.update(state='pause_guard_failed',error=str(exc),finished=now())
        if suspended and not terminated:
            # Do not resume a queue that could start the next model against the request.
            request['controller_left_suspended']=True
        if terminated:
            plan['status']='stopped_on_failure'
            state.update(state='stopped_on_failure',error=str(exc),finished=now())
        raise
    finally:
        if terminated:
            write(root/'plan.json',plan);write(root/'batch_status.json',state)
            lock=root/'controller.lock'
            if lock.exists() and int(lock.read_text().strip())==pid:lock.unlink()
        write(root/'pause_after_current.json',request)

if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('--root',type=Path,required=True);p.add_argument('--inspect',action='store_true');a=p.parse_args()
    main(a.root.resolve(),a.inspect)
