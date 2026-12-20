"""Runtime preflight: no mining, account access or GPU kernel launch."""
import argparse,ctypes,ctypes.util,json,pathlib,subprocess,sys
APP=pathlib.Path(__file__).resolve().parent
p=argparse.ArgumentParser();p.add_argument('--gpu',action='store_true');a=p.parse_args();failures=[]
binaries=[APP/'GapMiner-Horizon']
if a.gpu:binaries += [APP.parent/'cli/riecoin-gpu/bin/riecoin-r346',APP.parent/'cli/riecoin-gpu/bin/riecoin-network-backend']
for binary in binaries:
    if not binary.is_file():
        failures.append('Missing release payload: '+str(binary));continue
    result=subprocess.run(['ldd',str(binary)],text=True,capture_output=True)
    missing=[line.strip() for line in result.stdout.splitlines() if 'not found' in line]
    if missing:failures.append(binary.name+': '+', '.join(missing))
    elif result.returncode:failures.append(binary.name+': shared-library inspection failed')
if a.gpu:
    try:
        driver=ctypes.CDLL('libcuda.so.1');code=driver.cuInit(0)
        if code:raise RuntimeError('NVIDIA driver initialization returned '+str(code))
        count=ctypes.c_int();code=driver.cuDeviceGetCount(ctypes.byref(count))
        if code or count.value<1:raise RuntimeError('No CUDA device is available')
        print(json.dumps(dict(cuda_devices=count.value,gpu_kernel_launched=False)))
    except (OSError,RuntimeError,subprocess.TimeoutExpired) as error:failures.append(str(error))
for failure in failures:print('ERROR:',failure,file=sys.stderr)
print('PREFLIGHT_FAILED' if failures else 'PREFLIGHT_PASS')
sys.exit(bool(failures))
