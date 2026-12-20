"""Drain only the exact GUI-owned worker when its owning UI disappears."""
import fcntl, importlib.util, os, pathlib, sys, time
APP=pathlib.Path(__file__).resolve().parent
spec=importlib.util.spec_from_file_location('control',APP/'linux-device-control.py')
control=importlib.util.module_from_spec(spec);spec.loader.exec_module(control)

def same_process(pid, expected):
    try:return control.identity(pid)==expected
    except (OSError,ValueError,IndexError):return False

def monitor(coin,worker_pid):
    path=control.DATA/coin/'control-owner.json'
    lease=control.active(path)
    if not lease or lease['pid']!=worker_pid or not lease.get('gui_pid'):
        raise RuntimeError('Missing exact GUI ownership; no control action')
    if pathlib.Path(lease['gui_identity'][0])!=APP/'GapMiner-Horizon':
        raise RuntimeError('Unexpected GUI executable; no control action')
    while same_process(worker_pid,lease['linux_identity']):
        if not same_process(lease['gui_pid'],lease['gui_identity']):
            try:
                with (path.parent/'transition.lock').open('a') as lock:
                    fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
                    if control.active(path)!=lease:raise RuntimeError('Owner changed; no control action')
                    control.request_stop(coin,path.parent,lease,lease['gpu_uuid'])
                    print('GUI owner exited; authenticated graceful drain requested',flush=True)
                    return
            except BlockingIOError:time.sleep(.5)
        else:time.sleep(.5)

if __name__=='__main__':
    if len(sys.argv)!=3 or sys.argv[1]!='riecoin':
        raise SystemExit('Expected coin and exact worker PID')
    monitor(sys.argv[1],int(sys.argv[2]))
