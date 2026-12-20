"""Emit the existing Horizon CPU observation contract from Linux /proc."""
import argparse, json, pathlib, time
p=argparse.ArgumentParser();p.add_argument('--parent',type=int,required=True);p.add_argument('--live',action='store_true');a=p.parse_args()
parent=pathlib.Path('/proc')/str(a.parent)/'stat'
def birth():
    try:return parent.read_text().rsplit(')',1)[1].split()[19]
    except (OSError,IndexError):return None
token=birth();previous=None
name=next((line.split(':',1)[1].strip() for line in pathlib.Path('/proc/cpuinfo').read_text().splitlines() if line.startswith('model name')), 'CPU')
while token is not None and birth()==token:
    fields=list(map(int,pathlib.Path('/proc/stat').read_text().splitlines()[0].split()[1:9]))
    total=sum(fields);idle=fields[3]+fields[4];cpu={'Name':name,'DeviceID':'CPU0'}
    if previous and total>previous[0]:cpu['LoadPercentage']=100*(1-(idle-previous[1])/(total-previous[0]))
    previous=(total,idle)
    print(json.dumps({'cpus':[cpu]}),flush=True)
    if not a.live:break
    time.sleep(1)
