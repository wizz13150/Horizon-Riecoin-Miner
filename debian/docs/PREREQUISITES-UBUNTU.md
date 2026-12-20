> Historical/sibling-platform reference only. The retained evidence and commands below apply to the release/platform they explicitly name, not the corrected Debian RC8 CPU/GPU binaries. Current usage is in the two CLI READMEs and BUILD.md; current qualification is in ../QUALIFICATION.json. Do not run Windows/Ubuntu installation commands from this Debian folder.

# Ubuntu prerequisites and repair

This binary candidate targets Ubuntu 24.04, x86-64. It is a complete GUI package,
not a standalone Ubuntu CLI product. Debian's separate product is Riecoin GPU CLI.

## Runtime packages

From the extracted Ubuntu folder:

```sh
bash tools/install-runtime.sh --check
bash tools/install-runtime.sh --install
python3 app/check-linux.py
```

The first command reports missing packages without elevation or changes. The
second installs only missing packages through Ubuntu's configured repositories.
It requests sudo when needed. `--repair` reinstalls the listed runtime packages;
it does not remove user profiles or reinstall the miner. `--help` lists all modes.

The script rejects other distributions, Ubuntu versions and CPU architectures
instead of guessing package names. It never modifies a GPU driver, CUDA toolkit,
wallet configuration, firewall, pool account or payout address.

## GPU

The CUDA engine targets NVIDIA compute capability 8.6 or newer. Host code targets generic x86-64, not a personal CPU.
Install a driver compatible with CUDA 12.8 using NVIDIA's platform instructions.
The CUDA compiler is required only for source builds, not for launching this
package.

On WSL, GPU access comes from the Windows driver. Do not install a Linux kernel
GPU driver inside WSL. WSLg is needed for the GUI. On native Ubuntu, use a working
desktop session. Do not launch the GUI from an unrelated SSH display session.

```sh
python3 app/check-linux.py --gpu
bash Horizon
```

The GPU preflight loads the driver and lists the usable cards. It starts no mining job and uses no account. Passing it does
not prove mining, pool availability or performance. Real finite mining checks are
still required on a new hardware/driver combination.

## Accounts, wallet and generated data

Configure your own pool account and payout address in the GUI.

Riecoin generates about 1.7 GB of deterministic admission data on first use.
Allow additional disk space for private logs and history. Keep the private profile
when upgrading; never copy it into an archive intended for redistribution.

For missing Qt libraries, run the runtime check/repair. For a missing display,
use the desktop session and check its display environment; reinstalling CUDA will
not fix a Qt display connection.
