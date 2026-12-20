# Horizon Riecoin

A Riecoin-only miner: a CUDA GPU engine for NVIDIA cards, a native CPU engine, a desktop interface for Windows and Ubuntu,
and command-line miners for Windows, Ubuntu and Debian.

![Horizon Riecoin, 01 Mining](images/01-mining.png)

| | |
|---|---|
| ![06 Vanity](images/06-vanity.png) | ![riecoin-gpu command line](images/cli-gpu-dashboard.svg) |
| **06 Vanity**: RIC addresses with your own prefix, keys kept in locked memory until exported | **riecoin-gpu**: the GPU command-line miner for Windows, Ubuntu and Debian (here its dashboard) |
| ![04 Riecoin Science](images/04-science.png) | ![03 Pool](images/03-pool.png) |
| **04 Riecoin Science**: the Tuple Lens, your tuples and every block of the Riecoin chain against null models | **03 Pool**: your pool accounts, one per profile if you like |

## Systems

| System | Desktop interface | Command line |
|---|---|---|
| Windows 10/11 x64 | yes (`Horizon.exe`) | GPU: `cli\riecoin-gpu\riecoin-gpu.cmd`; CPU: `app\python\python.exe app\riecoin-native-control.py` |
| Ubuntu 24.04 x64 | yes (`./Horizon`) | `cli/riecoin-gpu`, `cli/riecoin-cpu` |
| Debian 12 x64 | no | `cli/riecoin-gpu`, `cli/riecoin-cpu` |

## Download

Packages are attached to each release (see **Releases**): `Horizon-Riecoin-RC9-Windows.zip`,
`Horizon-Riecoin-RC9-Ubuntu.tar.gz`, `Horizon-Riecoin-RC9-Debian.tar.gz`, with `SHA256SUMS.txt`.
Every package also carries `EDITION-INTEGRITY.json`, the SHA-256 of each of its files.

## Documentation

The **[wiki](https://github.com/wizz13150/Horizon-Riecoin-Miner/wiki)** covers installation on each system, every tab of the interface, the command lines,
the configuration file, building from source and troubleshooting.

## GPU engine

- **CUDA (RC9)**: NVIDIA cards with compute capability 8.6 or newer (RTX 30xx and later). See [GPU engine](https://github.com/wizz13150/Horizon-Riecoin-Miner/wiki/GPU-engines).

## Repository layout

Each folder holds the complete sources and scripts of one package; executables, libraries and generated data are only
in the release archives.

- `windows/`: `BUILD-WINDOWS.ps1`, `source/` (interface `horizon-ui`, CUDA engine `riecoin-gpu-a21bk`,
  CPU engine `riecoin-cpu-native-ifma`, stratum backend
  `riecoin-network-backend-silver`, `data-tools`, `third_party`), launcher and runtime scripts in `app/`, `docs/`.
- `ubuntu/`: the same sources with `build.sh` and `build-gpu.sh`, runtime scripts in `app/` and `cli/`, `docs/`.
- `debian/`: command-line package, `setup-debian.sh` and `build-gpu.sh`, `docs/`.
- `images/`: the screenshots shown on this page. The documentation is in the [wiki](https://github.com/wizz13150/Horizon-Riecoin-Miner/wiki).

## Licences

See `licenses/` in each folder and [Licences](https://github.com/wizz13150/Horizon-Riecoin-Miner/wiki/Licences).
