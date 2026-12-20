"""Bind the Linux UI to the exact locally built host and CUDA payloads."""
import hashlib,pathlib
root=pathlib.Path(__file__).resolve().parents[1]
values={name:hashlib.sha256((root/path).read_bytes()).hexdigest() for name,path in [
    ('Engine','app/miner/gapminer'),('Cuda','app/miner/gapminer-cuda.so'),
    ('CpuBenchmark','app/miner/cpu-crt-bench'),('GpuBenchmark','app/miner/gpu-crt-bench')]}
header=root/'source/horizon-ui/src/qt/frontier/linux_payload_identity.h'
header.write_text('#pragma once\nnamespace LinuxPayloadIdentity {\n'+''.join(f'inline constexpr auto {name}="{value}";\n' for name,value in values.items())+'}\n',encoding='utf-8')
print('Linux UI bound to the exact built payloads.')
