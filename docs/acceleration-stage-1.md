# Acceleration Update Stage 1

Stage 1 profiles startup and establishes runtime baselines. The public starting point is [Optimizer v1.0.0](https://github.com/BuilderH7X/endstone-optimizer/releases/tag/v1.0.0) at `62e3e2bc31b2306793d98ee9eb5b7fc2d3eaea17`. The development branch is `codex/v1.1.0-acceleration`.

## Runtime and ABI

| Build | Endstone SDK | Exact Bedrock version | Scope |
| --- | --- | --- | --- |
| Stable | 0.11.17 at `8504e04d2660d616a33fbe0730419e357f27d840` | 1.26.70.3 | Published Windows and Linux pairing with historical runtime evidence. |
| Stage 1 | 0.11.18 at `d90d27a2add4991c5fd24c6440bf80f3bedc92e5` | 1.26.71.1 | Separate research binaries for Windows x64 and Linux x86-64. |

Both SDKs advertise API 0.11. The upstream SDK diff changes event handler headers and build configuration. The API version does not establish C++ binary interchangeability. Endstone's SDK uses the MSVC ABI on Windows and libc++ on Linux. Use separate SDK builds and an exact runtime pair. On a loader mismatch the plugin leaves scheduler sampling off, and unsupported runtime pairs remain ineligible for world preparation. The Stage 1 pair remains experimental and does not enable native engine hooks. [Upstream release](https://github.com/EndstoneMC/endstone/releases/tag/v0.11.18) · [SDK diff](https://github.com/EndstoneMC/endstone/compare/v0.11.17...v0.11.18) · [Bedrock archive metadata](https://github.com/EndstoneMC/bedrock-server-data/blob/v2/release/1.26.71/metadata.json)

`OPTIMIZER_ENDSTONE_SDK` selects the SDK in CMake. Existing presets default to 0.11.17. Use `-DOPTIMIZER_ENDSTONE_SDK=0.11.18` in a separate build directory for Stage 1. The plugin and CLI remain native C++20. Python is confined to the existing isolated test and benchmark tooling.

## Startup measurement

- The harness starts its monotonic clock immediately before launching Endstone. It records when the launcher and reader are available, timestamps selected console messages as received, and verifies a console reply after readiness. A genuine player readiness value requires a compatible authenticated client joining and spawning in the world.
- The native plugin writes its two lifecycle markers and two durations only when the process has `EO_STARTUP_TRACE=1`. It uses a monotonic clock and adds no tick callback, log sink, startup hook or synchronous report write. Native Optimizer load and enable timings cover its own callbacks. Dynamic library loading and code before the first plugin callback remain outside their scope.
- Detailed mode samples the identified BDS process every 50 ms outside the game process. It records CPU time, OS thread CPU counters, available context switches, resident memory and process I/O. Windows supplies a peak working set. Linux read bytes and Windows transfer counters have different semantics. These are process counters, with no attribution by individual engine stage.
- On first observation the recorder keeps a bounded entry for each milestone. Detailed samples have a 4,096-entry bound with reported drops. JSON contains raw measurements. CSV summaries group fresh and reopened worlds and include median, minimum, maximum, sample standard deviation and nearest-rank p95. Logs and worlds stay outside published artifacts.

The matched startup runs compare stock Endstone, Optimizer with startup tracing off, lightweight markers, and detailed markers with external sampling. Each world starts from the same seed and is reopened after a clean stop. Fresh worlds share the prevailing OS file cache, so this is a world-state comparison. The measured fixture excludes the initial download, package extraction and trial directory creation. If Endstone reports an installation during a timed launch, the harness discards the trial. The separate stable control uses the public v1.0.0 package with its matching loader and runs both stock and Optimizer on that pair.

## Engine opportunities and limits

| Candidate | Evidence and contract | Classification and verification |
| --- | --- | --- |
| Diagnose the interval before the first BDS banner | Launcher time, executable discovery, BDS banner and plugin callbacks are observable. The current records have no exclusive attribution for DLL loading, registry setup or loader work. | **Verified feasible** to measure coarse launch milestones. For finer attribution, use external OS profiling or an upstream instrumented loader pinned to its matching control build. |
| Reduce repeated diagnostic actor or dimension enumeration | The public dimension API returns a vector of borrowed actors and the loaded chunk API returns wrappers. Current Optimizer code already groups a diagnostic pass. Prior scans concern Optimizer diagnostics and do not identify equivalent engine or Script API costs. | **Promising but unverified** for further reduction. Keep SDK calls on the owning thread, copy immutable IDs before worker use, and compare ordering, ownership, errors and effects against the same-build control. |
| Avoid redundant pack parsing or file reads | Mixed fixture packs exercise scripted behavior, entity definitions and resource payloads. Pack stack logging does not expose per-file JSON parsing, dependency resolution, allocations or file cache hits. | **Blocked by missing instrumentation.** First collect file and stack attribution. Preserve pack order, hashes, dependencies, overrides and player-visible content. |
| Move independent startup work to workers | OS samples can distinguish active threads. They do not identify engine queues, locks, mandatory main-thread work or exact worker roles. | **Promising but unverified** for owned inputs. Confirm ownership and lifecycle on the exact ABI and compare across independently varied OS affinity and stock `max-threads`. |
| Bypass engine validation, act on borrowed engine pointers from a worker or re-use previous private hooks | Earlier research did not establish stable engine object ownership, publication order or versioned terrain leases. | **Unsafe or rejected.** No Stage 1 replacements, hooks or memory writes. |

See the previous [native engine access assessment](research/native-engine-capabilities.md), [main-thread investigation](research/main-thread-optimization.md), [chunk publication assessment](research/chunk-publishing.md), and [entity investigation](research/entity-processing.md). Upstream 0.11.18 itself changed multi-player chunk loading, generation and autosave behavior. Any comparison across BDS versions includes those upstream changes. [Upstream changes](https://github.com/EndstoneMC/endstone/releases/tag/v0.11.18)

## Pregeneration and RAM retention

The 0.11.18 dimension header exposes loaded-chunk and block observations. It supplies neither a public asynchronous generation completion contract nor a non-ticking retention lease with release semantics. A ticking area tests stock loading and generation. It changes simulation behavior, so a loaded-count or RSS delta from a ticking area cannot establish the cost of a load-only cache.

A future exact-count planner can use mathematical floor division by 16 on block coordinates. A square traversal can enumerate each Chebyshev ring once, in a fixed order, and stop at the requested unique count. Circular selection should use integer squared distance and a fixed tie-break order. Check coordinate range before multiplying chunk offsets by 16. Persist the pair of world and dimension identities with coordinates and progress only after a supported completion and save contract exists. Previously loaded coordinates and pending requests require separate state. The legacy experiment uses bounded named ticking areas and checks loaded targets. A loaded target does not certify that complete terrain persisted or reached any client. [Original generation study](research/chunk-generation.md)

The new region fixture requests one to four temporary ticking areas in a fresh disposable world, probes each center, and writes a test block through ordinary console commands. It removes all fixture areas before stopping, then requests the same areas on reopen and checks the saved test blocks. Region time is the observed upper bound for a readable center. Global loaded chunk counts include unrelated chunks and engine neighbors. A repeat after removing the areas samples ordinary eviction behavior. This is an engine behavior probe for later pregeneration work, with no production pregeneration or RAM cache implementation.

## Runtime smoke measurements

Both hosted native builds passed their regression suites and four startup configurations. Each configuration started and stopped a new world, then reopened the saved database and stopped again. All cases replied to a console command. The exact Bedrock build was **54583804** on Windows and **54583820** on Linux. The Linux core suite passed with AddressSanitizer and UndefinedBehaviorSanitizer. The Ubuntu libc++ exception allocation mismatch check was disabled after an initial strict run reproduced the known runtime-library issue. [Windows and Linux smoke artifacts](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50707573237) · [LLVM issue](https://github.com/llvm/llvm-project/issues/59432)

| Startup configuration | Windows fresh / reopened | Linux fresh / reopened |
| --- | ---: | ---: |
| Stock | 4.095 s / 2.546 s | 0.963 s / 1.008 s |
| Startup profiling off | 3.323 s / 2.322 s | 1.025 s / 0.998 s |
| Lightweight | 3.220 s / 2.350 s | 0.991 s / 1.037 s |
| Detailed | 3.525 s / 2.681 s | 1.079 s / 1.059 s |

Each cell has one trial. These timings are smoke evidence, with no conclusion about profiler cost or acceleration. [Smoke JSON and CSV](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50707573237)

## Repeated Linux startup results

Each cell is the median across five trials, in seconds from launcher invocation to the ready message. The fresh and reopened worlds are shown in that order. The matrix completed 160 clean launches on the new pairing. Equivalent stock and stable tests used the verified v1.0.0 binary and its own pinned pairing. Raw CSV includes minimum, maximum, standard deviation and p95. [Stage 1 matrix](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50707595867) · [Stable comparison](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50707599111)

| Synthetic packs | Old stock | Old Optimizer | New stock | New Optimizer off | New lightweight | New detailed |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 0 | 1.048 / 1.027 | 1.038 / 1.134 | 1.174 / 1.169 | 1.173 / 1.241 | 1.228 / 1.190 | 1.199 / 1.174 |
| 10 | 1.165 / 1.157 | 1.099 / 1.095 | 1.197 / 1.247 | 1.308 / 1.346 | 1.291 / 1.284 | 1.229 / 1.230 |
| 25 | 1.148 / 1.157 | 1.146 / 1.140 | 1.303 / 1.332 | 1.288 / 1.294 | 1.378 / 1.270 | 1.255 / 1.475 |
| 50 | 1.230 / 1.240 | 1.240 / 1.235 | 1.430 / 1.364 | 1.440 / 1.443 | 1.416 / 1.360 | 1.452 / 1.402 |

On new Linux with no packs, lightweight recording moved fresh median readiness from 1.173 to 1.228 s, and detailed recording to 1.199 s. The direction varies across pack counts and across reopen trials. The five-trial ranges overlap for many conditions, so the observed differences provide no reliable fixed overhead estimate. An atypical Linux stock reopen took 2.208 s. The workloads use original fixtures with distinct content and IDs. Authorized third-party add-ons and Bedrock clients were unavailable for this matrix.

The no-pack lightweight fresh fixture recorded median timestamps of 0.274 s for the BDS start banner, 0.355 s for Optimizer's load callback entry, 0.630 s for the listener message, 0.664 s for the pack-stack message, 1.228 s for the ready message, and 1.407 s for Optimizer enable completion. These are medians of observed milestones rather than exclusive engine spans. The two widest gaps worth investigating are the time before the first BDS banner and the interval between the pack-stack and ready messages. The latter can cover several unrelated engine stages. The server-ready message preceded plugin enable completion in this sample.

## CPU affinity and stock workers

Hosted Linux completed three fresh and three reopened trials per configuration. The CPU mask was applied to the launcher before BDS started. Stock BDS worker settings were the same across this set. The runner exposed four logical CPUs, so the four-CPU mask and unrestricted case used the same number of CPUs. A single startup status reading showed 20 TPS in each trial. [Affinity raw trials](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50707602053)

| Allowed logical CPUs | Fresh median ready | Reopened median ready | Fresh BDS CPU at ready | Fresh RSS at ready |
| --- | ---: | ---: | ---: | ---: |
| 1 | 1.141 s | 1.074 s | 1.12 CPU-s | 525.91 MiB |
| 2 | 1.058 s | 1.054 s | 1.54 CPU-s | 526.70 MiB |
| 3 | 1.131 s | 1.156 s | 1.76 CPU-s | 525.18 MiB |
| 4 | 1.083 s | 1.095 s | 1.74 CPU-s | 524.32 MiB |
| Unrestricted (4) | 1.075 s | 1.064 s | 1.73 CPU-s | 525.17 MiB |

BDS used more than one CPU-second per elapsed second on the broader masks. Ready time was similar across this lightweight workload. These timings do not isolate worker queue latency, locking cost, or the cost of any individual thread.

## Chunk observations with increasing ticking areas

Three fresh and three reopened trials per platform used four separated radius-one stages. All four test blocks survived each reopen. The values below are median global loaded overworld chunks and median process RSS increase from the same trial's baseline. They combine the influence of retained chunks, ticking, terrain, neighbors and process allocation. Cleanup left a median of zero observed loaded overworld chunks two seconds after area removal on both hosts. [Region runtime artifacts](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50707701768)

| Areas | Windows fresh chunks / RSS increase | Linux fresh chunks / RSS increase | Windows reopened chunks / RSS increase | Linux reopened chunks / RSS increase |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 81 / 44.47 MiB | 81 / 44.40 MiB | 73 / 44.23 MiB | 81 / 54.29 MiB |
| 2 | 120 / 83.00 MiB | 162 / 79.75 MiB | 119 / 80.50 MiB | 162 / 86.17 MiB |
| 3 | 211 / 114.02 MiB | 211 / 110.66 MiB | 211 / 112.11 MiB | 211 / 121.63 MiB |
| 4 | 274 / 146.57 MiB | 274 / 144.11 MiB | 230 / 143.39 MiB | 274 / 151.14 MiB |

Median times to read the requested center ranged from 1.449–2.073 s for Windows fresh and 1.154–1.604 s for Linux fresh. After reopen they ranged from 1.371–1.885 s on Windows and 1.104–1.354 s on Linux. The console polling interval and ordinary tick scheduling are included. This measures an upper bound on visibility of one block per request. A generation throughput figure requires an independent count of newly generated chunks and completion timestamps.

The published v1.0.0 controller observed a single requested loaded coordinate at `(-80, 80)` in three disposable worlds per platform. Median elapsed time from its start command was 7.052 s on Windows and 6.025 s on Linux, including its control loop and headroom checks. The active marker cleared in all six cases. Each world reopened after shutdown. This validates a loaded-coordinate observation and cleanup, with no claim about the speed of terrain generation. [Legacy controller benchmark](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50708212076)

## Telemetry consumers

The Stage 1 export identifies its schema and provenance in `environment.json`. It records elapsed seconds, callback microseconds, byte counts and independently timestamped observations. Consumers should preserve unknown fields, treat missing milestones as unobserved, and use the reported runtime, build, platform and executable digest to match comparisons. Any future live consumer should distinguish an inactive module, an experimental module and unavailable data. Generation progress, cache residency and pressure events need their own versioned records once an engine contract exists.

## Evidence and next gate

Run `python tests/test_startup.py` with the benchmark dependencies installed. The opt-in GitHub Actions jobs run the startup matrix, released stable comparison, pre-launch Linux affinity tests, and disposable world region ladder. Results will distinguish profiler cost, stock worker behavior and unresolved engine attribution.

**Stage 2 entry gate** requires repeatable same-build evidence about a startup bottleneck, a supported interface and ownership contract, plus successful Windows and Linux startup, shutdown and saved-world reopen. The first recommended Stage 2 experiment is to resolve the largest coarse startup interval with a matched external or upstream-instrumented control. Any later startup change requires world, pack and authenticated-client equivalence checks.
