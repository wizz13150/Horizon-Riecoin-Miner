"""Standalone Riecoin CLI. No UI, wallet secret, GPU identity or host path embedded."""
import argparse, atexit, contextlib, csv, ctypes, hashlib, json, os, pathlib, re, signal, subprocess, sys, time, uuid, shutil
# Windows package: its bundled Python has no rich, so the package carries it in vendor/ (searched last).
if (pathlib.Path(__file__).resolve().parent/'vendor').is_dir(): sys.path.append(str(pathlib.Path(__file__).resolve().parent/'vendor'))
# Windows: a redirected output would use the ANSI code page and fail on the dashes and symbols of the console.
if os.name=='nt':
    for _stream in (sys.stdout,sys.stderr):
        if _stream is not None and not _stream.isatty():_stream.reconfigure(encoding='utf-8',errors='replace')
from mining_config import read_profile
from gpu_resources import inventory_devices, plan_devices, PoolLedger, SourceMeasure, project

ROOT = pathlib.Path(__file__).resolve().parent
ENGINE = os.environ.get('RIECOIN_CLI_ENGINE', 'gpu')
NAME = 'riecoin-' + ENGINE
OFFSETS = '114023297140211,114189340938131,114355384736051'

def parser():
    # argparse's exclusive-group wrapping differs between Python3.11/3.14.
    # Pin the documented usage only; option declarations remain authoritative.
    usage=('%(prog)s [-help] (--version | --check | --self-test | --mine |\n'
           '                   --status | --stop | --prepare-data DIRECTORY |\n'
           '                   --list-devices) [--data-dir DATA_DIR] [--basis BASIS]\n'
           '                   [--mode {pool,solo}] [--config FILE]\n'
           '                   [--state-dir STATE_DIR] [--duration SECONDS]\n'
           '                   [--session-seconds SECONDS] [--json]\n'
           '                   [--console {auto,table,lines}] [--no-color]')
    p = argparse.ArgumentParser(prog=NAME, add_help=False, usage=usage,
        description='Horizon Riecoin RC9 GPU - standalone pool or wallet-solo miner; no UI required.')
    p.add_argument('-help', '--help', '-h', action='help', help='show this help and exit')
    mode = p.add_mutually_exclusive_group(required=True)
    mode.add_argument('--version', action='store_true', help='print the CLI build label and exit')
    mode.add_argument('--check', action='store_true', help='verify package/config and selected NVIDIA identities; no mining or pool connection')
    mode.add_argument('--self-test', action='store_true', help='run backend protocol/proof tests; no pool or GPU work')
    mode.add_argument('--mine', action='store_true', help='mine in foreground; Ctrl+C requests a graceful drain')
    mode.add_argument('--status', action='store_true', help='show the owned GPU children status')
    mode.add_argument('--stop', action='store_true', help='request graceful stop of only owned children in --state-dir')
    if ENGINE == 'gpu':
        mode.add_argument('--prepare-data', type=pathlib.Path, metavar='DIRECTORY', help='generate and SHA-256-verify deterministic tables locally; no GPU or pool needed')
        mode.add_argument('--list-devices', action='store_true', help='list all detected NVIDIA GPUs with 1-based IDs/UUIDs; no mining')
        p.add_argument('--data-dir', type=pathlib.Path, default=ROOT/'prepared/data/riecoin', help='deterministic base/wide table directory (default: prepared/data/riecoin beside CLI)')
        p.add_argument('--basis', type=pathlib.Path, default=ROOT/'prepared/backend/riecoin-prime-inverse-cache-v1/154529a28f6b8356b2c6a20635a29d1f878b836bf63388a74f615c5d36e42ca7.rcpi', help='admitted prime/inverse .rcpi table file (default: bundled prepared/backend basis)')
    else:
        p.add_argument('--threads', type=int, default=min(os.cpu_count() or 1, 256), help='CPU worker threads (default: detected logical CPUs, max 256)')
    p.add_argument('--mode', choices=('pool', 'solo'), default='pool', help='pool (default) or wallet solo via getblocktemplate/submitblock')
    p.add_argument('--config', type=pathlib.Path, default=ROOT/'config.json', metavar='FILE', help='one editable pool/solo configuration (default: config.json beside this CLI)')
    p.add_argument('--state-dir', type=pathlib.Path, default=pathlib.Path.home()/'.horizon-riecoin'/ENGINE, help='private logs/control state; separate directory per instance (default: ~/.horizon-riecoin/gpu)')
    p.add_argument('--duration', type=int, default=0, metavar='SECONDS', help='nonnegative seconds before drain, including startup (default: 0 = continuous)')
    p.add_argument('--session-seconds', type=int, default=3600, metavar='SECONDS', help='maximum GPU work duration, >=30; default 3600; new network work can end it earlier')
    p.add_argument('--json', action='store_true', help='emit filtered JSON events instead of the readable console (default: readable)')
    p.add_argument('--console', choices=('auto','table','lines'), default='auto', help='auto: dashboard on a terminal; table: dashboard; lines: append-only text (default: auto)')
    p.add_argument('--no-color', action='store_true', help='disable dashboard colors (default: colors enabled)')
    return p

def save(p, value):
    p.parent.mkdir(parents=True, exist_ok=True)
    tmp = p.with_name(p.name+'.'+uuid.uuid4().hex+'.tmp')
    with open(tmp, 'x', encoding='utf-8') as f:
        json.dump(value, f, indent=2); f.flush(); os.fsync(f.fileno())
    try: os.chmod(tmp, 0o600)
    except OSError: pass
    os.replace(tmp, p)

def digest(p):
    h=hashlib.sha256()
    with open(p,'rb') as f:
        for block in iter(lambda:f.read(1024*1024),b''): h.update(block)
    return h.hexdigest().upper()

def identity(pid):
    if os.name != 'nt':
        p=pathlib.Path('/proc')/str(pid)
        # /proc exposes different path prefixes through chroot/bind mounts.
        # Bind identity to executable bytes and process birth, not that spelling.
        return ['sha256:'+digest(p/'exe'), (p/'stat').read_text().rsplit(')',1)[1].split()[19]]
    from ctypes import wintypes as w
    k=ctypes.WinDLL('kernel32',use_last_error=True)
    k.OpenProcess.argtypes=[w.DWORD,w.BOOL,w.DWORD];k.OpenProcess.restype=w.HANDLE
    k.CloseHandle.argtypes=[w.HANDLE]
    k.QueryFullProcessImageNameW.argtypes=[w.HANDLE,w.DWORD,w.LPWSTR,ctypes.POINTER(w.DWORD)]
    k.GetProcessTimes.argtypes=[w.HANDLE]+[ctypes.POINTER(w.FILETIME)]*4
    h=k.OpenProcess(0x1000,False,pid)
    if not h: raise OSError('process unavailable')
    try:
        size=w.DWORD(32768); buf=ctypes.create_unicode_buffer(size.value)
        times=[w.FILETIME() for _ in range(4)]
        if not k.QueryFullProcessImageNameW(h,0,buf,ctypes.byref(size)) or not k.GetProcessTimes(h,*[ctypes.byref(t) for t in times]): raise OSError('process identity unavailable')
        return [buf.value.casefold(),str((times[0].dwHighDateTime<<32)|times[0].dwLowDateTime)]
    finally: k.CloseHandle(h)

def owner(state):
    p=state/'owner.json'
    if not p.exists(): return None
    v=json.loads(p.read_text(encoding='utf-8'))
    if v.get('schema') == 'riecoin-gpu-owners-v1':
        children = []
        for child in v.get('children', []):
            try:
                if identity(child['pid']) == child['identity']:
                    children.append(child)
            except (OSError, ProcessLookupError):
                if os.name!='nt' and (pathlib.Path('/proc')/str(child['pid'])).exists():
                    raise ValueError('Owned process identity is inaccessible; refusing a second start.')
        return dict(v, children=children) if children else None
    try:
        actual=identity(v['pid'])
        if actual==v['identity']: return v
        if os.name!='nt' and actual[1]==v['identity'][1] and not v['identity'][0].startswith('sha256:'):
            # Read-only compatibility with an old path-based owner receipt.
            if actual[0]=='sha256:'+digest(pathlib.Path(v['identity'][0])): return v
            raise ValueError('Running legacy owner cannot be authenticated; use Ctrl+C in its console.')
        return None
    except (OSError, ProcessLookupError):
        if os.name!='nt' and (pathlib.Path('/proc')/str(v['pid'])).exists():
            raise ValueError('Owned process exists but its identity is inaccessible; refusing a second start.')
        return None

def stop(v):
    requested = 0
    for child in v.get('children', [v]):
        try:
            if identity(child['pid']) != child['identity']:
                continue
        except (OSError, ProcessLookupError):
            continue
        save(pathlib.Path(child['live_state'])/'stop-request.json',dict(schema='riecoin-graceful-stop-v1',action='drain',backend_pid=child['pid'],control_token=child['token'],request_id=uuid.uuid4().hex))
        requested += 1
    return requested

def nvidia_smi():
    smi='nvidia-smi.exe' if os.name=='nt' else 'nvidia-smi'
    if os.name=='nt' and not shutil.which(smi):
        for parent in (pathlib.Path(os.environ.get('SystemRoot','C:/Windows'))/'System32',pathlib.Path(os.environ.get('ProgramFiles','C:/Program Files'))/'NVIDIA Corporation'/'NVSMI'):
            if (parent/smi).exists(): smi=str(parent/smi);break
    if os.name!='nt' and pathlib.Path('/usr/lib/wsl/lib/nvidia-smi').exists(): smi='/usr/lib/wsl/lib/nvidia-smi'
    return smi

def devices():
    smi=nvidia_smi()
    rows=[]
    try: text=subprocess.check_output([smi,'--query-gpu=index,uuid,pci.bus_id,name,compute_cap','--format=csv,noheader,nounits'],text=True,stderr=subprocess.DEVNULL)
    except (OSError,subprocess.SubprocessError): text=''  # no NVIDIA driver
    for row in csv.reader(text.splitlines()):
        index,uid,pci,name,cc=map(str.strip,row)
        rows.append(dict(index=index,uuid=uid,pci=pci,name=name,compute=float(cc),vendor='NVIDIA'))
    return rows

def verify_package():
    m=json.loads((ROOT/'package.json').read_text(encoding='utf-8'))
    if m['engine']!=ENGINE: raise ValueError('engine/package mismatch')
    platform='windows-x64' if os.name=='nt' else 'linux-x64'
    m.update(m['platforms'][platform])
    for rel, expected in m['sha256'].items():
        p=(ROOT/rel).resolve()
        if not p.is_relative_to(ROOT) or digest(p)!=expected.upper(): raise ValueError('package integrity failure: '+rel)
    return m

def lock_state(state):
    state.mkdir(parents=True,exist_ok=True,mode=0o700)
    f=open(state/'instance.lock','a+b');f.seek(0)
    try:
        if os.name=='nt':
            import msvcrt
            if f.read(1)==b'': f.write(b'0');f.flush()
            f.seek(0);msvcrt.locking(f.fileno(),msvcrt.LK_NBLCK,1)
        else:
            import fcntl
            fcntl.flock(f,fcntl.LOCK_EX|fcntl.LOCK_NB)
    except OSError:
        f.close();raise ValueError('this state directory is already owned by a running CLI')
    return f

def backend_config(package, folder, local):
    """Debian's backend reads the pool account inline. The Windows and Ubuntu backends read it from a
    private account file beside the per-GPU config (package.json backend_contract.pool_credentials)."""
    contract=package.get('backend_contract',{})
    allowed=contract.get('minimum_prime_count')
    if allowed is not None and local.get('minimum_prime_count',allowed[0]) not in allowed:
        raise ValueError('this package\'s network backend submits shares of {} primes; minimum_prime_count {} needs the Debian package'.format(allowed[0],local['minimum_prime_count']))
    if contract.get('pool_credentials')!='account_file' or ('username' not in local and 'password' not in local):
        return local
    local=dict(local);username=local.pop('username','');password=local.pop('password','')
    if allowed is not None:local.pop('minimum_prime_count',None)
    values=dict(mode='pool',host=local.get('host',''),port=local.get('port',''),payout_address=local.get('payout_address',''),username=username,password=password)
    if any(not isinstance(v,(str,int)) or isinstance(v,bool) or any(c in str(v) for c in '\r\n\0') for v in values.values()):
        raise ValueError('pool host, port, payout address, username and password must be single-line values')
    account=folder/'pool.account.conf';tmp=account.with_name(account.name+'.'+uuid.uuid4().hex+'.tmp')
    with open(tmp,'x',encoding='utf-8') as f:
        f.write(''.join('{}={}\n'.format(k,v) for k,v in values.items()));f.flush();os.fsync(f.fileno())
    try: os.chmod(tmp,0o600)
    except OSError: pass
    os.replace(tmp,account)
    local['credential_source']=account.name
    return local

def selected_fields(profile, mode):
    """Public fields are applied or rejected, never silently ignored."""
    fields = {'schema', 'network_mining_enabled', 'gpu', 'gpu_uuid', 'gpu_pci'}
    fields.update({'network', 'host', 'port', 'minimum_prime_count', 'payout_address',
                   'username', 'password', 'observability_gate'} if mode == 'pool'
                  else {'rpc_host', 'rpc_port', 'rpc_username', 'rpc_password',
                        'payout_address', 'rpc_scheme', 'rpc_path'})
    if set(profile) - fields:
        raise ValueError('Unsupported GPU configuration fields: '+', '.join(sorted(set(profile)-fields)))
    if mode == 'pool' and profile.get('observability_gate', 'ready-full-horizon-network-runtime') != 'ready-full-horizon-network-runtime':
        raise ValueError('Legacy internal observability gate does not match this backend')
    return {key: value for key, value in profile.items() if key not in ('gpu', 'gpu_uuid', 'gpu_pci')}


def child_environment(args, device):
    env=os.environ.copy()
    for key in list(env):
        if key.startswith('ASTRA_') or key in ('CUDA_VISIBLE_DEVICES','HORIZON_CPU_THREADS','HORIZON_CPU_CACHE','HORIZON_RIECOIN_BASIS','HORIZON_RIECOIN_DATA'):
            env.pop(key)
    env.update(CUDA_VISIBLE_DEVICES=device['uuid'],CUDA_DEVICE_ORDER='PCI_BUS_ID',
               HORIZON_RIECOIN_DATA=str(args.data_dir.resolve()),HORIZON_RIECOIN_BASIS=str(args.basis.resolve()),
               ASTRA_CUDA_WAIT_POLICY='block',ASTRA_A95_PLANES='32',ASTRA_A93_FRONTIER_GROUPS='8',ASTRA_R178_PHASES='1',
               # RC8 (2026-12-10): same engine switches as the Windows launcher; see docs/CHANGELOG-RC8.md.
               ASTRA_A93_AUDIT='0',ASTRA_A94_DIAGNOSTIC='0',ASTRA_CLAUDE_DEEP_OCCUPANCY='1',ASTRA_CLAUDE_MIDDLE_OCCUPANCY='1',ASTRA_CLAUDE_ROOT_PLANE_THREADS='1024',ASTRA_CLAUDE_DENSE_MIN_BITS='288',ASTRA_CLAUDE_WIDE_LOW_PRIMORIAL='1',ASTRA_R105_OWNED_BANK='1',ASTRA_R101_EAGER_Q0='1',ASTRA_R103_SEPARATE_OBSERVERS='1',ASTRA_CLAUDE_BANK_DENSE='1',ASTRA_R100_BANK_DEPENDENCIES='1',ASTRA_R60_PACKET_SLOTS='8',ASTRA_CLAUDE_TAIL_THRESHOLD='4096',ASTRA_CLAUDE_TAIL_WAIT_MS='1000',ASTRA_CLAUDE_Q1_WAIT_MS='1000',ASTRA_M183_FUSED_PACK_TERMINAL_COUNT='1',ASTRA_CLAUDE_TEST_WORDS='auto',ASTRA_CLAUDE_TEST_MEMBERS='36',
               # RC9 (2026-12-13): A21bk switches, same as the Windows RC9 launcher; see docs/CHANGELOG-RC9.md.
               ASTRA_A13_ROWS='1',ASTRA_A13_V0_PLANES='8',ASTRA_A16='1',ASTRA_A21='1',ASTRA_A21_ABBA='0',ASTRA_A21_FUSE='1',ASTRA_A21_PAIR='1',ASTRA_A21_WORKER='0',ASTRA_A21_VERIFY='0',ASTRA_A15_DEPTH_G='16',ASTRA_C8_J='1')
    # RC9: the eight deep bands (primes 8-16 G) are built on first start by bin/bandes-profondes; the engine checks their SHA-256.
    bands=ROOT/'bandes-profondes'
    if len(list(bands.glob('deltaG-*.u32')))!=8:
     print('RC9: building the deep sieve bands (primes 8-16 G, once, about 1.4 GB)...',flush=True);bands.mkdir(exist_ok=True)
     subprocess.run([str(ROOT/'bin'/('bandes-profondes.exe' if os.name=='nt' else 'bandes-profondes')),'8','16',str(bands)],check=True)
    env['ASTRA_A15_DIR']=str(bands.resolve())
    # RC9: one optimized path on every card. The deep sieve depth follows the free memory of the card (13 Dec, RTX 3090, 1132 bits: 16 G = 16.5 GB, 12 G = 13.8 GB, 8 G without pair = 11.2 GB).
    smi=nvidia_smi()
    try: free=int(subprocess.check_output([smi,'--id='+device['uuid'],'--query-gpu=memory.free','--format=csv,noheader,nounits'],text=True).split()[0])
    except Exception: free=0
    depth,pair=('16','1') if free>=18500 else (('12','1') if free>=15000 else ('8','0'))
    env.update(ASTRA_A15_DEPTH_G=depth,ASTRA_A21_PAIR=pair)
    print('RC9: free card memory '+str(free)+' MiB -> deep sieve depth '+depth+' G',file=sys.stderr,flush=True)
    return env


def raw_event(console, event, device_id, multiple):
    # This allow-list never includes accounts, credentials, proof or RPC payloads.
    keys=('phase','terminal_status','e2e_c_s','prp_per_second','prp_s_secondary',
          'accepted','rejected','stale','errors','submitted','pending_submissions',
          'target_bits','candidate_bits','height','r','r_vector','r_vector_scope',
          'r_star_q7_exact','q7_exact','q0_entered','q0_passed','bridge_elapsed_s',
          'tuple_counts','processing_counts_scope','member_classified','member_tested','member_prp_passed',
          'network_block_confirmed','block_id','submission_id')
    safe={key:event[key] for key in keys if key in event}
    if multiple:safe['device_id']=device_id
    if safe:console.emit(json.dumps(safe),structured=True)


def main():
    invocation_started=time.monotonic()
    a=parser().parse_args(['--help'] if sys.argv[1:]==['/help'] else None)
    state=a.state_dir.expanduser().resolve()
    if ENGINE!='gpu':raise ValueError('Use the standalone CPU CLI for CPU mining')
    if a.version:
        print(NAME+' RC9');return 0
    if a.status or a.stop:
        owned=owner(state)
        requested=stop(owned) if a.stop and owned else 0
        children=owned.get('children',[owned]) if owned else []
        print(json.dumps(dict(running=bool(owned),stop_requested=bool(requested),
              state_dir=str(state),devices=[dict(device_id=row.get('device_id',1),pid=row['pid']) for row in children])))
        return 0
    if a.list_devices:
        inventory=inventory_devices(devices())
        for row in inventory:row.update(selected=False,state='DETECTED')
        print(json.dumps(inventory,indent=2));return 0
    package=verify_package();backend=ROOT/package['backend'];stage=ROOT/package['stage']
    if a.self_test:return subprocess.call([str(backend),'--self-test'])
    if a.prepare_data:
        from prepare_data import prepare, Progress
        with Progress(a.console,sys.stderr if a.json else sys.stdout) as progress:
            prepare(a.prepare_data,progress=progress)
        return 0
    if a.duration<0 or a.session_seconds<30:raise ValueError('duration >=0 and session-seconds >=30 required')
    profile=read_profile(a.config.expanduser().resolve(),a.mode)
    cfg=selected_fields(profile,a.mode)
    rows=devices()
    inventory,selected=plan_devices(rows,profile.get('gpu'))
    # Explicit old inline bindings remain readable, but cannot silently select or
    # override a different inventory device.
    for key,field in (('gpu_uuid','uuid'),('gpu_pci','pci')):
        hint=profile.get(key)
        if hint and (len(selected)!=1 or selected[0][field]!=hint):
            raise ValueError('Legacy '+key+' conflicts with gpu.devices selection')
    wallet_cfg=None
    if a.mode=='solo' and package.get('backend_contract',{}).get('minimum_prime_count')==[5]:
        raise ValueError('solo mining needs the Debian package (its backend submits strict seven-prime blocks); this package mines on pools')
    if a.mode=='solo':
        from wallet_adapter import checked_config, SoloAdapter
        wallet_cfg=checked_config(cfg)
    with lock_state(state),contextlib.ExitStack() as files:
        if owner(state):raise ValueError('an owned miner already uses this state directory')
        run=state/'runs'/(time.strftime('%Y%m%dT%H%M%S')+'-'+uuid.uuid4().hex[:8])
        run.mkdir(parents=True,mode=0o700)
        from console import Console
        console=Console(a.json);console.mining_mode=a.mode
        children=[];started=invocation_started;draining=False;failure=None
        metadata=dict(engine='GPU',devices=inventory,gpu=selected[0]['name'],compute=selected[0]['compute'],
                      pool='{}:{}'.format(cfg.get('host',''),cfg.get('port')),mining_mode=a.mode)
        if wallet_cfg:metadata.update(pool='{}:{}'.format(wallet_cfg['rpc_host'],wallet_cfg['rpc_port']),
                                     mining_address=wallet_cfg['payout_address'])
        console.device_focus=selected[0]['device_id']
        def manifest():
            return dict(schema='riecoin-gpu-owners-v1',children=[child['owner'] for child in children if 'owner' in child])
        def request_stop(*_):
            nonlocal draining
            if not draining:
                stop(manifest());draining=True
                console.emit('Drain requested; waiting for verified work and acknowledgements.')
                for child in children:child['model'].state='DRAINING'
        def cleanup():
            # A fresh identity check is required even for an atexit receipt.
            stop(manifest())
            for child in children:
                if child['adapter'] is not None:child['adapter'].close()
            console.close()
        atexit.register(cleanup)
        try:
            for device in selected:
                folder=run/('gpu-'+str(device['device_id']));folder.mkdir(mode=0o700)
                adapter=SoloAdapter(wallet_cfg,folder/'wallet-events.jsonl') if wallet_cfg else None
                local=adapter.pool_config(1) if adapter else dict(cfg)
                local['observability_gate']='ready-full-horizon-network-runtime'
                local.update(gpu_uuid=device['uuid'],gpu_pci=device['pci'])
                config=folder/'pool.json';save(config,backend_config(package,folder,local))
                model=Console(record_proofs=False);model.mining_mode=a.mode;model.started=console.started
                model.emit=lambda *_args,**_kwargs:None
                child=dict(device=device,folder=folder,adapter=adapter,config=config,cfg=local,
                           env=child_environment(a,device),model=model,ledger=PoolLedger(),measure=SourceMeasure(),exited=False)
                children.append(child)
                check=subprocess.run([str(backend),'--config-check','--config',str(config)],
                                     env=child['env'],capture_output=True,text=True)
                if not check.returncode and adapter:
                    try:
                        event=next(json.loads(line) for line in check.stdout.splitlines() if line.startswith('{'))
                        if event.get('minimum_prime_count')!=7:raise ValueError()
                    except (StopIteration,ValueError):
                        raise ValueError('solo requires the corrected backend strict-seven submission contract') from None
                if a.json:
                    for line in check.stdout.splitlines():
                        try:event=json.loads(line)
                        except ValueError:continue
                        if isinstance(event,dict):raw_event(console,event,device['device_id'],len(selected)>1)
                else:
                    print('Configuration GPU {}: {}'.format(device['device_id'],'PASS (offline)' if not check.returncode else 'FAILED'),flush=True)
                if check.returncode:return check.returncode
            if a.check:return 0
            if not cfg['network_mining_enabled']:raise ValueError('network mining is disabled in your config')
            from prepare_data import verify_mining_data,prepare,Progress
            with Progress(a.console,sys.stderr if a.json else sys.stdout) as progress:
                try:verify_mining_data(a.data_dir.resolve(),a.basis.resolve(),progress=progress)
                except ValueError:
                    if a.data_dir.resolve()!=(ROOT/'prepared/data/riecoin').resolve() or a.basis.resolve()!=(ROOT/'prepared/backend/riecoin-prime-inverse-cache-v1/154529a28f6b8356b2c6a20635a29d1f878b836bf63388a74f615c5d36e42ca7.rcpi').resolve():raise
                    prepare(ROOT/'prepared',progress=progress)
                    verify_mining_data(a.data_dir.resolve(),a.basis.resolve(),progress=progress)
            with contextlib.redirect_stdout(sys.stderr if a.json else sys.stdout):
                print('Horizon Riecoin RC9 | GPU',flush=True)
                print(('Wallet: '+metadata['pool'] if wallet_cfg else 'Pool: '+metadata['pool']),flush=True)
                if wallet_cfg:print('Mining address: '+wallet_cfg['payout_address'],flush=True)
                print('Selected GPU IDs: '+', '.join(str(row['device_id']) for row in selected),flush=True)
                print('Metrics and outcomes: all selected GPUs; shared delivered-counter wall intervals.',flush=True)
                print('No rate is pool-credited hashrate; preparation is not hidden.',flush=True)
                print('Ctrl+C / Q requests safe drain of only owned children.',flush=True)
            project(console,metadata,children)
            console.open_dashboard(metadata,a.console,a.no_color)
            console_parent=os.getppid() if sys.stdin.isatty() else None
            signal.signal(signal.SIGINT,request_stop);signal.signal(signal.SIGTERM,request_stop)
            if hasattr(signal,'SIGHUP'):signal.signal(signal.SIGHUP,request_stop)
            try:
                for child in children:
                    if draining:break
                    device=child['device'];adapter=child['adapter'];folder=child['folder']
                    if adapter:
                        local=adapter.start();local.update(gpu_uuid=device['uuid'],gpu_pci=device['pci'])
                        if local.get('minimum_prime_count')!=7:raise ValueError('wallet adapter lost strict-seven binding')
                        save(child['config'],backend_config(package,folder,local))
                    token=uuid.uuid4().hex;live=folder/'live-state'
                    args=[str(backend),'--live','--config',str(child['config']),'--stage-exe',str(stage),
                          '--live-state',str(live),'--control-token',token,'--positions','524288',
                          '--primorial-number','114','--primorial-offset','114023297140211',
                          '--device','0','--difficulty-offset','0','--factor-origin','0',
                          '--production-session-seconds',str(a.session_seconds),
                          '--production-max-batches','15728640','--rejected-audit-per-stage','8']
                    output=files.enter_context(open(folder/'backend.jsonl','wb'))
                    errors=files.enter_context(open(folder/'backend.stderr.log','wb'))
                    process=subprocess.Popen(args,env=child['env'],cwd=ROOT,stdout=output,stderr=errors,
                              creationflags=subprocess.CREATE_NEW_PROCESS_GROUP if os.name=='nt' else 0,
                              start_new_session=os.name!='nt')
                    child['process']=process
                    child['owner']=dict(pid=process.pid,identity=identity(process.pid),token=token,
                         device_id=device['device_id'],gpu_uuid=device['uuid'],live_state=str(live),log=str(folder/'backend.jsonl'))
                    save(state/'owner.json',manifest())
                    child['telemetry']=files.enter_context(open(folder/'backend.jsonl',encoding='utf-8',errors='replace'))
            except (OSError,ValueError,subprocess.SubprocessError) as error:
                failure=error;request_stop()
            console.emit('Waiting for verified wallet work...' if wallet_cfg else 'Connecting to the pool; waiting for verified work...')
            def consume(child,event):
                if not isinstance(event,dict):return
                console.proof_source_count=len(selected)
                console.validated_event(dict(event,source_id=child['device']['device_id']))
                child['ledger'].event(event,time.monotonic())
                child['measure'].event(event,time.monotonic())
                projected=event
                if event.get('phase')=='network_summary':
                    # Completed-stage summaries overlap live snapshots and lack
                    # the current per-member cohort. Keep their raw provenance,
                    # but never replace current PRP ratios with window totals.
                    projected={key:value for key,value in event.items() if key not in
                               ('q0_entered','q0_passed','r','r_vector','member_classified','member_tested','member_prp_passed')}
                child['model'].event(projected)
                if a.json:raw_event(console,event,child['device']['device_id'],len(selected)>1)
            def read_events(child,final=False):
                telemetry=child.get('telemetry')
                if telemetry:
                    while True:
                        position=telemetry.tell();line=telemetry.readline()
                        if not line:break
                        if not line.endswith('\n') and not final:
                            telemetry.seek(position);break
                        try:event=json.loads(line)
                        except ValueError:continue
                        consume(child,event)
                adapter=child['adapter']
                if adapter:
                    while not adapter.events.empty():consume(child,adapter.events.get())
            while any('process' in child and not child['exited'] for child in children):
                for child in children:
                    if 'process' not in child or child['exited']:continue
                    process=child['process'];code=process.poll()
                    try:read_events(child,code is not None)
                    except (OSError,ValueError) as error:
                        failure=error;request_stop()
                    if child['adapter'] is not None and child['adapter'].failure:
                        failure=ValueError('wallet adapter failed');request_stop()
                    if code is not None:
                        child['exited']=True
                        if code!=0:
                            failure=ValueError('owned backend failed');request_stop()
                project(console,metadata,children)
                if draining:console.state='DRAINING'
                console.tick()
                if (a.duration and time.monotonic()-started>=a.duration) or console.closed or console.stop_requested or (console_parent is not None and os.getppid()!=console_parent):
                    request_stop()
                if any('process' in child and not child['exited'] for child in children):time.sleep(0.25)
            # A backend exit is not proof that its wallet RPC has finished.
            deadline=time.monotonic()+10
            while any(child['model'].wallet_pending for child in children) and time.monotonic()<deadline:
                for child in children:read_events(child,True)
                project(console,metadata,children);console.tick()
                if any(child['model'].wallet_pending for child in children):time.sleep(0.1)
            # Final wallet events are collected before shutting down its owned adapter.
            for child in children:
                if child['adapter'] is not None:
                    child['adapter'].close();read_events(child,True)
                    remaining=list(child['model'].wallet_pending)
                    if remaining:
                        save(child['folder']/'wallet-unresolved.json',dict(schema='riecoin-wallet-unresolved-v1',
                             block_ids=remaining,outcome='unknown',reason='controller_rpc_drain_timeout',retry_allowed=False))
                        for block_id in remaining:
                            consume(child,dict(phase='wallet_block_unknown',block_id=block_id,
                                    network_block_confirmed=False,outcome_boundary='controller_rpc_drain_timeout'))
            project(console,metadata,children)
            console.state='ERROR' if failure else 'STOPPED'
            console.tick()
            if failure:console.emit('Owned GPU group failed; inspect its retained private logs.')
            print('Owned backends exited; private logs retained.',flush=True,file=sys.stderr if a.json else sys.stdout)
            return 2 if failure else 0
        finally:
            cleanup();atexit.unregister(cleanup)

if __name__=='__main__':
    try: sys.exit(main())
    except KeyboardInterrupt:
        sys.exit(130)
    except (OSError,ValueError,KeyError,subprocess.SubprocessError) as e:
        print(NAME+': '+str(e),file=sys.stderr);sys.exit(2)
