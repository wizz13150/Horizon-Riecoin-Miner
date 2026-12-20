"""Initialize a private Linux profile, then launch the unchanged Horizon UI."""
import hashlib,json,os,pathlib,sys
APP=pathlib.Path(__file__).resolve().parent
data=pathlib.Path(os.environ.get('HORIZON_RELEASE_DATA',str(pathlib.Path.home()/'.local/share/Horizon/RC4'))).expanduser().resolve()
data.mkdir(parents=True,exist_ok=True);os.chmod(data,0o700)
def create(name,value):
    path=data/name
    if not path.exists():
        with path.open('x',encoding='utf-8') as f:json.dump(value,f,indent=2)
        os.chmod(path,0o600)
create('settings.json',{})
(data/'riecoin').mkdir(exist_ok=True)
python=pathlib.Path(sys.executable).resolve()
runtime=data/'linux-runtime.json';tmp=runtime.with_suffix('.tmp')
tmp.write_text(json.dumps(dict(python_path=str(python),python_sha256=hashlib.sha256(python.read_bytes()).hexdigest())));os.chmod(tmp,0o600);os.replace(tmp,runtime)
env=os.environ.copy()
env['HORIZON_GUI_PID']=str(os.getpid())
env.update(HORIZON_RELEASE_DATA=str(data),HORIZON_PORTABLE_RELEASE='1',HORIZON_LINUX_RUNTIME=str(runtime),HORIZON_RIECOIN_STATE_ROOT=str(data/'riecoin'),HORIZON_RIECOIN_EXTERNAL_ATTACHMENT=str(data/'riecoin/external-attachment.json'))
env['PATH']='/usr/lib/wsl/lib:'+str(python.parent)+':'+env.get('PATH','')
env['HORIZON_RELEASE_RUNTIME']=str(APP)
env['HORIZON_RIECOIN_NATIVE_ATTACHMENT']=str(data/'riecoin/native-cpu-attachment.json')
env['HORIZON_RIECOIN_EXTERNAL_ATTACHMENTS']=env['HORIZON_RIECOIN_NATIVE_ATTACHMENT']
env['HORIZON_RIECOIN_POOL_CONFIG']=str(data/'riecoin-pool.json')
env['HORIZON_RIECOIN_CREDENTIAL_FILE']=str(data/'riecoin-account.conf')
env['LD_LIBRARY_PATH']='/usr/lib/wsl/lib:'+env.get('LD_LIBRARY_PATH','')
os.execve(APP/'GapMiner-Horizon',[str(APP/'GapMiner-Horizon'),*sys.argv[1:]],env)
