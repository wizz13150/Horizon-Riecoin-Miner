# Horizon RC9 - Linux changes

RC9 Riecoin GPU engine for Linux (2026-12-13): the RC8 engine in cli/riecoin-gpu/bin/riecoin-r346 is replaced by the A21bk engine (same source as the Windows RC9 engine, built for Linux), the launcher sets the same 29 engine switches as the Windows RC9 launcher, and the eight certified deep bands (8-16 G) ship with the package. Measured on the RTX 3090 of WIZZ (Windows, clocks locked 1500/5001, 1176-bit pool job): RC8 37.0 -> RC9 55.6 blocks/day (x1.50).

## What changed

- `cli/riecoin-gpu/bin/riecoin-r346` is the A21bk engine (SHA-256 755fcf7652dbeb606aff75997e68219e4d019875f0332128ca9ff9a58f4e80a0). One binary for both archives: built on Debian 12 (GCC 12.2, CUDA 12.8, glibc 2.36 baseline).
- `cli/riecoin-gpu/riecoin_cli.py` adds the A13, A16, A21 and C8 switches of the Windows RC9 launcher (`ASTRA_A13_ROWS=1 ASTRA_A13_V0_PLANES=8 ASTRA_A16=1 ASTRA_A21=1 ASTRA_A21_ABBA=0 ASTRA_A21_FUSE=1 ASTRA_A21_PAIR=1 ASTRA_A21_WORKER=0 ASTRA_A21_VERIFY=0 ASTRA_A15_DEPTH_G=16 ASTRA_C8_J=1`) and points `ASTRA_A15_DIR` to `cli/riecoin-gpu/bandes-profondes`. It refuses to start if that folder is missing. `ASTRA_R345_OVERLAP` is not set (as on Windows RC9).
- `cli/riecoin-gpu/bandes-profondes/`: the eight deep prime bands, 1 380 064 668 bytes. The engine checks each band against the SHA-256 compiled into it.
- `cli/riecoin-gpu/package.json` pins the new engine hash; release RC9.
- `build-gpu.sh` builds the GPU engine from `source/riecoin-gpu-a21bk`. The RC8 engine source stays in `source/riecoin-gpu-rc8-r256`.
- `RC9-CONTENTS.json` and `RC9-INTEGRITY.json` replace the RC8 files.
- Nothing else changed: CPU engine, network backend, data generator and the interface are the RC8 files, byte for byte.

## Source changes that made the Linux build possible

- The RC8 Linux changes were carried over to the A21bk source: `linux-compat/windows.h`, `M129Prefix28Resource.cuh`, `M129DetachedPipeline.cuh`, `HostContinuityProbe.hpp`, and the settable primesieve paths in `CMakeLists.txt`.
- `r346-source/A16Depth.cuh`: POSIX read of the deep bands and OpenSSL SHA-256 of the band catalogue (the Windows branch is unchanged).
- `linux-compat/claude-posix.h`: POSIX and OpenSSL headers included on Linux only.

## Measured

Offline replay on the RTX 3090 of WIZZ (clocks locked 1500/5001), real 1132-bit pool job, fixed range of 2^35 positions, same switches on both sides (2026-12-13):

| Engine | Replay counters (CPU share check of the candidates kept by the GPU; conditional counts, not a tuplet density) | Candidates re-verified on CPU |
|---|---|---|
| RC9 Windows (DAC11155) | 4622039,245706,13173,13173,13173,1862,181,15 | 15 of 15 |
| RC9 Linux (755fcf76, WSL2 Ubuntu) | 4622039,245706,13173,13173,13173,1862,181,15 | 15 of 15 |
| RC8 Windows (same range, earlier replay) | 4888808,252647,13173,13173,13173,1862,181,15 | 15 of 15 |

RC9 tests fewer candidates than RC8 (deeper sieve) and finds exactly the same tuplets. Linux and Windows RC9 agree counter for counter.

Pool endurance (Windows RC9 engine, Stelo, 15 min, 1162-1164 bits): 1886 shares accepted, 0 rejected, 1 stale, 0 reconnections.

## Not tested

- A live pool session with the Linux launcher (the engine was replayed offline on Linux; the pool endurance ran on Windows).
- A run on Debian 12 hardware (the binary was built in a Debian 12 root and run on Ubuntu 24.04 under WSL2).
- Sizes above 1184 bits.

## Network range (2026-12-13, afternoon)

The GPU engine now starts at every size from the consensus minimum (600 bits on mainnet) up to 1276 bits. Before this change it refused sizes below 1024 bits.

- Dense floor lowered from 1024 to 288 bits (`ASTRA_CLAUDE_DENSE_MIN_BITS=288`).
- New exact-width test kernels claude20 to claude34. Each size now uses the smallest width that fits, instead of the 36/38/40-word kernels.
- Linux engine SHA-256: `240c001e409e28e88c4c4b15dae6720486c0c23be971a4bb7f2173ee89d59f03`.

Measured on the RTX 3090 (locked 1500/5001), offline replays of 2^35 positions. Every reported share was re-verified on the CPU.

| Size | Primorial | Positions/s | Shares | Re-verified |
|---|---|---|---|---|
| 600 bits | P49 | 6.88 G | 98 | 98/98 |
| 700 bits | P62 | 7.15 G | 78 | 78/78 |
| 800 bits | P73 | 7.23 G | 54 | 54/54 |
| 900 bits | P85 | 6.07 G | 40 | 40/40 |
| 1000 bits | P96 | 5.66 G | 23 | 23/23 |
| 1100 bits | P107 | 4.46 G | 20 | 20/20 |
| 1132 bits | P110 | 4.76 G | 15 | 15/15 (counters identical to the reference) |

A longer offline run at 600 bits (2^42 positions, 454 s) found 21 complete prime septuplets, all re-verified, against 19.8 predicted.

Not yet covered:
- Sizes above 1276 bits. The 40-word number storage is fixed, and a wide-storage variant is in progress.
- Per-size tuning. Below 900 bits the sieve, not the test, is the limit.
