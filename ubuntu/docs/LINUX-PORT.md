# Linux handoff and boundaries

This document qualifies the inherited developer guide for this **Debian GPU-only CLI** package.

## Directory map

| Responsibility | Location |
|---|---|
| User options, ownership lock, graceful drain, device selection | `cli/riecoin-gpu/riecoin_cli.py` |
| Human-readable projection; no proof generation | `cli/riecoin-gpu/console.py` |
| SHA-256 table validation and local preparation | `cli/riecoin-gpu/prepare_data.py` |
| Pool protocol, network accounting and exact replay | `source/riecoin-network-backend-silver/src/network/` |
| GPU arithmetic, admission and R346 entry | `source/riecoin-silver-r346/` |
| Deterministic host data generation | `source/data-tools/data_generator.cpp` |

Use symbols and filenames rather than fragile line numbers. DEVELOPER-RIECOIN.md now documents this standalone RC6 component. Historical CUDA include names remain in the source; CMake defines the active build graph.

## Deliberate Linux differences

Windows handles, pipe authentication and BCrypt are not emulated. Linux uses native process identity, filesystem stop requests and OpenSSL/GMP where required. The Windows shared immutable GPU atlas is **not implemented as a Linux persistent owner** here: the engine uses its complete per-job preparation fallback. This preserves the proof route but can reduce throughput and increase startup cost. Windows performance must not be presented as Debian performance.

The network backend keeps the same work identity, unique factor ranges, exact reconstruction, pool acknowledgements and conservation checks. On Linux it watches the CLI parent's lifetime and requests a drain if that owner exits. Ctrl+C, terminal hangup and the explicit stop command also request draining. No arbitrary PID is force-killed by the CLI. A crash during preparation or a failed drain must be reported, not described as a normal exit.

R346 requires NVIDIA compute capability 8.6 or newer. The runtime selects the user's GPU; research geometry constants are not personal hardware IDs. The prime/inverse basis and admission bands are public deterministic data, generated and verified locally, not opaque downloaded blobs.

## Evidence and limitations

The clean Debian12 build passed493 backend fixtures and three host-side GPU-boundary tests. A fresh Debian13 userland also passed the backend fixtures and CLI tests with the Debian12 binaries. Full-sized deterministic tables were generated from scratch and matched every published hash. Live GPU and independent device tests are recorded in VALIDATION.md. WSL2/chroot validation uses a real NVIDIA GPU through the Windows driver; it is not a native Debian kernel/driver test.

CPU CLI, solo mining, arbitrary constellation search and a new Linux persistent atlas are outside this delivery. No new mathematical result or Linux/Windows speed parity is claimed.
