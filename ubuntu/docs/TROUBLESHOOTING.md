# Troubleshooting

Start with `bash setup-debian.sh check`. It is read-only and prints no accounts.

| Symptom | Action |
|---|---|
| Missing Python, Rich, GMP or OpenSSL | Run `bash setup-debian.sh runtime`; use `repair-runtime` to reinstall those packages. |
| Missing libcuda.so.1 / no NVIDIA device | Install or repair the native NVIDIA driver. In WSL, update the Windows host driver; do not install Linux display drivers. The launcher adds /usr/lib/wsl/lib when present. |
| CUDA PTX/driver incompatibility | Update to a CUDA12.8-capable driver. Do not copy toolkit stub libcuda files into the runtime. |
| Permission denied on launcher | Extract the tar.gz in Linux, retaining its executable bits; use `chmod +x cli/riecoin-gpu/riecoin-gpu cli/riecoin-gpu/bin/*` if a transfer removed them. |
| Multiple GPUs detected | List them with --list-devices (1-based IDs and UUIDs), then choose them in the "gpu" section of config.json ("devices": [{"id": 2}] or "all"). |
| Unsupported compute capability | The CUDA engine needs NVIDIA compute capability 8.6+ (RTX 30xx and later). Other cards are not supported. |
| Out of GPU memory | Close competing GPU miners/applications. A 6GB-or-larger card is recommended, not a substitute for a measured memory test. |
| Missing/corrupt data | Run --prepare-data on your data root. Valid files are reused. Move an invalid final table aside for diagnosis; it is never silently overwritten. |
| Interrupted .preparing file | Re-run preparation. A verified file is recovered; an incomplete file is preserved with an interrupted suffix. Allow temporary disk space. |
| Configuration/account binding failure | Check host, port, payout address and account file reference in both generated files. Do not share passwords in a bug report. |
| Authorized but no mining | Inspect the work/state in the dashboard and private logs. Preparation is real work; a missing speed stays unavailable. |
| Stop requested but still running | Wait for drain and acknowledgements. Check --status with the same state directory. Do not force-kill a guessed PID. |
| State directory already owned | Use the existing console's stop action or a different directory for a genuinely independent instance. Never launch concurrent benchmarks on one GPU. |
| Table unavailable / noninteractive output | Use --console lines, or a real UTF-8 terminal with TERM set. Rich is provided by the python3-rich Debian package. |
| A rate differs from Golden | Compare target/primorial, binary/profile, device/driver and measurement definition. Historical peak rates are not a controlled baseline. |

Private logs live under `--state-dir/runs`. Before sharing logs, review them for account/address and host-path information. A useful bug report includes RC version, source/binary hashes, Debian version, GPU/driver, command with private paths/account redacted, error phase and whether graceful shutdown completed.
