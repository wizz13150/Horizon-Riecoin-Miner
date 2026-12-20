"""One CPU engine and lifecycle shared by the GUI and standalone CLI."""
import argparse, datetime, hashlib, json, os, pathlib, signal, subprocess, sys, time, uuid

APP=pathlib.Path(__file__).resolve().parent
def save(path,value):
    path.parent.mkdir(parents=True,exist_ok=True)
    temporary=path.with_name(path.name+'.'+uuid.uuid4().hex+'.tmp')
    with temporary.open('x',encoding='utf-8') as stream:json.dump(value,stream);stream.flush();os.fsync(stream.fileno())
    os.chmod(temporary,0o600);os.replace(temporary,path)

def main():
    p=argparse.ArgumentParser(description='Horizon Riecoin RC9 CPU; one native engine with runtime ISA admission')
    modes=p.add_mutually_exclusive_group(required=True)
    modes.add_argument('--live', '--mine', action='store_true')
    modes.add_argument('--self-test',action='store_true')
    modes.add_argument('--version',action='store_true')
    p.add_argument('--config',type=pathlib.Path)
    p.add_argument('--state-dir','--live-state',type=pathlib.Path,default=pathlib.Path.home()/'.horizon-riecoin/cpu')
    p.add_argument('--attachment',type=pathlib.Path)
    p.add_argument('--threads',type=int,default=max(1,(os.cpu_count() or 1)//2))
    p.add_argument('--control-token',default=uuid.uuid4().hex)
    a=p.parse_args()
    package=json.loads((APP/'native-cpu/package.json').read_text())
    exe=(APP/'native-cpu'/package['executable']).resolve()
    digest=hashlib.sha256(exe.read_bytes()).hexdigest()
    if digest.lower()!=package['sha256'].lower():raise ValueError('CPU payload integrity mismatch')
    if a.version:print(json.dumps(package));return 0
    if not 1<=a.threads<=max(1,os.cpu_count() or 1):raise ValueError('Threads exceed the detected logical CPU capacity')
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
    env['PATH']=str(exe.parent)+os.pathsep+env.get('PATH','')
    options=dict(Threads=a.threads,RefreshInterval=1,LogDebug='No',RawOutput='Yes',APIPort=0,SieveWorkers=1)
    if a.self_test:
        options.update(Mode='Benchmark',Difficulty=256,PrimeTableLimit=1000000,SieveBits=16,SieveIterations=1,BenchmarkTimeLimit=3)
    else:
        if not a.config:raise ValueError('--config is required for mining')
        config=json.loads(a.config.read_text())
        if not config.get('network_mining_enabled'):raise ValueError('Pool mining is not enabled in the supplied config')
        account={}
        for line in pathlib.Path(config['credential_source']).read_text().splitlines():
            if '=' in line and not line.lstrip().startswith(('#',';')):
                key,value=line.split('=',1);account[key.strip().lower()]=value.strip()
        if not account.get('username'):raise ValueError('Pool username is missing')
        options.update(Mode='Pool',Host=config['host'],Port=int(config['port']),Username=account['username'],Password=account.get('password',''),PrimeTableLimit=250000000,SieveBits=25,SieveIterations=16,ConstellationPattern='0,2,4,2,4,6,2')
        env.update(HORIZON_NATIVE_AFFINE_ROOTS='1',HORIZON_NATIVE_AFFINE_PRIME_AXIS='1',HORIZON_NATIVE_COMPACT_PRESIEVE='1',HORIZON_NATIVE_COMPACT_SEGMENTS='1',HORIZON_IFMA_WINDOW='1',HORIZON_IFMA_SPARSE_REDC='1',HORIZON_IFMA_SPARSE_BAND17='1',HORIZON_CPU_IFMA_LAZY='1')
        if a.threads>1:env['HORIZON_NATIVE_ASSIST_SIEVE']='1'
    conf=state/('native-'+uuid.uuid4().hex+'.conf')
    with conf.open('x',encoding='utf-8') as stream:stream.write(''.join(f'{k}={v}\n' for k,v in options.items()))
    os.chmod(conf,0o600)
    with (state/'native.stdout.log').open('ab') as out,(state/'native.stderr.log').open('ab') as err:
        child=subprocess.Popen([str(exe),str(conf)],cwd=state,env=env,stdout=out,stderr=err,creationflags=subprocess.CREATE_NO_WINDOW if os.name=='nt' else 0)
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
        save(attachment,dict(schema='horizon-riecoin-external-attachment-v1',run_id='RC7-CPU-'+str(child.pid),run_role='CONSTANT',resource_kind='cpu',cpu_threads=a.threads,cpu_thread_control=env['HORIZON_NATIVE_THREADS_FILE'],cpu_thread_control_token=a.control_token,backend_pid=child.pid,backend_started_utc=started,backend_executable=str(exe),backend_sha256=digest,stage_executable=str(exe),stage_sha256=digest,gpu_uuid='CPU-R4-SYSTEM',gpu_pci='CPU:0',telemetry_events=str(events),protocol_events=str(events),freshness_ms=10000))
        stopping=False;deadline=time.monotonic()+40 if a.self_test else None
        def request_stop(*unused):
            nonlocal stopping
            if not stopping:stop.touch(exist_ok=True);stopping=True
        signal.signal(signal.SIGINT,request_stop)
        if hasattr(signal,'SIGTERM'):signal.signal(signal.SIGTERM,request_stop)
        while child.poll() is None:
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
        if child.returncode:raise RuntimeError('Native CPU exited with an error; inspect private diagnostics')
        if a.self_test:
            text=(state/'native.stdout.log').read_text(errors='replace')
            if 'Benchmark' not in text:raise RuntimeError('CPU benchmark did not execute')
            print(json.dumps(dict(test='native CPU finite benchmark',exit_code=0,sha256=digest,events_bytes=events.stat().st_size if events.exists() else 0)))
    return 0
if __name__=='__main__':
    try:sys.exit(main())
    except Exception as error:print(str(error),file=sys.stderr);sys.exit(1)
