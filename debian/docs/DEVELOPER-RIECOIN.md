# Debian Riecoin CLI developer handoff — RC8

This Debian folder contains independent CPU and NVIDIA GPU CLIs, in pool and wallet-solo modes. Qt, the Windows/Ubuntu GUI and other coins are not runtime dependencies. Read the two CLI READMEs for public configuration and exact help; read ../QUALIFICATION.json for this corrected payload's evidence. Historical patch files do not qualify current binaries.

## Ownership and sources

- cli/riecoin-cpu/riecoin-cpu invokes app/riecoin-native-control.py, not a legacy CPU parser. source/riecoin-cpu-native-ifma implements workers, Stratum and getblocktemplate/submitblock. Its native_ifma_bridge.cpp depends on the matching header in source/riecoin-bronze-r167.
- cli/riecoin-gpu/riecoin_cli.py owns selected GPU children, private state/token/identity and graceful drain. gpu_resources.py keeps per-device counters isolated and projects total metrics; wallet_adapter.py owns correlated wallet RPC outcomes.
- console.py/dashboard.py present actual events; they do not generate proofs or grant network acceptance.
- prepare_data.py streams first preparation on one terminal line, checks every size/SHA256 and preserves malformed final files. The dashboard starts after preparation, not during it.
- source/riecoin-network-backend-silver/src/network owns work, factor ranges, replay and submission accounting. riecoin_stage_bridge.cpp binds each result to announced work/template/nonce and its reserved interval.
- source/riecoin-silver-r346/r346-source/r251_miner.cu is the CUDA entry. Its inherited include chain is active; revision names are not evidence of dead code.
- source/data-tools/data_generator.cpp generates the eight manifest-defined public tables.

For target T, primorial P, offset O and owned factor f, reconstruction is
B = T + P - (T mod P) + O; N(f) = B + P*f.
The verifier checks work, geometry and range rather than accepting an unbound number.

## Configuration and resources

Each CLI ships one editable config.json with short // end-of-line comments. The shared loader strips only // outside quoted strings, then validates strict JSON; URLs and passwords containing // are preserved. No credential-file indirection is accepted. Pool/solo sections contain inline credentials and start disabled. _help is not shipped. observability_gate is an internal backend boundary value, not a public setting.

CPU cpu.count/devices select OS packages and startup logical-worker budgets. Eligibility is fixed at startup; selecting a CPU in the console targets +/- but does not enable an excluded package. Workers finish owned tasks before reducing admission. Report requested, admitted and owned work distinctly; OS processor groups are not packages.

GPU gpu.count/devices select 1-based inventory IDs (or documented UUIDs). Each selected GPU has its own owned child/state/token/environment. Excluded devices remain visible; they do not contribute invented counters. No GPU thread-budget option exists. Pool minimum_prime_count is 5..7; solo remains strict seven.

The CLI exposes supported controls, not arbitrary research geometry. The maximum primorial is not a promise that each received work item uses it. Public data are generated locally and verified, never replaced with development caches.

## Metric and scientific scopes

CPU V0..V7 count discovered-PRP processing checkpoints; GPU V0..V7 count viability checkpoints for its minimum-five/seven contract. Neither vector is a tuple class, share or block ledger.

Principal r and r1..r7 use comparable per-member examined/pass counts. Composite certificates are logical failures, not physical PRP tests. Multi-device r is sum(examined)/sum(positive), never an average of ratios. Physical PRP/s and candidate rates keep their source scopes. Multi-GPU rates use complete common observation cuts; missing/stale sources make them unknown. Source batching and delivery delays are measured costs, not hidden smoothing.

The Debian-only scientific overlay emits announced work followed by science_coverage and owned tuple proofs. Q0..Q7 are classes of fully audited GMP32 results, not all sieve entrants: CPU rare-final auditing provides classes0..7, GPU admission auditing provides5..7 only. GPU Q0..Q4 therefore remain unknown. Coverage is explicit, never inferred from absence.

V8/V9 and Q8/Q9 use the actual GMP64 rare-tail verifier after all canonical seven members are replayed. Pattern0 absolute offsets are0,2,6,8,12,18,20 then26,30; pattern1 offsets are0,2,8,12,14,18,20 then-6,-10. These extended probable-prime observations are not primality certificates or replacements for network rules. Events retain work_id/template_id/full nonce; global replay dedup counts one tuple once across live/terminal events and GPUs. A known zero needs announced compatible coverage.

Pool ACKs are share outcomes, never confirmed blocks. Solo accepted blocks require a correlated submitblock success; rejected and unknown outcomes remain separate, and internal loopback ACKs are not wallet acceptance. RIC/day is a model estimate, not measured payout.

## Build and qualification

Use BUILD.md and build-gpu.sh for the CLI-only build. HORIZON_DEBIAN_CLI_SCIENCE must remain enabled in the CPU build script and GPU backend CMake target; no Windows/Ubuntu source is modified by this Debian overlay. The matching Bronze dependency is required for rebuilding CPU.

Run the offline suite separately from any authorized hardware test. A build or protocol fixture cannot qualify mining throughput, a pool yield, native Debian drivers or another GPU. Stop requests authenticate child identity and request a drain; an old PID never grants control over a new process. A failed drain is reported rather than concealed by force-killing an unverified process.
