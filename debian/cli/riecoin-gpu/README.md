# Horizon Riecoin RC9 — GPU (Debian)

Run commands from this directory. This standalone miner contains its own
console, configuration and wallet adapter; it does not require the CPU miner
or the graphical interface. Windows and Ubuntu use Horizon's graphical
interface. A supported NVIDIA GPU and its working driver are required to mine.

## Configuration

Edit the single provided `config.json`. Its `pool` and `solo` sections keep
each mode's endpoint, account credentials and payout address together in that
same file. `--mode pool` (the default) selects only `pool`; `--mode solo`
selects only `solo`. No configuration file needs to be created, and no separate
credential file is supported. The template deliberately contains no personal
credentials or payout address; both modes start disabled.

Each line has a short English `//` comment; edit the visible values before
the comment. The CLI ignores `//` only outside quoted JSON strings, preserving
URLs and passwords containing `//`. This is JSON with line comments only,
not JSON5: trailing commas, block comments, duplicate keys and non-finite
numbers remain invalid. Full explanations and examples stay below in this
README. No extra file is required.

In `pool`, set `host`, `port`, `username`, `password`, `payout_address`
and `network_mining_enabled`. The backend requires a nonempty Riecoin
`payout_address` as well as the login. Enter your pool account,
then set that section's enable flag to `true`. The provided public Stelo
endpoint is `Stelo.xyz:2005`.
`minimum_prime_count` is supplied as `5`; the pool accepts settings from `5`
to `7`. This controls which proofs are submitted, not the number of shares
guaranteed. Solo always requires `7` and cannot be weakened by this pool field.
`network` is `mainnet` only. Leave `schema` unchanged. The internal backend
gate is supplied by the CLI, not a configurable user setting. Ports are
integers 1..65535; enable flags are JSON booleans. Pool `username` is your
Riecoin address and optional worker suffix as required by the pool; configure
the actual `payout_address` too, rather than substituting it for the login.

In `solo`, set `rpc_host`, `rpc_port`, `rpc_username`, `rpc_password`,
`payout_address` and `network_mining_enabled`; `rpc_scheme` and `rpc_path`
default to `http` and `/`. Use a synchronized Riecoin Core node with
`getblocktemplate`/`submitblock` RPC enabled. Enter its credentials and your
mining address, then enable the profile. Keep RPC on loopback or a trusted
private HTTPS connection; remote plain HTTP is refused. Never publish its
credentials. Enabling one section does not enable the other. GPU selection is
configured in the same file; CPU settings do not belong in this GPU
configuration. Existing private flat profiles remain readable when passed
explicitly with `--config`; they must contain their credentials inline.

The supplied `gpu` section contains every supported resource field:

```json
"gpu": {"count": "auto", "devices": [{"id": "all"}]}
```

`count: "auto"` uses all selected devices. `devices: [{"id": "all"}]`
selects the complete detected inventory; with an integer `count`, it selects
the first N devices. For example, use `{"count": 2, "devices": [{"id": "all"}]}`
to select the first two GPUs. To choose particular GPUs, use
`{"count": 2, "devices": [{"id": 1}, {"id": 3}]}` or set `count` to `"auto"`
with the same explicit list. An explicit integer count must equal the explicit
list length; conflicting settings are refused, never silently truncated.
To select only GPU 2, use `{"count":1,"devices":[{"id":2}]}`. There is no
GPU thread-count setting: GPU resources are devices, not CPU worker budgets.

Public IDs are **1-based**, ordered by the complete driver inventory shown by
`--list-devices` and the console. They are not CUDA's zero-based indices. A full
`GPU-...` UUID from that inventory can replace a numeric ID when stable device
identity is required. Do not mix `"all"` with explicit IDs or select a device
twice. Unknown resource fields, ID 0, missing devices and impossible counts are
rejected. All detected GPUs remain visible, including unused or unsupported
ones. Selected GPUs require NVIDIA compute capability 8.6 or later. Choose
devices in the existing configuration, not with a command-line device selector.
Changing the startup selection requires a safe stop and restart; the console
always shows all selected GPU totals, without focus or pagination. A legacy flat profile without `gpu` defaults
to the same auto/all selection; an old inline UUID/PCI hint must match the
single selected device or the conflict is rejected.

GPU solo accepts only complete seven-member proofs for wallet submission;
ordinary five/six-member pool shares are not submitted as blocks. The bundled
GPU-owned adapter constructs the wallet job and block; it is not a dependency
on another miner.

## Commands

```sh
# Display this complete help, packaged versions and detected devices.
./riecoin-gpu --help
./riecoin-gpu --version
./riecoin-gpu --list-devices

# Protocol/proof tests: no pool connection or GPU mining.
./riecoin-gpu --self-test

# Check package/configuration before mining.
./riecoin-gpu --check --mode pool --config config.json

# Pool mining, interactive console; resources come from config.json.
./riecoin-gpu --mine --mode pool --config config.json --console table

# A finite pool run requests drain after ten minutes, including startup.
./riecoin-gpu --mine --duration 600

# Append-only or machine-readable output.
./riecoin-gpu --mine --config config.json --console lines --no-color
./riecoin-gpu --mine --json

# Wallet solo selects the solo section of the same config.json.
./riecoin-gpu --check --mode solo --config config.json
./riecoin-gpu --mine --mode solo --console table

# Inspect or stop only the instance owning this private state directory.
./riecoin-gpu --status --state-dir "$HOME/.horizon-riecoin/gpu"
./riecoin-gpu --stop --state-dir "$HOME/.horizon-riecoin/gpu"

# Optional explicit deterministic-table preparation, without GPU or pool.
./riecoin-gpu --prepare-data ./prepared
```

Default deterministic tables are generated and hash-verified automatically
when needed; no manual file construction is required. First preparation can
take time and disk space. On a terminal it uses one updating progress line;
the normal dashboard opens only after all size/SHA checks pass. Ctrl+C cancels
preparation without deleting completed or preexisting files. Lines/nonterminal
output reports only file/phase changes; JSON mode sends progress to stderr,
not raw generator JSON to stdout. Custom `--data-dir`/`--basis` inputs must already
match the admitted table contract. Configure selected IDs or UUIDs before
launch. Do not launch two miners on the same GPU for a
performance comparison.

`--data-dir DIRECTORY` defaults to `prepared/data/riecoin` beside the CLI.
It must contain the admitted deterministic `base/` and `wide/` tables, not
arbitrary tuning data. `--basis FILE` defaults to the bundled prime/inverse
basis under `prepared/backend/riecoin-prime-inverse-cache-v1/`:
`154529a28f6b8356b2c6a20635a29d1f878b836bf63388a74f615c5d36e42ca7.rcpi`.
Use the defaults normally; `--prepare-data DIRECTORY` is the explicit local
generation command. `--duration SECONDS` is a nonnegative foreground run
limit including startup (default `0`, continuous). `--session-seconds SECONDS`
is a per-GPU work maximum of at least 30 seconds (default `3600`), not the
whole instance's lifetime. A new job can end that work earlier.

`Q` or `Ctrl+C` requests a safe drain in the interactive console. A stage
duration is a maximum: new network work can end it earlier. One foreground
instance owns one backend per selected GPU, each with its own CUDA UUID,
control token, configuration snapshot, state and logs. `--stop` authenticates
the recorded process birth and executable identity before writing each drain
request; it never means stop every miner. An owned child failure drains the
remaining owned group. In solo, each GPU has its own wallet adapter and strict
seven-member verifier; share ACKs are not wallet block confirmations.

## Console values

- Speed, average, PRP/s, r1–r7, r* and outcome rows cover all selected GPUs;
  unused GPUs remain in the inventory but do not contribute invented work.
  Isolated session snapshots add
  differences exactly once, retaining totals across reconnects.
- With several GPUs, a common observation cut is complete only after each
  selected GPU delivers a new current-work source snapshot. Speed is the
  difference between summed delivered candidate counts at consecutive cuts,
  divided by their common controller wall interval, without smoothing. This
  is observed-source delivery throughput, not instantaneous physical GPU speed:
  source batching, polling and arrival delays are visible costs. A missing,
  stopped or more-than-ten-seconds-old selected source makes rates unknown;
  recovery starts a new observation baseline, not a guessed catch-up rate.
  Overlapping completed-stage summaries are not counted again.
- The separate average uses the completed-cohort delivery step function over
  up to 60 seconds, without interpolating unobserved physical work. Its partial
  observation description disappears only after 60 common observed seconds.
  These intervals are not microsecond monitoring. With one GPU, the existing
  source-counter timing remains unchanged.
- Multi-GPU PRP/s uses the same common cuts and physical Q0 plus six-member
  test counts, only when explicitly complete and physically scoped. Classified
  composite certificates and source rate averages are never converted into
  invented PRP counts; absent counters leave this metric unknown. Single-GPU
  PRP/s remains the backend's declared physical-test rate.
- Principal r and r1–r7 use the same per-member definition as the CPU CLI:
  r1 is Q0 entered / Q0 PRP passed; subsequent ratios are that member's
  classified candidates / PRP passes, or physical tests / passes if classified
  counts are unavailable. Exact composite certificates are classified failures;
  they do not count as physical PRP tests. Missing denominators stay unknown.
  These are not ratios between adjacent V checkpoints. The
  total for each member is the sum of comparable examined counts divided by
  the sum of positive counts, never an arithmetic average of local ratios.
  If any selected source lacks that pair or has incompatible semantics, the
  aggregate pair stays unknown. The
  cumulative V0–V7 panel adds differences from unique announced work snapshots;
  repeating a progress/terminal snapshot does not count it twice. These are
  processing checkpoints, not independently verified prime classes, shares or
  blocks. Across GPUs, known compatible processing counts are summed, never
  guessed from missing data. GPU V checkpoints track viability for the selected
  minimum-five/seven contract; CPU V checkpoints track discovered PRPs, so these
  two processing vectors still have different declared semantics.
- Q0–Q7 count audited tuples with exactly that many GMP32 probable-prime
  members, not individual tests or pool ACKs. GPU admission auditing only covers
  Q5–Q7; Q0–Q4 remain a dash because this pipeline provides no complete audit
  source for those classes. Q8/Q9 and V8/V9 count canonical seven-member tuples
  whose extensions pass Horizon's GMP64 rare-tail verifier, a separate stage
  from V0–V7 viability. They are not primality certificates. A tuple is counted
  once across GPUs and live/terminal replay. Known coverage starts at zero;
  absent coverage stays a dash. Network submission rules are unchanged.
- Decimal k/M/G/T/P/E units compact large counts; raw source counts stay exact.
  A dash means unavailable, not zero. Grey numeric r values lack the sustained
  display-stability observations. White is a display heuristic, not a proof of
  stationarity or a smoothed value.
- RIC/day is an independence-model estimate, not a measured pool payout or a
  guarantee. `*` marks partially observed outcome windows, without extrapolation.
- Pool rows are actual share outcomes. A pool ACK is not a confirmed network
  block; no pool-block confirmation is inferred.
- Solo keeps the same layout, showing wallet endpoint, mining address and
  wallet block outcomes independently of internal loopback share ACKs. Accepted
  requires a correlated wallet `submitblock` success. Unknown is not acceptance;
  the adapter does not blindly retry an indeterminate submission.
  On backend exit, in-flight wallet outcomes are consumed through the existing
  RPC timeout before adapter closure. Any unresolved block ID is retained as
  unknown in private state, never fabricated as accepted or rejected.

## Complete command help

```text
usage: riecoin-gpu [-help] (--version | --check | --self-test | --mine |
                   --status | --stop | --prepare-data DIRECTORY |
                   --list-devices) [--data-dir DATA_DIR] [--basis BASIS]
                   [--mode {pool,solo}] [--config FILE]
                   [--state-dir STATE_DIR] [--duration SECONDS]
                   [--session-seconds SECONDS] [--json]
                   [--console {auto,table,lines}] [--no-color]

Horizon Riecoin RC9 GPU - standalone Debian pool or wallet-solo miner; no UI
required.

options:
  -help, --help, -h     show this help and exit
  --version             print the CLI build label and exit
  --check               verify package/config and selected NVIDIA identities;
                        no mining or pool connection
  --self-test           run backend protocol/proof tests; no pool or GPU work
  --mine                mine in foreground; Ctrl+C requests a graceful drain
  --status              show the owned GPU children status
  --stop                request graceful stop of only owned children in
                        --state-dir
  --prepare-data DIRECTORY
                        generate and SHA-256-verify deterministic tables
                        locally; no GPU or pool needed
  --list-devices        list all detected NVIDIA GPUs with 1-based IDs/UUIDs;
                        no mining
  --data-dir DATA_DIR   deterministic base/wide table directory (default:
                        prepared/data/riecoin beside CLI)
  --basis BASIS         admitted prime/inverse .rcpi table file (default:
                        bundled prepared/backend basis)
  --mode {pool,solo}    pool (default) or wallet solo via
                        getblocktemplate/submitblock
  --config FILE         one editable pool/solo configuration (default:
                        config.json beside this CLI)
  --state-dir STATE_DIR
                        private logs/control state; separate directory per
                        instance (default: ~/.horizon-riecoin/gpu)
  --duration SECONDS    nonnegative seconds before drain, including startup
                        (default: 0 = continuous)
  --session-seconds SECONDS
                        maximum GPU work duration, >=30; default 3600; new
                        network work can end it earlier
  --json                emit filtered JSON events instead of the readable
                        console (default: readable)
  --console {auto,table,lines}
                        auto: dashboard on a terminal; table: dashboard;
                        lines: append-only text (default: auto)
  --no-color            disable dashboard colors (default: colors enabled)
```
