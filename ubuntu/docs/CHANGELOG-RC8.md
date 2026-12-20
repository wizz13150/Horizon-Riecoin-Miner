RC8 Riecoin GPU engine for Linux (2026-12-10): the RC7 "Silver R346" engine in cli/riecoin-gpu/bin/riecoin-r346 is replaced by the RC8 engine built from source/riecoin-gpu-rc8-r256, and the launcher sets the same engine switches as the Windows RC8 launcher. Offline replay on an RTX 3090 (WSL2 Ubuntu 24.04, same real 1132-bit job and same fixed range as the Windows RC8 engine): identical counters 2443819,126204,6508,6508,6508,929,88,9. Not yet tested: a live pool session on Linux, a hardware run on Debian 12, sizes above 1184 bits on Linux.

# Horizon RC8 - Linux changes

## What changed

- `cli/riecoin-gpu/bin/riecoin-r346` is the RC8 engine (SHA-256 591a4f95f131026eb5ba56b87450ea3c825473271e3b6cf6d82cd1fe42262d8b), the same source as the Windows RC8 engine. One binary for both archives: built on Debian 12 (GCC 12.2, CUDA 12.8, glibc 2.36 baseline; needs glibc 2.34 or later), it also runs on Ubuntu 24.04.
- `cli/riecoin-gpu/riecoin_cli.py` passes the engine the same switches as the Windows RC8 launcher (`app/riecoin-device-control.ps1`).
- `cli/riecoin-gpu/package.json` pins the new engine hash.
- `build-gpu.sh` builds the GPU engine from `source/riecoin-gpu-rc8-r256` (target `riecoin-r346`) with primesieve 12.16 from `source/third_party/primesieve-src-v12.16`. The RC7 engine source stays in `source/riecoin-silver-r346`.
- Labels and manifests say RC8; `RC8-CONTENTS.json` and `RC8-INTEGRITY.json` replace the RC7 files.
- Nothing else changed: CPU engine, network backend, data generator and all other engines are the RC7 binaries, byte for byte.

## Source changes that made the Linux build possible

- `linux-compat/windows.h`: POSIX stand-in for the few Win32 host calls of the engine (file I/O, rename, monotonic clock, thread id). Used only when the target is not Windows.
- `M129Prefix28Resource.cuh`: POSIX branch for the sealed resource read and its SHA-256.
- `M129DetachedPipeline.cuh`: one pointer cast (64-bit counter type differs between Windows and Linux).
- `CMakeLists.txt`: the two primesieve paths are settable (`R168_PRIMESIEVE_INCLUDE`, `R168_PRIMESIEVE_LIBRARY`).
- The CUPTI trace adapter (`M157_NATIVE_TRACE_CAPABLE`) is Windows-only and is switched off on Linux; it is a measurement tool, not part of mining.

## Measured

Offline replay, RTX 3090, WSL2 Ubuntu 24.04, real 1132-bit pool job, fixed range of 2^34 positions, card shared with another miner (speeds are therefore not comparable):

| Engine | Counters (tested, first prime, ..., five or more) |
|---|---|
| RC8 Windows | 2443819,126204,6508,6508,6508,929,88,9 |
| RC8 Linux | 2443819,126204,6508,6508,6508,929,88,9 |

## Not tested

- A live pool session with the Linux launcher.
- A run on Debian 12 hardware (the binary was built there, and run on Ubuntu 24.04 under WSL2).
- Sizes above 1184 bits on Linux (proven on Windows by offline replays only).
- `build-gpu.sh` end to end from this archive (the engine was built with the same options by the recipe in `source/riecoin-gpu-rc8-r256/tools-rc8`).
