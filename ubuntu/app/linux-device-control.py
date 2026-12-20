"""Native Linux control adapter; existing miners retain proof/network ownership."""
import argparse,datetime,fcntl,hashlib,importlib.util,json,os,pathlib,subprocess,sys,time
APP=pathlib.Path(__file__).resolve().parent
PYTHON=str(pathlib.Path(sys.executable).resolve())
DATA=pathlib.Path(os.environ['HORIZON_RELEASE_DATA'])
def read(p):return json.loads(p.read_text(encoding='utf-8-sig'))
def write(p,v):
    p.parent.mkdir(parents=True,exist_ok=True);tmp=p.with_suffix('.tmp')
    tmp.write_text(json.dumps(v),encoding='utf-8');os.chmod(tmp,0o600);os.replace(tmp,p)
def identity(pid):
    proc=pathlib.Path('/proc')/str(pid)
    fields=(proc/'stat').read_text().rsplit(')',1)[1].split()
    if fields[0]=='Z':raise ProcessLookupError(pid)
    boot=int(next(line.split()[1] for line in pathlib.Path('/proc/stat').read_text().splitlines() if line.startswith('btime ')))
    return [str((proc/'exe').resolve(strict=True)),boot*1000+int(fields[19])*1000//os.sysconf('SC_CLK_TCK')]
def active(p):
    if not p.exists():return None
    value=read(p)
    try:return value if identity(value['pid'])==value['linux_identity'] else None
    except (OSError,KeyError,IndexError):return None

def native_owner(state, gpu):
    """Recover only the packaged backend bound to this profile and GPU."""
    cli_path=APP.parent/'cli/riecoin-gpu/riecoin_cli.py'
    spec=importlib.util.spec_from_file_location('horizon_riecoin_control',cli_path)
    cli=importlib.util.module_from_spec(spec);spec.loader.exec_module(cli)
    native=cli.owner(state/'cli')
    if not native:return None
    exe,born=identity(native['pid'])
    expected=(cli_path.parent/'bin/riecoin-network-backend').resolve()
    attachment=read(state/'external-attachment.json')
    if (pathlib.Path(exe)!=expected or attachment['backend_pid']!=native['pid'] or
        attachment['gpu_uuid'].lower()!=gpu.lower() or
        attachment['backend_started_utc']!=datetime.datetime.fromtimestamp(born/1000,datetime.timezone.utc).isoformat(timespec='milliseconds').replace('+00:00','Z')):
        raise ValueError('Backend ownership changed; no control action')
    return cli,native

def request_stop(coin,state,owner,gpu):
    if coin=='riecoin':
        bound=native_owner(state,gpu)
        if bound:bound[0].stop(bound[1])
    elif owner:
        attachment=read(state/'common-attachment.json')
        if attachment['pid']!=owner['pid']:raise ValueError('Attachment changed; no stop sent')
        run=attachment['run_id']
        if not run.startswith('common-p0-') or not run[len('common-p0-'):].isdigit():raise ValueError('Invalid run identity')
        (state/'runs'/run/'stop.request').write_text('operator requested graceful stop')

def publish_lease(state,lease,coin,env):
    write(state/'control-owner.json',lease)
    if lease.get('gui_pid'):
        with (state/'gui-lifetime.log').open('ab') as guard_log:
            subprocess.Popen([PYTHON,str(APP/'linux-gui-lifetime.py'),coin,str(lease['pid'])],
                env=env,stdout=guard_log,stderr=guard_log,start_new_session=True)

def needs_preparation(engine,destination):
    # Presence is only a generation decision, never an integrity decision:
    # the CLI always hashes every admission file before starting the backend.
    entries=read(engine/'riecoin-data-manifest.json')['files']
    return any(not (destination/pathlib.Path(entry['path'])).is_file() for entry in entries)
def main():
    p=argparse.ArgumentParser();p.add_argument('coin',choices=['riecoin']);p.add_argument('--gpu',required=True);p.add_argument('--action',choices=['start','stop'],required=True);a=p.parse_args()
    state=DATA/a.coin;state.mkdir(parents=True,exist_ok=True)
    with (state/'transition.lock').open('a') as lock:
        fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        owner=active(state/'control-owner.json')
        if owner and owner['gpu_uuid'].lower()!=a.gpu.lower():raise ValueError('Another GPU owns this miner; stop its card first')
        if a.action=='stop':
            request_stop(a.coin,state,owner,a.gpu)
            return
        if owner:return
        if a.coin=='riecoin' and native_owner(state,a.gpu):return
        gui={};gui_pid=int(os.environ.get('HORIZON_GUI_PID','0'))
        if gui_pid:
            gui_identity=identity(gui_pid)
            if pathlib.Path(gui_identity[0])!=APP/'GapMiner-Horizon':raise ValueError('Unexpected GUI identity')
            gui=dict(gui_pid=gui_pid,gui_identity=gui_identity)
        # The card, from the CLI's own NVIDIA inventory.
        spec=importlib.util.spec_from_file_location('horizon_riecoin_devices',APP.parent/'cli/riecoin-gpu/riecoin_cli.py')
        cli_devices=importlib.util.module_from_spec(spec);spec.loader.exec_module(cli_devices)
        selected=[d for d in cli_devices.devices() if d['uuid'].lower()==a.gpu.lower()]
        if len(selected)!=1:raise ValueError('Selected GPU is missing or ambiguous. Refresh the hardware selection.')
        d=selected[0];gpu,pci=d['uuid'],d['pci']
        # Tab 02 profiles: a card whose profile names another pool account starts on that account's own file. The window
        # sets HORIZON_RIECOIN_CARD_POOL_CONFIG for this start only; the file must sit in this profile's riecoin-accounts folder.
        pool_file=DATA/'riecoin-pool.json';card_pool=os.environ.get('HORIZON_RIECOIN_CARD_POOL_CONFIG')
        if card_pool:
            card_pool=pathlib.Path(card_pool).resolve();accounts=(DATA/'riecoin-accounts').resolve()
            if accounts not in card_pool.parents or not card_pool.is_file():raise ValueError('The pool account of this card profile is missing. Save the profiles again in CONFIG.')
            pool_file=card_pool
        if d['compute']<8.6:raise ValueError('The CUDA engine (RC9) needs an NVIDIA GPU with compute capability 8.6 or newer')
        env=os.environ.copy();stamp=str(time.time_ns())
        engine=APP.parent/'cli/riecoin-gpu';cli=engine/'riecoin_cli.py'
        # Preparation progress is streamed into the existing UI control receipt.
        if needs_preparation(engine,DATA/'prepared'):
            subprocess.run([PYTHON,str(cli),'--prepare-data',str(DATA/'prepared')],check=True)
        basis=DATA/'prepared/backend/riecoin-prime-inverse-cache-v1/154529a28f6b8356b2c6a20635a29d1f878b836bf63388a74f615c5d36e42ca7.rcpi'
        args=[PYTHON,'-u',str(cli),'--mine','--gpu',gpu,'--config',str(pool_file),'--state-dir',str(state/'cli'),'--data-dir',str(DATA/'prepared/data/riecoin'),'--basis',str(basis)]
        with (state/(stamp+'.stdout.log')).open('wb') as out,(state/(stamp+'.stderr.log')).open('wb') as err:
            child=subprocess.Popen(args,cwd=engine,env=env,stdout=out,stderr=err,start_new_session=True)
        lease=dict(pid=child.pid,linux_identity=identity(child.pid),gpu_uuid=gpu,**gui)
        write(state/'control-owner.json',lease)
        deadline=time.monotonic()+90
        while time.monotonic()<deadline:
            owner_path=state/'cli/owner.json'
            if owner_path.exists():
                native=read(owner_path)
                try:exe,born=identity(native['pid'])
                except OSError:time.sleep(.1);continue
                started_utc=datetime.datetime.fromtimestamp(born/1000,datetime.timezone.utc).isoformat(timespec='milliseconds').replace('+00:00','Z')
                if pathlib.Path(exe).name!='riecoin-network-backend':raise ValueError('Unexpected backend identity')
                runtime=read(engine/'package.json')['platforms']['linux-x64'];stage=engine/runtime['stage']
                write(state/'external-attachment.json',dict(schema='horizon-riecoin-external-attachment-v1',run_id='CONTINUOUS-R346-'+str(native['pid']),gpu_uuid=gpu,gpu_pci=pci,backend_pid=native['pid'],backend_started_utc=started_utc,backend_executable=exe,backend_sha256=hashlib.sha256(pathlib.Path(exe).read_bytes()).hexdigest(),stage_executable=str(stage),stage_sha256=runtime['sha256'][runtime['stage']].lower(),protocol_events=str(pathlib.Path(native['live_state'])/'protocol-events.jsonl'),telemetry_events=native['log'],freshness_ms=10000))
                # The native worker owns mining, regardless of frontend lifetime.
                lease.update(pid=native['pid'],linux_identity=[exe,born])
                publish_lease(state,lease,a.coin,env)
                return
            if child.poll() is not None:raise RuntimeError('Miner exited during startup; inspect private run diagnostics')
            time.sleep(.1)
        raise RuntimeError('Still starting; no forced stop was issued. Inspect private diagnostics.')
if __name__=='__main__':
    try:main()
    except Exception as error:print(str(error),file=sys.stderr);sys.exit(1)
