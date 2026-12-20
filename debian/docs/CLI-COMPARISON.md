# CLI comparison — RC8 Debian CPU and GPU

The retained official rieMiner help/license are reference material for version2507, commit6f20343f7e0ed58c548af614bf1eb45f570a89ee. They are not Horizon options or a GPU baseline.

## Current commands and configuration

Use ./cli/riecoin-cpu/riecoin-cpu --help and ./cli/riecoin-gpu/riecoin-gpu --help.
Current captures are HORIZON-CPU-HELP.txt and HORIZON-GPU-HELP.txt. Each CLI README ends with exact help and complete examples.

Each CLI ships its own single config.json. Edit the existing pool or solo section; credentials are inline in that same file. Short // comments are accepted only outside quoted JSON strings. Pool username is the Riecoin address/account and optional worker suffix required by the pool; wallet solo has its own RPC credentials and payout_address. Both modes start disabled. No manual account-file creation or setup assistant is required.

| Reference concept | Horizon RC8 equivalent |
|---|---|
| Mode | --mode pool or solo; --self-test is not a live benchmark |
| Host/Port/Username/Password | Corresponding pool fields in config.json |
| PayoutAddress | solo.payout_address; GPU pool also validates pool.payout_address |
| Threads | CPU cpu.devices startup budgets; console +/- changes the selected eligible CPU |
| Device selection | CPU cpu.count/devices or GPU gpu.count/devices in config.json, with 1-based inventory IDs |
| TupleLengthMin | GPU pool.minimum_prime_count5..7; wallet solo remains strict7 |
| Difficulty/ConstellationPattern | Received network work, not arbitrary live overrides |
| Prime table generation | GPU --prepare-data; every production size/SHA256 is checked |
| RawOutput | GPU --json emits filtered events; readable --console auto/table/lines otherwise |
| Other research/reference switches | Not accepted unless listed in actual Horizon --help/config README |

A separate --state-dir is required for independently owned instances. GPU --duration defaults to0 (continuous); --session-seconds defaults to3600 and limits a work item, not the whole run. Stop requests drain only authenticated owned children.

## Reading results

Metrics total all selected devices, not a paginated GPU focus. Multi-GPU speed/PRP observations use common complete cuts; ratios use summed comparable numerator/denominator counts. Source delivery is not physical instantaneous speed. V processing vectors retain their CPU/GPU scopes; Q classes are independently audited tuple observations. V8/V9 are GMP64 scientific rare-tail observations, not certificates.

Pool acceptance means a share ACK. Solo acceptance means correlated wallet submitblock success. Neither a local candidate nor an internal ACK is a confirmed network block. Definitions, units, unavailable-value rules and model estimates are detailed in the CLI READMEs.
