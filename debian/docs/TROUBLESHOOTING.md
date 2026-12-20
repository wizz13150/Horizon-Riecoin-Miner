# Debian RC8 troubleshooting

Start with bash setup-debian.sh check. Read the selected CLI README and ../QUALIFICATION.json; retained Windows/Ubuntu/RC6 reports are not current Debian certification.

| Symptom | Action |
|---|---|
| Missing Python/Rich/runtime library | Use setup-debian.sh runtime or repair-runtime and review exact loader errors. CPU needs libcurl.so.4 (libcurl4 on Debian12, libcurl4t64 on Debian13). The corrected GPU backend links Boost.JSON statically; GMP/OpenSSL remain system dependencies. |
| NVIDIA driver unavailable | Native Debian needs its own working driver. WSL uses the Windows host driver; do not install Linux display drivers there. A QA chroot needs the complete host driver closure, not only /usr/lib/wsl/lib. |
| Unsupported device/driver | The CUDA engine needs NVIDIA compute capability 8.6+ and a CUDA 12.8-compatible driver. Other cards are not supported. |
| Wrong/multiple devices | GPU --list-devices lists 1-based IDs. Select gpu.count/devices in existing config.json; CPU uses cpu.count/devices. All detected devices remain visible. |
| Configuration failure | Edit the existing pool/solo section in config.json, including inline username/password and enabled flag. No separate account file is used. Do not publish credentials. |
| Pool versus wallet outcomes | --mode pool uses share ACKs; --mode solo uses correlated wallet submitblock outcomes. Unknown wallet outcome is not rejection or acceptance. |
| Missing/corrupt tables | GPU --prepare-data DIRECTORY generates and verifies all required production files. Invalid final files are not silently overwritten. |
| First preparation seems idle | It reports one updating terminal line, then the dashboard. Non-terminal/lines mode reports rare phase transitions; --json keeps preparation diagnostics on stderr. Ctrl+C cancels owned preparation. |
| Interrupted .preparing file | Re-run preparation; only size/SHA256-valid output is published. Preserve corrupt user files for diagnosis and allow temporary disk space. |
| No speed or incomplete average | A source must deliver real counts. Partial60s windows remain partial; missing/stale multi-GPU sources make rates unknown. No guessed throughput is substituted. |
| Frozen Q0..Q4 on GPU | These tuple classes have no audit source and remain unknown; individual member tests are not class counts. V8/V9 require real compatible GMP64 rare-tail evidence. |
| Stop requested, process draining | Use the same --state-dir with --status/--stop on GPU, or Q/Ctrl+C in the owned console. Do not force-kill a guessed PID. Pending/unknown outcomes stay explicit. |
| State already owned | Stop the actual owner or use a separate state directory for an intentionally independent instance; do not race two owners. |
| Table console unavailable | Use --console lines or a real UTF-8 terminal. Rich is provided by python3-rich. |
| Difference from a GUI/older rate | Compare work geometry, actual profile/driver, per-job preparation and the source/observed clock boundary; historical peaks are not a controlled baseline. |

Private logs are under --state-dir/runs. Review and redact credentials, addresses, endpoints and private paths before sharing. Include RC version, exact executable hashes, OS/driver, the error phase and drain outcome.
