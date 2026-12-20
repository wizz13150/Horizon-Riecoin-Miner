# Horizon RC8 (2026-12-10)

RC8 is RC7 (with the Debian correction of 2026-10-05) plus one change: the Windows **Riecoin GPU engine**.
Nothing was removed. The Riecoin CPU engine,
the network backend, the two owner processes and every library are byte-identical to RC7.
`RC8-INTEGRITY.json` lists every file; the only files that differ from RC7 are named at the end of this note.

## What changed in the Riecoin GPU engine

Engine: `app/backend/astra-riecoin-r346-production.exe`,
SHA-256 `1DBFDE78E3D9FB55386449FD8580A8EB2F73F714E3245F7B617E70606E46AA5F`
(RC7: `2B0E48306F62DC5806FE94468887A50F5DC778822C2B4A977F192AB67F3DE5D8`).
Source: `source/riecoin-gpu-rc8-r256/` (the RC7 engine source stays in `source/riecoin-silver-r346/`).

The launcher `app/riecoin-device-control.ps1` now sets these switches (after clearing every inherited `ASTRA_*` variable, as before):

| Switch | What it does |
|---|---|
| all seven members sieved (build option), `ASTRA_R105_OWNED_BANK`, `ASTRA_R101_EAGER_Q0`, `ASTRA_R103_SEPARATE_OBSERVERS`, `ASTRA_CLAUDE_BANK_DENSE` | two frontier banks, the next frontier is built while the current one is tested |
| `ASTRA_R100_BANK_DEPENDENCIES`, `ASTRA_R60_PACKET_SLOTS=8` | finer dependencies between the banks |
| `ASTRA_CLAUDE_TAIL_THRESHOLD=4096`, `ASTRA_CLAUDE_TAIL_WAIT_MS`, `ASTRA_CLAUDE_Q1_WAIT_MS` | member tests 2 to 7 run in larger batches |
| `ASTRA_M183_FUSED_PACK_TERMINAL_COUNT=1` | the survivor count is merged into the packing pass |
| `ASTRA_CLAUDE_DEEP_OCCUPANCY`, `ASTRA_CLAUDE_MIDDLE_OCCUPANCY`, `ASTRA_CLAUDE_ROOT_PLANE_THREADS=1024` | sieve passes skip words that are already empty |
| `ASTRA_CLAUDE_DENSE_MIN_BITS=1024`, `ASTRA_CLAUDE_WIDE_LOW_PRIMORIAL=1` | the fast paths also cover the lower difficulties and primorial 109 |
| `ASTRA_CLAUDE_TEST_WORDS=auto`, `ASTRA_CLAUDE_TEST_MEMBERS=36` | the primality test uses the narrowest width that holds the number (table below) |

## Difficulty range of the fast path

RC7's fast primality test stops at 1184 bits. RC8 carries the fast path to **1276 bits**:

| Number size | Test used | Words of 32 bits |
|---|---|---|
| up to 1148 bits | `claude36` | 36 |
| 1149 to 1184 bits | RC7's test (r294), unchanged | 38 |
| 1185 to 1212 bits | `claude38` | 38 |
| 1213 to 1276 bits | `claude40` | 40 |

The `claude` kernels are generated (`tools-rc8/gen-sos.py`, `tools-rc8/faire-noyaux-claude.py`): same algorithm as r294
(Fermat base 2 with shifted windows, Montgomery SoS, Euler-Jacobi verdict), a different word count and a tighter, checked margin rule.
Their arithmetic was compared with exact integer arithmetic at every edge size (`tools-rc8/verifier-sos.py`),
then on the card: on one fixed range, at 1132, 1176, 1192 and 1240 bits, every kernel that can hold the number gives
the same eight counters as the others, including the 40-word test written for RC7's laboratory (R347).

Above 1276 bits the engine stops with an error instead of mining slowly: the candidate record is 1280 bits wide.
RC7 keeps mining there on its slow path. Widening the record is the next step.

## Measurements (RTX 3090, clocks locked 1500 / 5001 MHz)

Offline replays of one real pool job, free card. First two rows: 1132 bits, 40 s. Other rows: the same job with the
target moved to the stated size, one fixed range of 34.4 billion positions (about 12 s, speed good to 3 or 4 %).

| Engine | Size | Positions/s | Candidates/s | r | Blocks/day solo at that size |
|---|---|---|---|---|---|
| RC7 engine | 1132 bits | 1.090 G | 450,606 | 19.33 | 13.3 |
| RC8 engine (first build, same code path) | 1132 bits | 3.285 G | 467,103 | 19.32 | 40.0 |
| RC8 engine | 1176 bits | 2.848 G | 404,948 | 20.09 | 26.6 |
| RC7 engine | 1192 bits | 1.006 G at most | 416,043 | 20.32 | 8.6 |
| RC8 engine | 1192 bits | 2.832 G | 402,895 | 20.27 | 24.1 |
| RC8 engine | 1240 bits | 2.763 G | 393,052 | 21.10 | 17.8 |
| RC8 engine | 1272 bits | 2.629 G | 373,795 | 21.72 | 14.2 |

Live pool (Stelo), runs of 8 minutes:

| Engine | Difficulty | Accepted / rejected | Shares per 5 min | 5 / 6 / 7 primes |
|---|---|---|---|---|
| RC7 engine, 02:27 | 1125-1132 bits | 425 / 0 | 264 | 418 / 7 / 0 |
| RC8 switches without the 36-word test, 12:17 | 1125-1129 bits | 685 / 0 | 425 | 663 / 22 / 0 |
| first RC8 build, 13:54 | 1174-1175 bits | 604 / 1 | 375 | 589 / 16 / 0 |
| **RC8 engine as packaged**, 15:04 | 1174-1178 bits | 553 / 1 | 343 | 532 / 22 / 0 |

The pool runs used exactly the packaged binaries (engine, backend, both owners), environment and arguments.
The difficulty rose from 1125 to 1174 bits during the day, so the runs before and after cannot be compared with each other.
The 15:04 run saw six pool jobs in eight minutes (three at 13:54); each job change costs about six seconds of shares.
Engine speed inside the jobs: 3.02 to 3.07 G positions/s at 15:04, 2.88 to 3.06 at 13:54.

## In the engine but switched off

- `ASTRA_CLAUDE_DEEP_EPOCH`, `ASTRA_CLAUDE_DEEP_FAR`: a rewrite of the deep sieve pass and sieve bands beyond 8 billion.
  Exact on the card, and r goes down as computed (18.98 at 12 billion, 18.70 at 17 billion), but not faster yet. Off by default.
- `HORIZON_RIECOIN_R347_WIDTH40`: RC7's laboratory 40-word test, compiled in for comparison only. The launcher does not set it.

## Pinned engine hash

RC7 pins the engine hash in three places. All three now hold the RC8 hash:
`app/riecoin-device-control.ps1`, `source/horizon-ui/src/qt/frontier/riecoin_cuda_workspace.cpp`,
and the interface binary `app/GapMiner-Horizon.exe`, where the 64-character constant was replaced in place
(the interface was not rebuilt; it starts and answers `--help`).

## Not done, said plainly

- The RC8 engine was run on the live pool through a script that reproduces the launcher line by line, not through the ON button of the interface. A real ON/OFF from the interface on a machine with an NVIDIA card is still to do.
- No live pool job above 1175 bits existed on 2026-12-10: the sizes 1185 to 1276 are proven by offline replays only.
- (Superseded the same day, see "Linux and interface, evening of 2026-12-10" below: both Linux archives are now RC8.)
- Interface rebuild from source, and the source cleanup already deferred by RC7.

## Files that differ from RC7

Changed: `app/backend/astra-riecoin-r346-production.exe`, `app/riecoin-device-control.ps1`, `app/GapMiner-Horizon.exe` (64 bytes),
`source/horizon-ui/src/qt/frontier/riecoin_cuda_workspace.cpp` (one constant), `docs/VALIDATION.md` (one line), `README.md`, `QUALIFICATION.json`.
Added: `docs/CHANGELOG-RC8.md`, `source/riecoin-gpu-rc8-r256/`, `RC8-CONTENTS.json`, `RC8-INTEGRITY.json`.
Replaced by their RC8 versions: `RC7-CONTENTS.json`, `RC7-INTEGRITY.json`.

## Linux and interface, evening of 2026-12-10

- **Linux archives are RC8.** `Horizon-Ubuntu-RC8.tar.gz` and `Horizon-Debian-RC8.tar.gz` carry the RC8 Riecoin GPU engine built for Linux from the same source (SHA-256 591a4f95f131026eb5ba56b87450ea3c825473271e3b6cf6d82cd1fe42262d8b, built on Debian 12, runs on Debian 12 and Ubuntu 24.04), with the same engine switches as this Windows launcher. Offline replay on an RTX 3090 under WSL2, same real 1132-bit job and same range as the Windows engine: identical counters 2443819,126204,6508,6508,6508,929,88,9. Details and what is not tested on Linux: `docs/CHANGELOG-RC8.md` inside each Linux archive.
- **The ON button command works on the live pool.** The unpacked RC8 package (all Windows files checked against `RC8-INTEGRITY.json`) was started on an RTX 3090 with the exact command the interface runs for ON (`riecoin-device-control.ps1 -Action start`): connected at once, engine started = this package's engine, 674 shares accepted and 6 refused or stale in 540 s (374 per 5 minutes; 654 with five primes, 22 with six), 1168-1169 bits. The OFF command (`-Action stop`) drained and stopped in 5 s with no process left. The click itself in the interface window was not exercised.
- **Source.** `source/riecoin-gpu-rc8-r256` gained the Linux build support (`linux-compat/windows.h`, a POSIX branch in `M129Prefix28Resource.cuh`, one cast in `M129DetachedPipeline.cuh`, settable primesieve paths in `CMakeLists.txt`) and the Linux build and replay tools in `tools-rc8`. The Windows engine binary is unchanged (not rebuilt): these changes do not touch what the Windows compiler sees, except two CMake variables whose defaults are the former fixed paths.

