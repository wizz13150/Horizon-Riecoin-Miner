"""One CPU engine and lifecycle shared by the GUI and standalone CLI."""
import argparse, atexit, datetime, hashlib, json, os, pathlib, platform, signal, subprocess, sys, time, uuid

APP=pathlib.Path(__file__).resolve().parent
sys.path.insert(0,str(APP.parent/'cli/riecoin-cpu'))
from mining_config import read_profile
from cpu_resources import discover_packages, startup_plan

def project_cpu_packages(event,console):
    """ACK only the matching complete vector; stale ACKs never erase rapid input."""
    rows=event.get('packages')
    if not isinstance(rows,list) or not rows:return
    known={row['package_id']:row for row in console.cpu_packages}
    actual={}
    for row in rows:
        if not isinstance(row,dict) or type(row.get('package_id')) is not int:return
        key=row['package_id']
        if key in actual or key not in known:raise ValueError('CPU engine inventory differs from startup selection')
        if row.get('capacity')!=known[key]['capacity'] or row.get('eligible') is not known[key]['eligible']:
            raise ValueError('CPU engine capacity differs from the admitted startup topology')
        if not all(type(row.get(field)) is int and 0<=row[field]<=row['capacity'] for field in ('requested','owned')):
            raise ValueError('CPU engine returned an invalid package budget')
        actual[key]=dict(known[key],**row)
    if set(actual)!=set(known):raise ValueError('CPU engine omitted detected packages')
    console.cpu_packages=[actual[key] for key in sorted(actual)]
    console.cpu_native_v2=True
    revision=event.get('request_id',0)
    if type(revision) is int and revision>=console.thread_request_id:
        targets={key:row['requested'] for key,row in actual.items()}
        if revision==console.thread_request_id and targets==console.cpu_targets and event.get('applied') is True:
            console.thread_pending=None
        if console.thread_pending is None:console.cpu_targets=targets
    if console.dashboard:
        console.dashboard.metadata['threads_available']=sum(row['capacity'] for row in console.cpu_packages)

def project_native_event(event,console):
    """Adapt engine-source counters to the CPU's bundled dashboard contract."""
    value=dict(event)
    if event.get('phase')=='native_thread_budget':project_cpu_packages(event,console)
    if event.get('phase') in ('q0_measure_progress','native_thread_budget'):
        requested=event.get('cpu_threads_requested',event.get('requested'))
        capacity=event.get('cpu_threads_capacity',event.get('capacity'))
        applied=event.get('cpu_threads_applied',event.get('applied'))
        if isinstance(requested,int) and isinstance(capacity,int) and 1<=requested<=capacity:
            console.thread_count,console.thread_capacity=requested,capacity
            if not console.cpu_native_v2 and applied is True and console.thread_pending==requested:console.thread_pending=None
            if console.dashboard:
                console.dashboard.metadata.update(threads=requested,threads_available=sum(row['capacity'] for row in console.cpu_packages) if console.cpu_packages else capacity)
    if event.get('phase')=='q0_measure_progress':
        value['candidate_bits']=value.pop('target_bits',None)
        value['bridge_elapsed_s']=event.get('elapsed_s')
        value['r']=event.get('r_emp')
        counts=event.get('tuple_counts')
        if isinstance(counts,list) and len(counts)==8:
            value['processing_counts_scope']='run'
        if console.dashboard:
            console.dashboard.metadata['threads']=event.get('cpu_threads_requested',console.dashboard.metadata['threads'])
            console.dashboard.metadata['threads_available']=sum(row['capacity'] for row in console.cpu_packages) if console.cpu_packages else event.get('cpu_threads_capacity',os.cpu_count() or 1)
        tested=event.get('member_tested')
        stamp=event.get('elapsed_s');count=event.get('q0_entered')
        if isinstance(tested,list) and isinstance(count,int) and isinstance(stamp,(int,float)):
            physical=count+sum(tested)
            previous=getattr(console,'native_prp_sample',None)
            if previous and stamp>previous[0] and physical>=previous[1]:
                value['prp_s_secondary']=(physical-previous[1])/(stamp-previous[0])
            console.native_prp_sample=(stamp,physical)
        if count and console.connection in ('CONNECTING','CONNECTED'):
            # Work completion proves supplied pool work, not a fabricated authorization event.
            console.connection='WALLET WORK RECEIVED' if console.mining_mode=='solo' else 'POOL WORK RECEIVED'
    console.event(value)

def cpu_name():
    """Read the OS-reported model without probing unsupported instructions."""
    if os.name=='nt':
        import winreg
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,r'HARDWARE\DESCRIPTION\System\CentralProcessor\0') as key:
            return winreg.QueryValueEx(key,'ProcessorNameString')[0].strip()
    try:
        with open('/proc/cpuinfo',encoding='utf-8') as stream:
            for line in stream:
                if line.startswith('model name'):return line.split(':',1)[1].strip()
    except OSError:pass
    return platform.processor() or platform.machine()

def open_cpu_console(threads,host,port,mode,no_color,mining_mode='pool',mining_address='',plan=None):
    from console import Console
    console=Console()
    console.mining_mode=mining_mode
    console.thread_count=threads;console.thread_capacity=os.cpu_count() or 1
    device=cpu_name()
    if plan:
        console.cpu_packages=plan['packages'];console.thread_capacity=plan['capacity']
        console.cpu_native_v2=plan.get('native_v2',False)
        console.cpu_targets={row['package_id']:row['requested'] for row in plan['packages']}
        console.cpu_focus=next(row['package_id'] for row in plan['packages'] if row['eligible'])
    console.open_dashboard(dict(engine='CPU',gpu=device,threads=threads,threads_available=sum(row['capacity'] for row in plan['packages']) if plan else os.cpu_count() or 1,pool=f'{host}:{port}',mining_mode=mining_mode,mining_address=mining_address),mode,no_color)
    if console.dashboard is None:
        console.emit('Device: '+device+' | Threads: '+str(threads)+' / '+str(os.cpu_count() or 1))
    return console

def write_thread_delta(console,pid,state,token,delta):
    """Atomically request admission, never mutate an already owned task."""
    if delta not in (-1,1) or not console.thread_capacity:return
    if console.cpu_native_v2:
        selected=next((row for row in console.cpu_packages if row['package_id']==console.cpu_focus and row['eligible']),None)
        if selected is None:
            console.thread_feedback='Unused CPU: edit config.json';console.thread_feedback_until=time.monotonic()+1;return
        targets=dict(console.cpu_targets);current=targets[selected['package_id']]
        minimum=0 if sum(targets.values())-current>0 else 1
        desired=max(minimum,min(selected['capacity'],current+delta))
        if desired==current:return
        targets[selected['package_id']]=desired
        request_id=max(console.thread_request_id+1,time.time_ns()//1000000)
        try:
            save(state/'threads.request.json',dict(schema='horizon-cpu-threads-v2',backend_pid=pid,control_token=token,request_id=request_id,
                  package_threads=[dict(package_id=key,threads=targets[key]) for key in sorted(targets)]))
        except OSError:
            console.thread_error='Thread change failed';return
        console.thread_request_id=request_id;console.cpu_targets=targets;console.thread_pending=sum(targets.values());console.thread_error=''
        console.thread_feedback='CPU {} → {} / {}'.format(selected['device_id'],desired,selected['capacity']);console.thread_feedback_until=time.monotonic()+1
        return
    current=console.thread_pending if console.thread_pending is not None else console.thread_count
    desired=max(1,min(console.thread_capacity,current+delta))
    if desired==current:return
    request_id=max(getattr(console,'thread_request_id',0)+1,time.time_ns()//1000000)
    try:
        save(state/'threads.request.json',dict(schema='horizon-cpu-threads-v1',backend_pid=pid,control_token=token,request_id=request_id,threads=desired))
    except OSError:
        console.thread_error='Thread change failed';return
    console.thread_request_id=request_id;console.thread_pending=desired;console.thread_error=''
    console.thread_feedback='Threads → '+str(desired);console.thread_feedback_until=time.monotonic()+1

def wallet_options(path,config=None):
    """One editable wallet profile; no credential-file indirection."""
    config=read_profile(path,'solo') if config is None else config
    if config.get('network_mining_enabled') is not True:raise ValueError('Edit the solo section in config.json and enable network_mining_enabled')
    if config.get('rpc_scheme','http')!='http' or config.get('rpc_path','/')!='/':raise ValueError('CPU wallet RPC requires HTTP at the root path')
    host=config.get('rpc_host','');port=config.get('rpc_port')
    user=config.get('rpc_username','');password=config.get('rpc_password','');address=config.get('payout_address','')
    if not isinstance(host,str) or not host or any(c in host for c in '\r\n\t /\\\0'):raise ValueError('Wallet RPC host is missing or invalid')
    if not isinstance(port,int) or isinstance(port,bool) or not 1<=port<=65535:raise ValueError('Wallet RPC port must be1..65535')
    if not all(isinstance(v,str) for v in (user,password,address)) or not user or not password:raise ValueError('Wallet RPC credentials are missing')
    if any(c in user+password+address for c in '\r\n\0'):raise ValueError('Wallet profile contains invalid characters')
    if not address or not address.startswith(('ric1','tric1')):raise ValueError('Wallet payout_address must be a Riecoin Bech32M address')
    return dict(Host=host,Port=port,Username=user,Password=password,PayoutAddress=address)
def pool_options(path,config=None):
    """Read endpoint and credentials from one snapshot; never log secrets."""
    config=read_profile(path,'pool') if config is None else config
    if not config.get('network_mining_enabled'):
        raise ValueError('Edit the pool section in config.json and enable network_mining_enabled')
    host=config.get('host','');username=config.get('username','');password=config.get('password','')
    port=config.get('port',0)
    if not isinstance(port,int) or isinstance(port,bool) or not 1<=port<=65535:
        raise ValueError('Pool port must be an integer between 1 and 65535')
    if not isinstance(host,str) or not host or any(c in host for c in '\r\n\t /\\\0'):
        raise ValueError('Pool host is missing or invalid')
    if not isinstance(username,str) or not username:
        if config.get('payout_address'):
            raise ValueError('CPU pool.payout_address is not used; put the Riecoin address and optional worker suffix in pool.username')
        raise ValueError('Pool username is missing')
    if not isinstance(password,str) or any(c in username+password for c in '\r\n\0'):
        raise ValueError('Pool credentials contain invalid characters')
    return dict(Host=host,Port=port,Username=username,Password=password)

def save(path,value):
    path.parent.mkdir(parents=True,exist_ok=True)
    temporary=path.with_name(path.name+'.'+uuid.uuid4().hex+'.tmp')
    with temporary.open('x',encoding='utf-8') as stream:json.dump(value,stream);stream.flush();os.fsync(stream.fileno())
    os.chmod(temporary,0o600);os.replace(temporary,path)

def parser():
    usage=('%(prog)s [-h] (--mine | --self-test | --version)\n'
           '                   [--console {auto,table,lines}] [--no-color]\n'
           '                   [--ifma {auto,off}] [--mode {pool,solo}]\n'
           '                   [--config FILE] [--state-dir DIRECTORY]\n'
           '                   [--attachment FILE] [--threads COUNT]\n'
           '                   [--control-token TOKEN]')
    p=argparse.ArgumentParser(prog='riecoin-cpu',usage=usage,description='Horizon Riecoin RC9 CPU; standalone pool/solo miner with runtime ISA admission')
    modes=p.add_mutually_exclusive_group(required=True)
    modes.add_argument('--mine',dest='live',action='store_true',help='mine in foreground until Q/Ctrl+C requests a safe stop')
    modes.add_argument('--self-test',action='store_true',help='run a local CPU check with a 3-second benchmark limit; no pool or wallet connection')
    modes.add_argument('--version',action='store_true',help='verify payload integrity, print its package manifest and exit')
    p.add_argument('--console',choices=('auto','table','lines'),default='auto',help='auto: dashboard on a terminal; table: dashboard; lines: append-only text (default: auto)')
    p.add_argument('--no-color',action='store_true',help='disable dashboard colors (default: colors enabled)')
    p.add_argument('--ifma',choices=('auto','off'),default=None,help='override cpu_ifma: auto requires CPU/OS admission; off disables IFMA (default: config, then auto)')
    p.add_argument('--mode',dest='mining_mode',choices=('pool','solo'),default='pool',help='pool: Stratum; solo: wallet getblocktemplate/submitblock RPC (default: pool)')
    p.add_argument('--config',type=pathlib.Path,default=None,metavar='FILE',help='single pool/solo JSON file (default: config.json beside the CPU CLI)')
    p.add_argument('--state-dir',type=pathlib.Path,default=pathlib.Path.home()/'.horizon-riecoin/cpu',metavar='DIRECTORY',help='private logs/control state; separate directory per instance (default: ~/.horizon-riecoin/cpu)')
    p.add_argument('--attachment',type=pathlib.Path,metavar='FILE',help='write GUI observer attachment metadata here (default: attachment.json in --state-dir)')
    p.add_argument('--threads',type=int,default=None,metavar='COUNT',help='positive total-worker override across selected CPUs (default: cpu.devices startup threads in config.json)')
    p.add_argument('--control-token',default=uuid.uuid4().hex,metavar='TOKEN',help='ownership token for authenticated control files; do not share it (default: newly generated per invocation)')
    return p


def main():
    a=parser().parse_args()
    if a.config is None:a.config=APP.parent/'cli/riecoin-cpu'/'config.json'
    package=json.loads((APP/'native-cpu/package.json').read_text())
    exe=(APP/'native-cpu'/package['executable']).resolve()
    digest=hashlib.sha256(exe.read_bytes()).hexdigest()
    if digest.lower()!=package['sha256'].lower():raise ValueError('CPU payload integrity mismatch')
    if a.version:print(json.dumps(package));return 0
    profile=None if a.self_test else read_profile(a.config,a.mining_mode)
    plan=startup_plan(profile or {},discover_packages(cpu_name()),a.threads)
    plan['native_v2']=package.get('cpu_thread_budget')=='horizon-cpu-threads-v2'
    a.threads=plan['threads']
    if len(plan['packages'])>1 and package.get('cpu_thread_budget')!='horizon-cpu-threads-v2':
        raise ValueError('This CPU payload does not admit multi-CPU package controls; install the corrected payload')
    state=a.state_dir.resolve();state.mkdir(parents=True,exist_ok=True);os.chmod(state,0o700)
    # Serialize admission, not computation. The controller owns this lock until
    # it returns, so concurrent ON requests cannot pass the PID check together.
    owner_lock=(state/'native-owner.lock').open('a+b')
    if owner_lock.seek(0,os.SEEK_END)==0:owner_lock.write(b'\0');owner_lock.flush()
    owner_lock.seek(0)
    try:
        if os.name=='nt':
            import msvcrt
            msvcrt.locking(owner_lock.fileno(),msvcrt.LK_NBLCK,1)
        else:
            import fcntl
            fcntl.flock(owner_lock.fileno(),fcntl.LOCK_EX|fcntl.LOCK_NB)
    except OSError:raise ValueError('A CPU controller already owns this profile')
    owner=state/'native-owner.json'
    if owner.exists():
        previous=json.loads(owner.read_text())
        try:os.kill(previous['pid'],0)
        except OSError:pass
        else:raise ValueError('An owner may still exist; refusing duplicate CPU mining')
    env=os.environ.copy()
    for key in list(env):
        if key.startswith(('HORIZON_NATIVE_','HORIZON_IFMA_')):env.pop(key,None)
    events=state/('events-'+uuid.uuid4().hex+'.jsonl');stop=state/'native-stop.request'
    # The previous owned process was verified absent above. A completed run's
    # cooperative stop marker must not permanently disable this CLI profile.
    if stop.exists():stop.unlink()
    stale_request=state/'stop-request.json'
    if stale_request.exists():stale_request.unlink()
    env.update(HORIZON_NATIVE_IFMA='1',HORIZON_NATIVE_EVENTS=str(events),HORIZON_NATIVE_STOP_FILE=str(stop),HORIZON_NATIVE_THREADS_FILE=str(state/'threads.request.json'),HORIZON_NATIVE_CONTROL_TOKEN=a.control_token,HORIZON_NATIVE_RESOURCE_ID='CPU-R4-SYSTEM',HORIZON_NATIVE_CORE_MODE='auto')
    env.update(HORIZON_NATIVE_CPU_PACKAGES=plan['packages_env'],HORIZON_NATIVE_CPU_BUDGETS=plan['budgets_env'])
    ifma_mode=a.ifma
    if not a.self_test and ifma_mode is None:
        ifma_mode=profile.get('cpu_ifma','auto')
    if ifma_mode not in (None,'auto','off'):raise ValueError('cpu_ifma must be auto or off')
    env['HORIZON_NATIVE_IFMA']='0' if ifma_mode=='off' else '1'
    env['PATH']=str(exe.parent)+os.pathsep+env.get('PATH','')
    options=dict(Threads=a.threads,RefreshInterval=1,LogDebug='No',RawOutput='Yes',APIPort=0,SieveWorkers=1)
    if a.self_test:
        options.update(Mode='Benchmark',Difficulty=256,PrimeTableLimit=1000000,SieveBits=16,SieveIterations=1,BenchmarkTimeLimit=3)
    else:
        options.update(wallet_options(a.config,profile) if a.mining_mode=='solo' else pool_options(a.config,profile))
        options.update(Mode='Solo' if a.mining_mode=='solo' else 'Pool',PrimeTableLimit=250000000,SieveBits=25,SieveIterations=16,ConstellationPattern='0,2,4,2,4,6,2')
        if a.mining_mode=='solo':options['Rules']='segwit'
        env.update(HORIZON_NATIVE_AFFINE_ROOTS='1',HORIZON_NATIVE_AFFINE_PRIME_AXIS='1',HORIZON_NATIVE_COMPACT_PRESIEVE='1',HORIZON_NATIVE_COMPACT_SEGMENTS='1',HORIZON_IFMA_WINDOW='1',HORIZON_IFMA_SPARSE_REDC='1',HORIZON_IFMA_SPARSE_BAND17='1',HORIZON_CPU_IFMA_LAZY='1')
        if a.threads>1:env['HORIZON_NATIVE_ASSIST_SIEVE']='1'
    console=None
    if not a.self_test:
        console=open_cpu_console(a.threads,options['Host'],options['Port'],a.console,a.no_color,a.mining_mode,options.get('PayoutAddress',''),plan)
        console.emit('Connecting; credentials are not displayed. Q / Ctrl+C requests a graceful stop.')
    conf=state/('native-'+uuid.uuid4().hex+'.conf')
    with conf.open('x',encoding='utf-8') as stream:stream.write(''.join(f'{k}={v}\n' for k,v in options.items()))
    os.chmod(conf,0o600)
    with (state/'native.stdout.log').open('ab') as out,(state/'native.stderr.log').open('ab') as err:
        child=subprocess.Popen([str(exe),str(conf)],cwd=state,env=env,stdout=out,stderr=err,creationflags=subprocess.CREATE_NO_WINDOW if os.name=='nt' else 0)
        def cleanup_child():
            if child.poll() is None:
                stop.touch(exist_ok=True)
                try:child.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    child.terminate()
                    try:child.wait(timeout=5)
                    except subprocess.TimeoutExpired:child.kill();child.wait(timeout=5)
            if console:console.close()
        atexit.register(cleanup_child)
        save(owner,dict(pid=child.pid,sha256=digest))
        # Windows birth must match the kernel FILETIME rather than spawn time.
        if os.name=='nt':
            import ctypes
            from ctypes import wintypes as w
            k=ctypes.WinDLL('kernel32',use_last_error=True)
            k.OpenProcess.argtypes=[w.DWORD,w.BOOL,w.DWORD];k.OpenProcess.restype=w.HANDLE
            k.GetProcessTimes.argtypes=[w.HANDLE]+[ctypes.POINTER(w.FILETIME)]*4;k.CloseHandle.argtypes=[w.HANDLE]
            handle=k.OpenProcess(0x1000,False,child.pid);times=[w.FILETIME() for _ in range(4)]
            if not handle or not k.GetProcessTimes(handle,*[ctypes.byref(v) for v in times]):raise OSError('CPU birth identity unavailable')
            k.CloseHandle(handle);birth=((times[0].dwHighDateTime<<32)|times[0].dwLowDateTime)/10000000-11644473600
        else:
            ticks=int(pathlib.Path(f'/proc/{child.pid}/stat').read_text().rsplit(')',1)[1].split()[19])
            boot=int(next(line.split()[1] for line in pathlib.Path('/proc/stat').read_text().splitlines() if line.startswith('btime ')))
            birth=boot+ticks/os.sysconf('SC_CLK_TCK')
        started=datetime.datetime.fromtimestamp(birth,datetime.timezone.utc).isoformat(timespec='milliseconds').replace('+00:00','Z')
        attachment=a.attachment or state/'attachment.json'
        save(attachment,dict(schema='horizon-riecoin-external-attachment-v1',run_id='RC8-CPU-'+str(child.pid),run_role='CONSTANT',resource_kind='cpu',cpu_threads=a.threads,cpu_thread_control=env['HORIZON_NATIVE_THREADS_FILE'],cpu_thread_control_token=a.control_token,backend_pid=child.pid,backend_started_utc=started,backend_executable=str(exe),backend_sha256=digest,stage_executable=str(exe),stage_sha256=digest,gpu_uuid='CPU-R4-SYSTEM',gpu_pci='CPU:0',telemetry_events=str(events),protocol_events=str(events),freshness_ms=10000))
        if console:console.change_threads=lambda delta:write_thread_delta(console,child.pid,state,a.control_token,delta)
        stopping=False;deadline=time.monotonic()+40 if a.self_test else None
        event_log=None
        def request_stop(*unused):
            nonlocal stopping
            if not stopping:stop.touch(exist_ok=True);stopping=True
        signal.signal(signal.SIGINT,request_stop)
        if hasattr(signal,'SIGTERM'):signal.signal(signal.SIGTERM,request_stop)
        if hasattr(signal,'SIGHUP'):signal.signal(signal.SIGHUP,request_stop)
        while child.poll() is None:
            if not a.self_test:
                if event_log is None and events.exists():event_log=events.open(encoding='utf-8',errors='replace')
                if event_log:
                    while True:
                        offset=event_log.tell();line=event_log.readline()
                        if not line:break
                        if not line.endswith('\n'):event_log.seek(offset);break
                        try:value=json.loads(line)
                        except ValueError:continue
                        project_native_event(value,console)
                console.tick()
                if console.stop_requested or console.closed:request_stop()
            request=state/'stop-request.json'
            if request.exists():
                value=json.loads(request.read_text())
                if value.get('backend_pid')==os.getpid() and value.get('control_token')==a.control_token:request_stop()
            if deadline and time.monotonic()>deadline:
                request_stop()
                try:child.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    # Only this exact child is terminated, never a discovered
                    # production PID. Do not leave a timed-out test mining.
                    child.kill();child.wait(timeout=5)
                raise TimeoutError('Finite CPU benchmark exceeded its bound; owned child stopped')
            time.sleep(.1)
        if event_log:event_log.close()
        if console:console.close()
        atexit.unregister(cleanup_child)
        if child.returncode:raise RuntimeError('Native CPU exited with an error; inspect private diagnostics')
        if a.self_test:
            with (state/'native.stdout.log').open('rb') as stream:
                stream.seek(max(0,(state/'native.stdout.log').stat().st_size-65536))
                text=stream.read(65536).decode('utf-8',errors='replace')
            if 'Benchmark' not in text:raise RuntimeError('CPU benchmark did not execute')
            print(json.dumps(dict(test='native CPU finite benchmark',exit_code=0,sha256=digest,events_bytes=events.stat().st_size if events.exists() else 0)))
    return 0
if __name__=='__main__':
    try:sys.exit(main())
    except Exception as error:print(str(error),file=sys.stderr);sys.exit(1)
