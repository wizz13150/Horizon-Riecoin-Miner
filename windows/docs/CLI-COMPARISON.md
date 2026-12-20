# CLI comparison: official rieMiner and Horizon GPU

Reference: [RiecoinTeam/rieMiner](https://github.com/RiecoinTeam/rieMiner/tree/6f20343f7e0ed58c548af614bf1eb45f570a89ee), version 2507, commit `6f20343f7e0ed58c548af614bf1eb45f570a89ee`. rieMiner is a CPU miner, not an official GPU baseline. Its source is MIT-licensed; the license is retained alongside these reference extracts.

## Help commands

Official: `./rieMiner help` (not `/help`). Horizon: `./riecoin-gpu --help`, `-help`, `-h`, or `/help`. Full captured help is in [OFFICIAL-RIEMINER-HELP.txt](OFFICIAL-RIEMINER-HELP.txt) and [HORIZON-GPU-HELP.txt](HORIZON-GPU-HELP.txt).

## Option correspondence

| rieMiner option | Horizon RC6 GPU equivalent / limitation |
|---|---|
| `Mode` | Pool mode only; --self-test is not a mining benchmark |
| `Host` | pool JSON + account file host |
| `Port` | pool JSON + account file port |
| `Proxy` | Not exposed by the scoped pool GPU CLI; do not copy this option blindly. |
| `Username` | private account file username |
| `Password` | private account file password |
| `Cookie` | Not exposed by the scoped pool GPU CLI; do not copy this option blindly. |
| `PayoutAddress` | bound payout_address in pool/account configuration |
| `Rules` | Not exposed by the scoped pool GPU CLI; do not copy this option blindly. |
| `Difficulty` | Live pool supplies target; no synthetic live difficulty override |
| `TupleLengthMin` | Not exposed by the scoped pool GPU CLI; do not copy this option blindly. |
| `BenchmarkBlockInterval` | Not exposed by the scoped pool GPU CLI; do not copy this option blindly. |
| `BenchmarkTimeLimit` | Not exposed by the scoped pool GPU CLI; do not copy this option blindly. |
| `BenchmarkPrimeCountLimit` | Not exposed by the scoped pool GPU CLI; do not copy this option blindly. |
| `TuplesFile` | Not exposed by the scoped pool GPU CLI; do not copy this option blindly. |
| `Threads` | Not a GPU throughput control; no CPU CLI in this release |
| `PrimeTableLimit` | Qualified GPU geometry fixed in this snapshot; --prepare-data generates its tables |
| `SieveBits` | Not exposed by the scoped pool GPU CLI; do not copy this option blindly. |
| `SieveIterations` | Not exposed by the scoped pool GPU CLI; do not copy this option blindly. |
| `SieveWorkers` | Not exposed by the scoped pool GPU CLI; do not copy this option blindly. |
| `DifficultyOffset` | Fixed to 0 by this controller |
| `RestartDifficultyFactor` | Not exposed by the scoped pool GPU CLI; do not copy this option blindly. |
| `ConstellationPattern` | Bound to supported pool work; not a free search option |
| `PrimorialOffsets` | Qualified GPU geometry; not a user tuning option |
| `RefreshInterval` | Rich table refreshes every second; append-only lines every 5 seconds |
| `GeneratePrimeTableFileUpTo` | --prepare-data; format and mathematical geometry differ |
| `LogDebug` | Private structured journals retained by default |
| `RawOutput` | Auto-select Rich table or text lines; --json for structured mining events |
| `APIPort` | Not exposed by the scoped pool GPU CLI; do not copy this option blindly. |
| `KeepRunning` | Not exposed by the scoped pool GPU CLI; do not copy this option blindly. |

## Horizon-specific controls

`--init-config`, `--check`, `--list-devices`, `--gpu`, `--prepare-data`, `--data-dir`, `--basis`, `--state-dir`, `--duration`, `--session-seconds`, `--self-test`, `--mine`, `--status`, `--stop`, `--version`, `--json`, `--console auto|table|lines` and `--no-color` are described by the captured help. A separate state directory is mandatory for simultaneous independent instances. Duration includes backend startup and is followed by draining. The default maximum work duration is3600 seconds, not a guaranteed uninterrupted hour.

## Reading the console

The startup section reports the engine, device, pool and preparation mode without printing account secrets. The periodic line reports pipeline candidates/s, the measured Q0/Q1 ratio, pool-accepted/sent shares and rejected/stale/error totals. Exact Q7/r-star evidence is shown only when present and when terminal width permits. Stage-local counts do not overwrite session-level pool counters. Rates before pool acknowledgement are not credited hashrate.

The official display reference was tested on a live pool with one CPU thread specifically for interface inspection. It is not a best-tuned performance baseline and cannot establish a GPU/CPU speedup.
