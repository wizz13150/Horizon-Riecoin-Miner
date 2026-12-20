# Horizon Riecoin RC9

A Riecoin-only miner: one graphical interface and command-line miners, CPU and GPU.

| System | Graphical interface | Command line |
|---|---|---|
| Windows 10/11 x64 | `Horizon.exe` | `cli\riecoin-gpu\riecoin-gpu.cmd` (GPU), `app\riecoin-native-control.py` (CPU) |
| Ubuntu 24.04 x64 | `./Horizon` | `cli/riecoin-cpu`, `cli/riecoin-gpu` |
| Debian 12 x64 | — (command line only) | `cli/riecoin-cpu`, `cli/riecoin-gpu` |

## GPU engine

- **CUDA (RC9)**: NVIDIA cards with compute capability 8.6 or newer (RTX 30xx and later).

## Interface

Six tabs: 01 Mining (cards, live counters, survival and yield graphs, mining animation with 8 scenes),
02 Config, 03 Pool, 04 Riecoin Science, 05 Archive, 06 Vanity (RIC address generator).
Your Riecoin history from earlier Horizon releases is kept: the edition uses the same settings and data folders.
Horizon Riecoin and the full Horizon cannot run at the same time (shared lock).

## First start

1. Unpack the archive in a folder you own.
2. Windows: run `Horizon.exe`, or `cli\riecoin-gpu\riecoin-gpu.cmd --help` in a terminal. Ubuntu: `bash tools/install-runtime.sh --check`, then `./Horizon`.
   Debian: `bash setup-debian.sh`, then `cli/riecoin-gpu/riecoin-gpu --help`.
3. Enter your pool and wallet in 02 Config / 03 Pool. No account or wallet is shipped.

## Building from source

Everything needed is in `source/`:
`horizon-ui` (interface, Qt 6), `riecoin-gpu-a21bk` (CUDA engine RC9),
`riecoin-cpu-native-ifma` (CPU engine), `riecoin-network-backend-silver` (stratum backend), `data-tools`, `third_party`.
Windows: `BUILD-WINDOWS.ps1` (MSYS2 UCRT64). Ubuntu: `build.sh`, `build-gpu.sh`. Debian: `build-gpu.sh`.

## Integrity

`EDITION-INTEGRITY.json` lists the SHA-256 of every file of this package.

## Licences

See `licenses/`.
