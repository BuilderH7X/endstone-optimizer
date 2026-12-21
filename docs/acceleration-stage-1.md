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

The pinned loader calls `LoadLibraryA` or `dlopen` and resolves `init_endstone_plugin` before the plugin manager calls `onLoad`. Endstone's server code enables post-world plugins before dispatching `ServerLoadEvent`. This explains why the project's late callback cannot measure library loading or loader initialization. A future trace can examine Windows image-load, file-I/O and CPU events, or corresponding Linux process and file activity. Individual JSON parse, dependency resolution, registries, world database time, exact generation completion, heap allocations and lock waits remain unattributed in the current profiles. [Native loader](https://github.com/EndstoneMC/endstone/blob/d90d27a2add4991c5fd24c6440bf80f3bedc92e5/src/endstone/core/plugin/cpp_plugin_loader.cpp) · [Plugin manager](https://github.com/EndstoneMC/endstone/blob/d90d27a2add4991c5fd24c6440bf80f3bedc92e5/src/endstone/core/plugin/plugin_manager.cpp) · [Server startup](https://github.com/EndstoneMC/endstone/blob/d90d27a2add4991c5fd24c6440bf80f3bedc92e5/src/endstone/core/server.cpp)

## Engine opportunities and limits

| Candidate | Evidence and contract | Classification and verification |
| --- | --- | --- |
| Diagnose the interval before the first BDS banner | Launcher time, executable discovery, BDS banner and plugin callbacks are observable. The current records have no exclusive attribution for DLL loading, registry setup or loader work. | **Verified feasible** to measure coarse launch milestones. For finer attribution, use external OS profiling or an upstream instrumented loader pinned to its matching control build. |
| Reduce repeated diagnostic actor or dimension enumeration | The public dimension API returns a vector of borrowed actors and the loaded chunk API returns wrappers. Current Optimizer code already groups a diagnostic pass. Prior scans concern Optimizer diagnostics and do not identify equivalent engine or Script API costs. | **Promising but unverified** for further reduction. Keep SDK calls on the owning thread, copy immutable IDs before worker use, and compare ordering, ownership, errors and effects against the same-build control. |
| Avoid redundant pack parsing or file reads | Mixed fixture packs exercise scripted behavior, entity definitions and resource payloads. Pack stack logging does not expose per-file JSON parsing, dependency resolution, allocations or file cache hits. | **Blocked by missing instrumentation.** First collect file and stack attribution. Preserve pack order, hashes, dependencies, overrides and player-visible content. |
| Move independent startup work to workers | OS samples can distinguish active threads. They do not identify engine queues, locks, mandatory main-thread work or exact worker roles. | **Promising but unverified** for owned inputs. Confirm ownership and lifecycle on the exact ABI and compare across independently varied OS affinity and stock `max-threads`. |
| Bypass engine validation, act on borrowed engine pointers from a worker or re-use previous private hooks | Earlier research did not establish stable engine object ownership, publication order or versioned terrain leases. | **Unsafe or rejected.** No Stage 1 replacements, hooks or memory writes. |

See the previous [native engine access assessment](research/native-engine-capabilities.md), [main-thread investigation](research/main-thread-optimization.md), [chunk publication assessment](research/chunk-publishing.md), and [entity investigation](research/entity-processing.md). Upstream 0.11.18 itself changed multi-player chunk loading, generation and autosave behavior. Any comparison across BDS versions includes those upstream changes. [Upstream changes](https://github.com/EndstoneMC/endstone/releases/tag/v0.11.18)

Two earlier loader patches stay out of the development plugin. The stack adapter saved one explicit temporary allocation in the chunk event wrapper, but load timing varied in both directions. The actor-vector reserve experiment reduced result capacity from 128 to 100 slots for 100 actors, yet one of three matched timing pairs regressed. Their scope was Endstone SDK plumbing on 0.11.16. Neither establishes an engine startup or gameplay gain on 0.11.18. [Chunk event experiment](benchmarks/phase6-results.md) · [Actor vector experiment](benchmarks/phase7-results.md)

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

## Repeated startup results

Each cell is the median across five trials, in seconds from launcher invocation to the ready message. The fresh and reopened worlds are shown in that order. The matrix completed 160 clean launches per platform on the new pairing. Equivalent stock and stable tests used the verified v1.0.0 binary and its own pinned pairing and completed 80 launches per platform. Raw CSV includes minimum, maximum, standard deviation and p95. [Stage 1 matrix](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50707595867) · [Stable comparison](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50707599111)

### Windows

| Synthetic packs | Old stock | Old Optimizer | New stock | New Optimizer off | New lightweight | New detailed |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 0 | 3.267 / 2.343 | 3.365 / 2.412 | 3.434 / 3.181 | 3.413 / 2.915 | 3.344 / 3.167 | 3.429 / 2.990 |
| 10 | 3.491 / 2.480 | 3.596 / 2.779 | 3.446 / 3.073 | 3.532 / 3.029 | 3.445 / 3.056 | 3.542 / 3.108 |
| 25 | 3.590 / 2.740 | 3.618 / 2.583 | 3.687 / 3.170 | 3.605 / 3.216 | 3.754 / 3.259 | 3.788 / 3.255 |
| 50 | 3.847 / 2.836 | 3.776 / 2.839 | 4.208 / 3.440 | 3.847 / 3.815 | 4.073 / 3.434 | 3.976 / 3.602 |

### Linux

| Synthetic packs | Old stock | Old Optimizer | New stock | New Optimizer off | New lightweight | New detailed |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 0 | 1.048 / 1.027 | 1.038 / 1.134 | 1.174 / 1.169 | 1.173 / 1.241 | 1.228 / 1.190 | 1.199 / 1.174 |
| 10 | 1.165 / 1.157 | 1.099 / 1.095 | 1.197 / 1.247 | 1.308 / 1.346 | 1.291 / 1.284 | 1.229 / 1.230 |
| 25 | 1.148 / 1.157 | 1.146 / 1.140 | 1.303 / 1.332 | 1.288 / 1.294 | 1.378 / 1.270 | 1.255 / 1.475 |
| 50 | 1.230 / 1.240 | 1.240 / 1.235 | 1.430 / 1.364 | 1.440 / 1.443 | 1.416 / 1.360 | 1.452 / 1.402 |

With no packs, Windows fresh startup took 3.413 s with tracing off, 3.344 s lightweight, and 3.429 s detailed. Linux fresh startup took 1.173, 1.228 and 1.199 s respectively. The direction varies across pack counts and across reopen trials. The five-trial ranges overlap for many conditions, so the observed differences provide no reliable fixed overhead estimate. Detailed mode dropped zero samples across both matrices. An atypical Linux stock reopen took 2.208 s. The workloads use original fixtures with distinct content and IDs. Authorized third-party add-ons and Bedrock clients were unavailable for this matrix.

The no-pack lightweight fresh fixture recorded the following median timestamps. These observations overlap engine work and do not attribute exclusive stage durations. The pack-stack-to-ready interval and the time before the BDS start banner warrant finer measurement. Optimizer's native load/enable medians were 282/310 µs on Windows and 66/227 µs on Linux. Both hosts showed the ready message before Optimizer's post-world enable callback completed.

| Observed event | Windows | Linux |
| --- | ---: | ---: |
| BDS start banner | 0.781 s | 0.274 s |
| Optimizer load entered | 0.899 s | 0.355 s |
| Network listener message | 1.784 s | 0.630 s |
| Pack stack message | 1.875 s | 0.664 s |
| Server-ready message | 3.344 s | 1.228 s |
| Optimizer enable completed | 3.745 s | 1.407 s |

The same new-runtime matrix completed 160 more launches on a local Windows 11 host with a six-core Ryzen 5 7600X and 12 logical CPUs. No-pack fresh medians were 5.995 s stock, 5.998 s with Optimizer tracing off, 5.960 s lightweight and 6.062 s detailed. The corresponding reopened medians were 2.646, 2.665, 2.610 and 2.681 s. Keep the runner and local results separate. Local JSON and CSV are under the ignored `runs/acceleration-win-valid` directory.

## Active and idle workloads

The native-runtime fixture ran 30-second mixed workloads at each installed pack count. At 10, 25 and 50 packs, the samples recorded 40, 80 and 160 fixture entities and approximately 12,100, 26,900 and 52,000 script calls respectively. Observed script failures were zero. Each host also completed five minutes of idle operation with Optimizer and no packs. Every sampled TPS reading was 20. These are single-run observations, including only calls from the original synthetic packs. [Active and idle JSON](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50708452115)

| Runner | Packs | Median MSPT, stock / Optimizer | Peak sampled RSS, stock / Optimizer |
| --- | ---: | ---: | ---: |
| Windows | 10 | 2.18 / 2.37 | 512.5 / 512.3 MiB |
| Windows | 25 | 4.57 / 4.86 | 559.4 / 560.4 MiB |
| Windows | 50 | 8.11 / 7.71 | 642.9 / 643.6 MiB |
| Linux | 10 | 2.09 / 2.20 | 687.9 / 680.9 MiB |
| Linux | 25 | 3.18 / 3.04 | 720.5 / 722.9 MiB |
| Linux | 50 | 5.42 / 4.72 | 795.0 / 792.4 MiB |

At idle, median and maximum sampled MSPT were 0.310 and 0.570 on Windows, and 0.195 and 0.490 on Linux. RSS went from 374.3 to 60.5 MiB on Windows and 548.9 to 550.0 MiB on Linux. The Windows working set contracted on that runner. This interval is too short to assess long-term leaks. The raw Windows process CPU deltas were low relative to the tick timings and require a separate calibration before drawing a CPU comparison.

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

The local Windows rerun covered all requested logical CPU counts. Each row contains three fresh and three reopened trials. The fixture checked affinity on the running BDS process. The selected IDs were the first allowed logical CPUs, with no physical-core placement guarantee. The restricted Windows cases include a short launcher step to apply the mask.

| Allowed logical CPUs | Fresh median ready | Reopened median ready | Fresh BDS CPU at ready |
| --- | ---: | ---: | ---: |
| 1 | 6.627 s | 3.505 s | 3.812 CPU-s |
| 2 | 6.262 s | 2.917 s | 4.750 CPU-s |
| 3 | 6.147 s | 2.663 s | 4.266 CPU-s |
| 4 | 5.921 s | 2.609 s | 4.344 CPU-s |
| 6 | 5.973 s | 2.690 s | 4.531 CPU-s |
| Unrestricted (12) | 5.993 s | 2.718 s | 4.531 CPU-s |

Fresh RSS medians were 376.69–378.61 MiB. Four, six and unrestricted startup times were close on this host and workload. The results describe the stock engine's use of the supplied CPUs under ordinary Optimizer monitoring. Local per-thread samples, context switches and summary files are under the ignored `runs/acceleration-win-affinity-*` directories.

In a separate Windows run, the OS allowed all 12 logical CPUs while the BDS configuration requested `max-threads=1` or `max-threads=6`. BDS confirmed the requested value at startup. From three trials per setting, fresh medians were 6.173 and 6.040 s and reopened medians were 2.782 and 2.668 s. This setting is distinct from OS process affinity. It does not establish the number of active engine workers. Raw data are in the ignored `runs/acceleration-win-workers-*` directories.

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

Use a disposable local benchmark directory and the pinned launcher wheel. Run `python tests/test_startup.py` with the benchmark dependencies installed. The same command line works with `build/linux/endstone_optimizer.so` after substituting the Linux path for the Windows DLL.

```text
python -m pip install endstone==0.11.18 psutil==7.2.2
python benchmarks/tools/startup.py --out runs/acceleration-local --plugin build/windows/endstone_optimizer.dll --packs 0 10 25 50
```

The regression suite exercises configuration schema 1 and 2 migration, native module gates and the startup fixture. The opt-in Actions jobs preserve the aggregate and per-trial data. Detailed startup captures keep per-thread CPU totals. They do not infer engine work from an operating-system thread ID or synthesize an allocation count from resident memory.

**Stage 2 decision. NO-GO for FastBoot implementation with the current evidence.** The two coarse startup intervals warrant attribution, but the runs do not isolate a removable operation or a safe engine interface. Keep the release baseline and use exact-runtime controls for the next investigation.

1. Resolve the interval before the BDS start banner with an external trace for process launch, module loading and I/O.
2. Split the pack-stack-to-ready interval using supported upstream timing points for pack parsing, registries, world opening and chunk work. Validate the timer's overhead against an uninstrumented build of that exact runtime.
3. Use a compatible authenticated client to observe when the player spawns and can interact. Verify world, pack and player-visible invariants before proposing any acceleration.
