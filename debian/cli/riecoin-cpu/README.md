# Horizon Riecoin RC9 — CPU (Debian)

Run commands from this directory. The native executable is included under
`../../app/native-cpu/`; `riecoin-cpu` starts that same CPU engine. There is no
second CPU miner. Windows and Ubuntu use Horizon's graphical interface.

## Configuration

Edit the single provided `config.json`. Its `pool` and `solo` sections keep
each endpoint and its credentials together. `--mode pool` (the default) or
`--mode solo` selects the section; neither mode creates another configuration
file or follows a credentials file. The template has no personal credentials
or payout address. Omit `--config` to use this file beside the CLI.

Each line has a short English `//` comment; edit the visible values before
the comment. The CLI ignores `//` only outside quoted JSON strings, preserving
URLs and passwords containing `//`. This is JSON with line comments only,
not JSON5: trailing commas, block comments, duplicate keys and non-finite
numbers remain invalid. Full explanations and examples are below in this
README. You do not need to create any file.

Fields inside `pool`: `host` (DNS name/IP), `port` (integer 1..65535),
`username`, `password` and `network_mining_enabled` (boolean). Put your Riecoin
address and optional worker suffix, as required by the pool, in `username`.
For example, the login form is `ADDRESS.worker`; use your real address,
not that literal example. Enter your pool password (an empty password is
allowed by some pools), then set the enable flag to `true`.
The default public Stelo endpoint is `Stelo.xyz:2005`. CPU pool mining is
mainnet-only; there is no separate pool payout or network selector.
Leave `schema` unchanged. Internal backend gates are not user settings.
Explicit old inline profiles remain readable, but an old pool payout address
without a login produces a clear error instead of being silently ignored.

Fields inside `solo`: `rpc_host`, `rpc_port`, `rpc_username`, `rpc_password`,
`payout_address` and `network_mining_enabled`. Use a synchronized Riecoin Core
node with `getblocktemplate`/`submitblock` RPC enabled. Enter its RPC credentials
and your Riecoin mining address, then enable the profile. Keep RPC on loopback
or a trusted private connection; never publish its credentials. The CPU wallet
transport uses HTTP at the root RPC path.
The provided `rpc_scheme` (`http`) and `rpc_path` (`/`) show those transport
settings explicitly; this CPU transport does not accept HTTPS or custom paths.
Each section's enable flag affects only that mode.

`cpu_ifma` accepts `auto` or `off`. Auto enables the IFMA path only when both
CPU and OS support it; otherwise the engine uses its compatible fallback.
`--ifma` overrides the profile. The console reports the actual admitted status.

`cpu.count` is `"auto"` (all allowed CPUs) or the number of CPUs to enable.
`cpu.devices` supplies the choices and startup threads. IDs are the same
one-based numbers shown in the console, not OS processor-group numbers.
The supplied `{"id":"all","threads":"auto"}` selects the first `count` CPUs;
`auto` threads uses half the allowed logical capacity of each selected CPU.
It rounds down, with a minimum of one worker per CPU.
Use explicit entries to choose CPUs individually. Zero threads parks an enabled
CPU; an omitted CPU is unused and cannot be enabled by the hot thread controls.
All detected CPUs remain visible. For example, edit the existing `cpu` section:

```json
"cpu": {
  "count": 2,
  "devices": [
    { "id": 1, "threads": 4 },
    { "id": 2, "threads": 8 }
  ]
}
```

For CPU 2 only, use `"count":1` and `"devices":[{"id":2,"threads":4}]`.
For all detected CPUs with four workers each, use
`{"count":"auto","devices":[{"id":"all","threads":4}]}`; for the first
two CPUs, change `count` to `2`. An integer count must equal an explicit
ID-list length. Each budget must fit the actual allowed capacity, and the
total must be at least one. Counts are CPU packages; threads are workers,
not percentages or processor-group numbers.
No new configuration keys or files are required. `--threads` is an optional
total override across the selected CPUs; config.json is the normal startup
selection. The engine checks the actual allowed topology before accepting it.

## Commands

```sh
# Display this complete help or the packaged version.
./riecoin-cpu --help
./riecoin-cpu --version

# Finite local execution check; no pool connection.
./riecoin-cpu --self-test --threads 4 --ifma auto

# Pool mining: four threads, interactive console.
./riecoin-cpu --mine --mode pool --threads 4 --console table

# Disable IFMA explicitly; useful for compatibility comparisons.
./riecoin-cpu --mine --config config.json --threads 4 --ifma off

# Append-only output, suitable for a redirected or noninteractive terminal.
./riecoin-cpu --mine --threads 4 --console lines --no-color

# Wallet solo mining: the solo section of the same config.json.
./riecoin-cpu --mine --mode solo --threads 4 --console table

# A separately configured instance needs its own private state directory.
./riecoin-cpu --mine --config /path/to/config.json --threads 2 --state-dir "$HOME/.horizon-riecoin/cpu-secondary"
```

The optional `--attachment FILE` writes observer metadata for GUI integration;
it defaults to `attachment.json` in the private state directory. The optional
`--control-token TOKEN` supplies the ownership token used to authenticate
control requests; a fresh token is generated normally. Neither is needed for
ordinary mining. Do not publish a token or reuse another running instance's
private state. `--threads COUNT` overrides only the total startup worker budget,
not which CPUs are eligible. The config-first examples above are the normal
way to choose CPUs and their separate budgets.

In the interactive console, `+` increases the requested worker count and
`-` decreases it. Keypad and equivalent main-keyboard keys are recognized;
layout-specific decoding stays inside the backend. Rapid presses accumulate
immediately; workers apply the latest target at safe task boundaries without
restarting the process or abandoning an owned task. The device panel shows
used/available threads; a pending target appears beside the shortcuts.
With multiple CPUs, press the displayed `1`, `2`, `3`, ... shortcut to select
one, then use `+` / `-` for that CPU. Main-keyboard, keypad and supported
international terminal reports are decoded internally. The temporary thread
feedback uses its own footer area and disappears after one second. Selecting
an unused CPU does not enable it: edit `cpu.devices` and restart. A single CPU
has no extra selection controls. Above nine devices, the displayed letter
shortcuts continue the selection; `Q` remains safe stop.

`Q` or `Ctrl+C` requests a safe stop. Do not close or kill the process to measure
normal drain behavior. Each instance owns its private state and child process.

Workers are pinned to individual allowed logical processors and the applied
affinity is checked before computation starts. On native Windows or Linux,
these are processors exposed by that operating system. In WSL 2, they are
Linux virtual processors: Windows/Hyper-V schedules them onto host processors.
The Windows Task Manager may therefore show activity spread across host CPUs
even with four correctly pinned Linux workers. The miner does not promise fixed
Windows host-CPU placement from inside WSL, and does not change global WSL
settings. The console's thread count is the active mining-worker count, not the
total number of process threads; additional parked workers and coordination
threads are not additional active mining workers.

## Console values

- Speed is the latest source-counter interval, without smoothing. The separate
  average covers at most 60 seconds; its partial-window description disappears
  once the window is complete. These intervals are not microsecond monitoring.
- PRP/s counts physical completed probabilistic primality tests per wall second.
- Principal `r` is Q0 entered / Q0 passed. V0–V7 are cumulative processing
  checkpoints: V0 is Q0 entered; Vk counts candidates with at least k discovered
  PRPs. Optional members and early stopping mean these are not fixed-member
  prefix counts, nor independently verified prime classes. These counts do not
  define the displayed per-member r. The lower panel uses decimal k/M/G/T/P/E units; raw counts stay
  exact. A dash means unavailable, not zero.
- Q0–Q7 count audited tuples with exactly that many GMP32 probable-prime
  members, not individual tests or accepted shares. Q8/Q9 and V8/V9 count
  canonical seven-member tuples whose extensions pass the same GMP64 rare-tail
  verifier as Horizon. They are a separate verification stage, not continuations
  of the V0–V7 processing definition or primality certificates. Each tuple is
  counted once across replayed events. Zero requires an instrumented source;
  missing coverage remains a dash. No pool or wallet submission rule changes.
- r1–r7 use the same per-member definition as the GPU: examined candidates /
  positive PRP verdicts for that member. r1 is Q0 entered / Q0 passed. Exact
  composite certificates count as examined failures when explicitly reported;
  they do not count as physical PRP tests. Optional-member populations depend
  on earlier tests, so equal definitions do not imply equal CPU/GPU numbers.
  No adjacent V ratio or min-5 viability ratio is substituted. Grey applies only to numeric values
  lacking a sustained display-stability window and sufficient observations.
  White is a display heuristic, not a proof of stationarity or a smoothed value.
- RIC/day is an independence-model estimate from rolling candidate rate,
  principal r, constellation length and block reward. It is not a measured pool
  payout or a guarantee.
- Pool rows are actual share outcomes. `*` marks a partially observed window;
  no count is extrapolated. A pool ACK is not a confirmed network block.
- Solo uses the same layout with wallet endpoint, mining address and block
  results. Accepted means a correlated wallet `submitblock` success; unknown
  means the outcome cannot be established. It never means confirmed acceptance.

## Complete command help

```text
usage: riecoin-cpu [-h] (--mine | --self-test | --version)
                   [--console {auto,table,lines}] [--no-color]
                   [--ifma {auto,off}] [--mode {pool,solo}]
                   [--config FILE] [--state-dir DIRECTORY]
                   [--attachment FILE] [--threads COUNT]
                   [--control-token TOKEN]

Horizon Riecoin RC9 CPU; standalone pool/solo miner with runtime ISA admission

options:
  -h, --help            show this help message and exit
  --mine                mine in foreground until Q/Ctrl+C requests a safe stop
  --self-test           run a local CPU check with a 3-second benchmark limit;
                        no pool or wallet connection
  --version             verify payload integrity, print its package manifest
                        and exit
  --console {auto,table,lines}
                        auto: dashboard on a terminal; table: dashboard;
                        lines: append-only text (default: auto)
  --no-color            disable dashboard colors (default: colors enabled)
  --ifma {auto,off}     override cpu_ifma: auto requires CPU/OS admission; off
                        disables IFMA (default: config, then auto)
  --mode {pool,solo}    pool: Stratum; solo: wallet
                        getblocktemplate/submitblock RPC (default: pool)
  --config FILE         single pool/solo JSON file (default: config.json
                        beside the CPU CLI)
  --state-dir DIRECTORY
                        private logs/control state; separate directory per
                        instance (default: ~/.horizon-riecoin/cpu)
  --attachment FILE     write GUI observer attachment metadata here (default:
                        attachment.json in --state-dir)
  --threads COUNT       positive total-worker override across selected CPUs
                        (default: cpu.devices startup threads in config.json)
  --control-token TOKEN
                        ownership token for authenticated control files; do
                        not share it (default: newly generated per invocation)
```
