# Debian RC8 handoff and boundaries

This folder delivers Riecoin CPU and NVIDIA GPU CLIs, both pool and wallet-solo modes. It is not the sibling Windows/Ubuntu GUI package. Use the CLI READMEs, BUILD.md and ../QUALIFICATION.json for current instructions and evidence; retained RC3..RC6 patch/validation material is historical.

| Responsibility | Location |
|---|---|
| CPU wrapper/controller | cli/riecoin-cpu/riecoin-cpu; app/riecoin-native-control.py |
| CPU arithmetic, topology and wallet/pool clients | source/riecoin-cpu-native-ifma/; matching source/riecoin-bronze-r167 header |
| GPU public configuration and owned children | cli/riecoin-gpu/riecoin_cli.py; gpu_resources.py |
| GPU wallet protocol/serialization | cli/riecoin-gpu/wallet_adapter.py |
| Human projection, no proof generation | Each CLI's console.py and dashboard.py |
| Verified fresh data preparation | cli/riecoin-gpu/prepare_data.py; source/data-tools/ |
| GPU proof/network backend | source/riecoin-network-backend-silver/src/network/ |
| CUDA arithmetic/admission | source/riecoin-silver-r346/ |

## Real boundaries

Linux uses native process identity and authenticated filesystem stop requests, not emulated Windows handles or pipes. A stale PID cannot authorize control. Owned workers/children drain; timeout, unexpected disconnection and unknown wallet results remain visible.

R346 requires NVIDIA compute capability8.6 or newer. All detected devices remain in inventory; gpu.count/devices choose startup eligibility. Its Linux path does not acquire the Windows persistent GPU-atlas owner: full per-job preparation remains a real cost. No Windows/Linux rate parity is implied.

The Debian-only scientific sources preserve pool minimum-five/seven and wallet strict-seven rules. Announced work, full nonce and template bind audited Q classes and real GMP64 V8/V9 extensions. GPU has no Q0..Q4 audit source; individual-member PRP tests cannot fill those classes.

## Installation evidence

Debian12 is the supplied binary baseline. Dynamic dependencies must be checked for these exact binaries; an older release's successful Debian13 fixture run does not qualify this corrected payload. WSL/chroot GPU validation uses a Windows host driver and is not a native Debian kernel/driver test. A QA chroot must expose the full WSL driver closure, including /usr/lib/wsl/drivers as well as /usr/lib/wsl/lib; a native Debian installation uses its native driver instead.

The public package contains deterministic generators and manifests, not development caches or personal accounts. Recipient installation, hardware and long-run yield remain separate from offline fixtures and build success.
