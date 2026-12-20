# Riecoin implementation and developer handoff — RC3

This document describes the supplied code, not a claim that every platform or rebuilt binary has been qualified. Read [VALIDATION.md](VALIDATION.md) for actual execution evidence and [COMPILATION-WINDOWS.md](COMPILATION-WINDOWS.md) for the tested Windows build commands. This candidate contains two independent arithmetic engines: Bronze R167 (CPU) and Silver R346 (CUDA). Neither needs the Qt UI to compile. The native network backend is a separate target. A complete, tested Linux CLI package remains a separate delivery; a stage executable alone is not a network miner.

## 1. Ownership and execution boundary

The Windows GPU path is:

`Horizon card → riecoin-device-control.ps1 → network backend → stage → independently verified result → pool submission → acknowledgement`.

The controller resolves the selected physical GPU, checks executable digests, prepares missing immutable tables and launches the backend. Private accounts, generated tables, run logs and ownership records belong to the Windows user profile, not to the public archive. Merely opening the UI or saving an account does not start mining. Start/stop controls use a per-device transition mutex. This mutex alone is not proof that different miners or different private profiles cannot compete for the same GPU; that requires the separate arbitration test in the release checklist.

`riecoin_network_backend.cpp` owns the Stratum connection, current work, generation invalidation, reservations, stage supervision and submission accounting. `riecoin_stage_bridge.cpp` binds a stage to its work/template identity, factor interval, executable and GPU identity. It consumes durable records and independently validates arithmetic results. A GPU verdict is not accepted as a pool acknowledgement. A local fixture is not eligible for live submission.

The stop request includes the exact backend identity and an unpredictable control token. It requests a drain, not a forced kill. A pending drain must remain visible; the controller reports timeout rather than killing an unverified PID. Auxiliary owners are tied to the guardian process creation time and image digest, not just its PID. Reusing a PID must not transfer authority.

## 2. Candidate relation and preserved semantics

For target `T`, primorial `P` and offset `O`, the bridge reconstructs:

`B = T + P - (T mod P) + O`, followed by `N(f) = B + P × f`.

When T is divisible by P, this formula deliberately advances to the next multiple. `factor_origin` and the reserved exclusive end bound determine which f values belong to the stage. The verifier reconstructs this relation rather than trusting a candidate number supplied without provenance. The pattern's member offsets and network target remain part of the work contract.

The current controller requests pattern 0, primorial number up to 114, offset 114023297140211, 524,288 positions per batch and a one-billion base sieve limit. These are algorithmic geometry choices, not a GPU index or a personal account. The backend may reduce the primorial to fit the target window. A source edit to these values is not automatically covered by the tests of the default geometry.

Primorial construction eliminates divisibility by its small prime factors. Additional admission bands reject provable composite members before their expensive probable-prime tests. It is not a predictor of primality and not a new theorem. A result still traverses the exact output/protocol verifier.

## 3. What R346 adds

`r346-source/r251_miner.cu` is the production entry wrapper. Its historical name is intentional: it composes inherited arithmetic and admission stages; it is not the whole implementation. The CMake target also compiles `r259_executor.cpp`, `r289-sos.cu`, `r294-sos.cu` and `r297-sos.cu`. Deleting a file because its revision number is older can remove an active dependency.

The core R346 change is lifetime and reuse of a shared immutable CUDA atlas. The owner builds and certifies seven prime bands, containing 316,936,120 entries in total, spanning the additional range from one to eight billion. It retains encoded primes and inverses for an anchor primorial. Bands above four billion use a delta encoding; the high inverse bit has a separate bit-plane. The layout uses 256-byte alignment and an explicit geometry identifier. The allocation is approximately 2.6 GB of GPU memory, separate from the much smaller public archive and from per-job mutable buffers.

`r346_atlas_builder.cuh` builds each inverse and independently certifies its modular relation, range and monotonic prime ordering. Only after all bands are certified does it change access to read-only and export the allocation. `r346_atlas_protocol.hpp` authenticates the pipe server, process birth, image hash, physical GPU, nonce, geometry, allocation size and reply recipient. The imported allocation is mapped read-only by `r346_shared_atlas.cuh`.

For the supported primorial family P109…P114, the current primorial divides the P114 anchor. The exact quotient permits deriving the requested inverse from the anchor inverse. The per-job root/inverse certification in R212/R217 remains active: shared ownership does not waive arithmetic checking. A missing or invalid lease returns to independent preparation; it must not manufacture an admission certificate. An unsupported arithmetic shape retains the inherited complete route or reports an error at a guarded boundary.

`ASTRA_R345_OVERLAP=0` in the packaged controller is deliberate. The separately guarded R345 preparation-overlap experiment is not silently enabled by shipping R346. Its asynchronous preparation must join before dependent work, including exception unwinding.

## 4. Memory, queues and cancellation

The network backend and stage have distinct lifetimes. Verified basis and atlas owners amortize immutable data over successive stages; mutable roots, factor reservations and result ownership remain job-specific. An atlas holder exiting or losing its authenticated guardian must not become an unowned background GPU task.

The stage uses bounded dense worklists. Its cleanup reads the device error flag and rejects overflow. Queue exhaustion is not permission to drop results. R259 owns bounded producer/executor coordination; generation identifiers and cancellation distinguish work that is obsolete from work ready to submit. The network backend separately accounts for verified-but-invalidated results, queued submissions and replies.

For a closed run, retain generated/admitted/tested/verified/submitted/accepted/rejected/stale/pending/error counters together with work identity. Different counters need not equal each other because filtering and invalidation are real transitions. Any conservation equation must account for those transitions, not suppress them. The backend's drain accounting distinguishes local stale results, which were never sent, from stale replies to submitted IDs.

## 5. Portability repairs in this candidate

The historical R346 binary contained forced paths under a development machine's `C:\Gapcoin\stage` directories. RC3 replaces those overrides with `HORIZON_RIECOIN_DATA/base` and `/wide`. The controller supplies that root after local generation and digest checks. Missing required data-root configuration now fails explicitly. The current stage digest is recorded in the public integrity manifest and checked by the controller; it differs from the historical productive binary. Its configuration tests do not yet constitute a live mining qualification.

The controller's basis and atlas pipe names must start with `\\.\pipe\R184-` and `\\.\pipe\R346-`, respectively. These prefixes are enforced by the consumers and owners. The initial RC3 launcher used different prefixes and therefore could not acquire those leases. The corrected controller retains the authentication checks; it does not bypass them to obtain a cache hit.

`r312-extra/riecoin_prime_root_cache.hpp` contains the inherited portable basis selection and general-primorial fallback. The fallback validates the requested prime prefix and reconstructs exact inverses when the canonical geometry is unsuitable. It can have a meaningful startup cost. It must be measured, not renamed steady-state throughput.

The Bronze build also required two RIP-relative constant references in the inherited AVX2 assembly. This changes address relocation, not the constant or arithmetic instruction. A targeted test compares 160 AVX2/GMP verdicts across 192…1120 bits. All lanes in a SIMD batch must satisfy the shared normalization-width precondition. This test does not qualify every CPU instruction path or replace a live CPU mining run.

## 6. Comparison with the CPU reference

The comparison reference is [rieMiner 6f20343f7e0ed58c548af614bf1eb45f570a89ee, Stella.cpp](https://github.com/RiecoinTeam/rieMiner/blob/6f20343f7e0ed58c548af614bf1eb45f570a89ee/Stella.cpp), not an unspecified current version. It uses CPU workers, primorial offsets, sieving and probable-prime checking. The reference already contains optimized work management and SIMD arithmetic; CUDA is not compared against a deliberately naive CPU loop.

| Boundary | Supplied Silver R346 | Reason and cost to verify |
|---|---|---|
| Physical execution | CUDA batches, specialized multiword kernels; host verification | Changes parallel arithmetic mapping; introduces launch, transfer, occupancy and host-verification costs |
| Early exclusions | Dense candidate lists and extra mandatory-member admission bands | Avoids some PRPs; consumes table memory and preparation time |
| Reuse between jobs | Authenticated read-only GPU atlas and verified basis owner | Avoids repeated immutable preparation; requires correct lifetime, geometry and import contracts |
| Network ownership | Separate native backend and bound stage journals | Separates network authority from arithmetic; adds supervision and IPC costs |
| Shape handling | Guarded accelerated families plus inherited exact paths | Preserves coverage outside specialized cases; fallback speed may differ materially |

These are implementation differences, not a claim of a measured gain from this release. The candidate relation and output verification remain the comparison invariants. Bronze R167 is a different CPU implementation in this package; it is not simply the official executable renamed.

## 7. Metrics and their boundaries

- **c/s**: candidates entering the indicated stage/bridge boundary per second. Read `measurement_layer` and `rate_scope`; an entry rate before submission is not an accepted-share rate.
- **PRP/s**: physically executed probable-prime tests. More PRPs may mean more useful work or worse selectivity.
- **r0, r1…r6**: test-input/success ratios at the respective conditional stages. Compare only equal candidate populations and counting conventions.
- **Q5…Q9**: counts/rates of the explicitly verified motifs. Strict prefixes, motifs containing holes and extended science observations are distinct. A missing observation is unavailable, not inferred zero.
- **A/R/S/E**: pool/protocol accepted, rejected, stale and errors as defined by the telemetry producer. Locally verified work is not necessarily submitted or accepted.

An end-to-end comparison needs the GPU/CPU, hashes, target difficulty and bit width, selected geometry, startup time, total wall time, steady-state interval, counts and distributions, invalidation/reconnect behavior and final acknowledgement drain. A rare Q7 or a short run cannot establish a reliable yield ratio. No old WIZZ metric is presented as a measurement of the newly rebuilt RC3 stage.

## 8. Source navigation and regression loop

[RIECOIN-CODE-MAP.md](RIECOIN-CODE-MAP.md) is generated from current files and names the source symbol/anchor, current line and SHA-256. Symbols and `RC3:` anchors are stable navigation keys; line numbers are a generated convenience. Regenerate the map after edits instead of maintaining mutually stale comments and numbers.

Recommended validation order:

1. Build the native stage, owners and network backend from the supplied source, with the documented toolchain. Keep rebuilt outputs separate from the packaged runtime.
2. Run CPU arithmetic fixtures, GPU geometry/basis fixtures, backend protocol fixtures and UI component tests at their respective boundaries.
3. Verify controller/source pipe contracts, executable hashes, fresh data generation, missing/corrupt data failures and private-profile behavior.
4. Run bounded actual mining on the selected device with visible telemetry. Check current-job binding, verified results, acknowledgements, explicit stop and restart. Do not run two miners on the same GPU to compare them.
5. Test reconnect, new work, cancellation, owner disappearance, unsupported shapes and fallback. Only then compare startup-inclusive and steady-state performance.

Known delivery limits remain explicit in VALIDATION.md: no full fresh-Windows installation test yet, incomplete same-package WIZZ mining qualification, Linux integration pending, and no automatic guarantee for an untested GPU/driver combination. Source compilation needs development tools; using the portable Windows UI does not. Credentials and wallet data must never enter the public package.
