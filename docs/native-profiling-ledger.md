# Native acceleration profiling ledger

This pass starts from Optimizer `f28a82c`, Endstone 0.11.18 source `d90d27a2add4991c5fd24c6440bf80f3bedc92e5` and BDS 1.26.71.1. Monitoring, compatibility and release gates remain unchanged. The previous [chunk persistence report](chunk-persistence.md) records both rejected queue changes and the unavailable reopening-origin witness.

## Comparable projects

LeviOptimize v0.18.0 targets LeviLamina 26.60 and publishes Windows x64 packages. It is GPL-3.0-or-later. LeviLamina v26.60.14 publishes Windows x64 packages and identifies the open parts as LGPL-3.0. The releases are useful references for mechanisms, with neither a matching 26.71.1 ABI nor source that can be copied wholesale into the Apache-2.0 plugin. The preview will use original implementations only where measurements and supported interfaces justify them. [LeviOptimize release](https://github.com/LiteLDev/LeviOptimize/releases/tag/v0.18.0) · [LeviLamina release](https://github.com/LiteLDev/LeviLamina/releases/tag/v26.60.14) · [LeviLamina licensing](https://github.com/LiteLDev/LeviLamina#license)

| Operation to measure | Source mechanism | Independence and ownership requirements |
| --- | --- | --- |
| Player chunk publishing and prioritization | Park unsendable publisher entries and rebuild generation hints after a networking pass. | The published LeviOptimize files credit Endstone. The matching upstream mechanisms cannot qualify as Optimizer acceleration. Candidate changes must preserve player and dimension lifetimes and wakeups. [Parked chunks](https://github.com/LiteLDev/LeviOptimize/blob/v0.18.0/src/lo/features/ParkedChunksOpt.cpp) · [Networking](https://github.com/LiteLDev/LeviOptimize/blob/v0.18.0/src/lo/features/PlayerNetworkingOpt.cpp) |
| Entity recipient and proximity work | LeviOptimize replaces engine recipient-side work and reuses a validated active-player snapshot. | The snapshot optimization credits Endstone. Recipient-side changes require a matching hook, equivalent recipient selection, and correct entity lifetime and send-thread ownership. [Recipients](https://github.com/LiteLDev/LeviOptimize/blob/v0.18.0/src/lo/features/EntityPacketRecipientsOpt.cpp) · [Snapshot](https://github.com/LiteLDev/LeviOptimize/blob/v0.18.0/src/lo/features/PlayerSnapshotOpt.cpp) |
| Random ticks and autosave locality | Prefetch predicted terrain reads without changing random-tick results. Cut autosave's repeated scan of loaded chunks. | The pinned Endstone runtime already implements random-tick prefetch and an autosave cursor. Profile them as stock. Preserve engine tick ordering and the random sequence for any future change. [Random tick source](https://github.com/EndstoneMC/endstone/blob/d90d27a2add4991c5fd24c6440bf80f3bedc92e5/src/endstone/runtime/bedrock_hooks/level_chunk.cpp) · [Autosave source](https://github.com/EndstoneMC/endstone/blob/d90d27a2add4991c5fd24c6440bf80f3bedc92e5/src/endstone/runtime/bedrock_hooks/main_chunk_source.cpp) |
| Exposure and circuit recomputation | LeviOptimize caches repeated exposure queries by geometry and clears the cache on tick. It also hooks the circuit scene graph. | Opportunity only if call frequency and CPU attribution justify it. A tick boundary alone cannot establish validity after same-tick block changes or for off-thread queries. An independent implementation needs verified invalidation, dimension scoping and ABI. [Exposure cache](https://github.com/LiteLDev/LeviOptimize/blob/v0.18.0/src/lo/features/SeenPercentOpt.cpp) · [Circuit scene graph](https://github.com/LiteLDev/LeviOptimize/blob/v0.18.0/src/lo/features/CircuitSceneGraphOpt.cpp) |
| Pack and script startup | Existing markers put substantial time between the pack-stack log and readiness. | Resolve initialization subspans before picking an optimization. Preserve pack dependency ordering, registry changes, relevant configuration and authenticated readiness. [Startup markers](research/evidence/chunk-persistence-startup-markers.json) |

These are profiling targets. The reviewed release sources do not establish gains under matched trials on Endstone 0.11.18 and BDS 1.26.71.1. Endstone Spark 0.6.3 is a separate GPL profiler, used as an intact external test binary. The pinned download hash is checked and capture is local only. Published artifacts contain aggregate module weights and timing samples without raw stacks, paths or addresses. [Spark documentation](https://github.com/EndstoneMC/spark/blob/v0.6.3/docs/using-spark.md)

## Baselines and next decisions

The hosted matrix collects idle server-thread stacks, all-thread chunk and 10/25/50-pack mixed workloads, and a separate 25-pack allocation sample. The workloads use a disposable BDS server, two configured BDS threads and disabled Optimizer monitoring. Module weights include waiting and sampling overhead and cannot alone identify an engine hotspot. Thread ID CPU deltas are retained in benchmark results without claiming names for unknown worker threads. Lock wait time, memory bandwidth, scheduling latency and authenticated readiness require additional instrumentation.

The local Windows pilot completed one 24-second sample per workload. Idle measured **0.497 ms** sampled mean MSPT and **1.17%** of one CPU core. Chunk cycling measured **0.957 ms** and **69.79%**. The 10-pack mixed workload measured **3.930 ms** and **31.64%**. These are distinct workloads under Spark, without paired unprofiled controls. Windows all-thread captures call the server thread `MC_SERVER`; their waiting frames dominate aggregate wall-sample weights. Export-only or unresolved names cannot support five verified engine hotspots. No native candidate was selected.

The [hosted profiling pass](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50916519303) runs at historical experiment commit `20c8cc5d76b6769e75fd55af992642ee04577bcf`. Its exporter groups all-thread Windows `MC_SERVER` frames with the other threads. Interpret that artifact as process-wide module evidence. The local exporter now recognizes both tested server-thread names.

## Recovered hosted results

Both jobs finished at historical commit `20c8cc5d76b6769e75fd1b908fec5a95733f4ea08`. All six cases per platform have 26 finite status samples, the expected Windows build 54583804 or Linux build 54583820, and graceful shutdown. These are single profiled runs. There is no matched profiler-off run to quantify sampling overhead. Hosted artifacts omit the raw stacks and drop counters. Reprocessing them cannot recover lost thread attribution, symbol completeness, or dropped-sample rates. [Windows data](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50916519303/artifacts/17487253864) · [Linux data](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50916519303/artifacts/17488765484)

| Workload | Windows median sampled MSPT | Linux median sampled MSPT | Windows / Linux CPU, % of one core |
| --- | ---: | ---: | ---: |
| Idle | 0.540 | 0.390 | 0.0 / 2.81 |
| Chunk cycling | 0.660 | 0.665 | 88.70 / 68.12 |
| Mixed, 10 packs | 4.770 | 3.800 | 26.26 / 29.08 |
| Mixed, 25 packs | 9.655 | 7.055 | 27.58 / 35.88 |
| Mixed, 50 packs | 18.615 | 12.270 | 57.27 / 47.04 |
| Allocation capture, 25 packs | 10.735 | 8.025 | 27.28 / 40.00 |

The different allocation capture mode yielded 1.115 billion weighted sampled bytes on Windows and 0.857 billion on Linux. Those values are neither counts of allocations nor a performance delta. All-thread wall-time stacks include parked workers. The zero Windows idle CPU delta is a reported measurement and does not establish zero server work.

The raw local Windows captures were reprocessed without rerunning the matrix. In the correctly identified server thread, known wait leaves accounted for 13,012 of 23,868 weighted ms at idle, 9,223 of 23,447 during chunk cycling, and 10,319 of 24,982 with ten packs. Unresolved leaf weights were 4,012, 6,384 and 5,669 ms respectively. The rest includes OS, profiler, nearest-export and engine frames. This is a lower bound on identifiable waits, and the remaining weight cannot be treated as on-CPU time. No individual engine hotspot passed attribution. The 25/50-pack script-heavy cases have greater measured tick cost and are the next targets for a true on-CPU capture with paired unprofiled controls. Measure exclusive CPU and calls per tick before selecting a native implementation.

The existing startup pilot placed the script module entry shortly after the pack-stack log, with the world-load callback after server readiness. The remaining pre-readiness interval still combines world, registry and chunk work. Separate those spans before proposing a startup optimization. [Timed startup evidence](chunk-persistence.md#fastboot-boundary-check)

The production patch gate is an attributed engine cost and a sound ownership and invalidation contract. The chunk origin and durable-save gates still need supported generation and storage completion events. Upstream PR 527 supplies loading and area ownership concepts, with no demonstrated origin or durable-save fence on the pinned runtime. RAM retention remains gated on a bounded non-ticking lease. [Upstream proposal](https://github.com/EndstoneMC/endstone/pull/527) · [Required API contract](chunk-api-proposal.md)

## True on-CPU Windows profiling (2026-12-22, matched controls)

To separate active CPU computation from parked threads and `GetThreadTimes` 15.625 ms quantum artifacts, we added a native C++20 Win32 external sampler ([`benchmarks/tools/oncpu_sampler.cpp`](../benchmarks/tools/oncpu_sampler.cpp)) gated by hardware TSC `QueryThreadCycleTime` (minimum delta 250,000 cycles), cached thread handles, brief thread suspension strictly for active threads, and post-resume `DbgHelp` symbolization emitting exact `module+0xRVA` when proprietary BDS symbols are absent. We paired it with [`benchmarks/tools/parse_cpuprofile.py`](../benchmarks/tools/parse_cpuprofile.py) to parse official BDS `.cpuprofile` exports exceeding 500,000 samples. All runs used stock Endstone `0.11.18`, BDS `1.26.71.1` build `54583804`, `--bds-max-threads 2`, loopback networking, 6 s warmup, and 30 1-second status samples (`n=30`).

### Matched control vs. profiler overhead (`n=30` samples per trial)

| Workload | Variant | Median MSPT | Mean MSPT | P95 / P99 MSPT | CPU (% of 1 core) | Peak RSS (MiB) | Overhead vs. Control |
| --- | --- | ---: | ---: | ---: | ---: | ---: | --- |
| Mixed, 25 packs | Control (OFF) | `8.050` | `8.152` | `10.020 / 11.930` | `17.29%` | `737.8` | baseline |
| Mixed, 25 packs | On-CPU sampler | `9.920` | `9.385` | `11.560 / 11.850` | `11.09%` | `740.0` | `+1.870 ms` median (`+23.2%`), self CPU `3,000 ms` |
| Mixed, 25 packs | BDS Script profiler | `9.310` | `9.520` | `12.570 / 14.500` | `19.64%` | `767.1` | `+1.260 ms` median (`+15.7%`) |
| Mixed, 50 packs | Control (OFF) | `14.645` | `15.358` | `19.340 / 23.080` | `32.29%` | `1011.6` | baseline |
| Mixed, 50 packs | On-CPU sampler | `17.575` | `17.109` | `20.950 / 22.680` | `27.29%` | `1016.0` | `+2.930 ms` median (`+20.0%`), self CPU `4,875 ms` |
| Mixed, 50 packs | BDS Script profiler | `16.470` | `17.285` | `21.950 / 28.610` | `35.78%` | `1075.6` | `+1.825 ms` median (`+12.5%`) |
| Chunk cycling (0 packs) | Control (OFF) | `0.660` | `0.773` | `1.020 / 4.030` | `17.08%` | `467.2` | baseline |
| Chunk cycling (0 packs) | On-CPU sampler | `0.560` | `0.658` | `1.620 / 1.790` | `18.49%` | `466.8` | `−0.100 ms` median, self CPU `3,547 ms` |

### Thread attribution & idle-poll filtering (`0` suspend failures, `0` zero-frame walks)

| Workload | Total polls | Idle skipped | On-CPU polls | `MC_SERVER` (non-wait / wait) | Workers (non-wait / wait) | Leaf unresolved % (`MC_SERVER` / Workers) |
| --- | ---: | ---: | ---: | --- | --- | --- |
| Mixed, 25 packs | `300,200` | `298,569` (`99.46%`) | `1,631` | `1,623` (`1,116 / 507`) | `8` (`4 / 4`) | `62.60%` / `0.00%` |
| Mixed, 50 packs | `285,320` | `282,593` (`99.04%`) | `2,727` | `2,722` (`2,247 / 475`) | `5` (`0 / 5`) | `75.09%` / `0.00%` |
| Chunk cycling | `306,188` | `304,217` (`99.36%`) | `1,971` | `563` (`31 / 532`) | `1,408` (`1,349 / 59`) | `4.97%` / `88.28%` |

- **Main-thread vs. worker split**: On `mixed25`/`mixed50`, **`MC_SERVER` executes 99.5%–99.8% of sampled CPU**, while workers are nearly idle. On `world-chunk-cycle`, **worker threads execute 97.8% of non-wait CPU** (`1,349` vs. `31`).
- **Endstone overhead**: `endstone_runtime.dll` accounted for only `1/1,623` (`0.06%`) leaf samples at 25 packs, `3/2,722` (`0.11%`) at 50 packs, and `4/1,971` (`0.20%`) during chunk cycling.
- **Top unattributed proprietary RVAs (scaled ~2× from 25 to 50 packs; NO symbol names fabricated)**:
  - `mixed25` / `mixed50` (`MC_SERVER`): `unknown+0x7ffeb7e7c055` (`42` / `78`), `bedrock_server.exe+0x36c36d5` (`40` / `67`), `bedrock_server.exe+0x5db76bf` (`23` / `41`), `ntdll.dll!RtlSizeHeap+0x2c2c` (`14` / `17`), `bedrock_server.exe+0x68d3204` (`25` at 50p), `bedrock_server.exe+0x5db52f4` (`16` at 50p).
  - `world-chunk-cycle` (workers): `bedrock_server.exe+0x1b99579` (`78`), `ntdll.dll!NtCreateFile+0x14` (`31`), `unknown+0x7ffeb7e7c040/4a/55/66` (`20/20/17/11`), `bedrock_server.exe+0x3abd0d1` (`10`), `bedrock_server.exe+0x91f33b1` (`10`), `bedrock_server.exe+0x719597b` (`9`).

### Official BDS `.cpuprofile` JS vs. Native Script API breakdown

- **Mixed, 25 packs** (`33,278.6 ms` total): `54.66%` Native Script API / `45.34%` JS. Top exclusive entries: `World::getDimension` (`14,573.39 ms`, `43.79%`, `199,801` calls — contains an outlier stall/exception cost vs. 50 packs; `benchmarks/pack/script_api.js` intentionally throws via `world.getDimension("eobench_missing")` every 6th iteration), `JS exercise` (`14,104.24 ms`, `42.38%`), `Dimension::getEntities` (`779.57 ms`, `33,300`), `World::getDynamicProperty` (`454.13 ms`, `99,900`), `World::setDynamicProperty` (`421.30 ms`, `66,600`), `ItemStack::getComponent` (`388.10 ms`, `33,300`).
- **Mixed, 50 packs** (`36,542.0 ms` total): `72.87%` JS / `27.13%` Native Script API. Top exclusive entries: `JS exercise` (`24,422.45 ms`, `66.83%`), `World::getDimension` (`2,700.07 ms`, `7.39%`, `438,601` calls = `6.16 µs/call`), `Dimension::getEntities` (`1,530.52 ms`, `4.19%`, `73,100` calls = `20.9 µs/call`), `World::getDynamicProperty` (`938.60 ms`, `219,300`), `World::setDynamicProperty` (`840.37 ms`, `146,200`), `ItemStack::getComponent` (`790.58 ms`, `73,100`).

### Phase 2 conclusion (Gate A remains OPEN)

Direct audit of Endstone `v0.11.18` (`d90d27a2add4991c5fd24c6440bf80f3bedc92e5`) confirmed stock `0.11.18` already includes `CircuitSceneGraph::update` dangling-reference pruning, `MainChunkSource::getRandomChunk` bucket-cursor autosave, `LevelChunk::tickImpl` random-tick prefetching, `NetworkChunkPublisher::sendQueuedChunks` rate-limiting, and `Streaming Pool` `min_backlog_duration_seconds_ = 0.0F`. Because `endstone_runtime.dll` accounts for `< 0.20%` of active leaf samples and the hottest repeating frames sit in stripped proprietary `bedrock_server.exe` RVAs (`62.6%–88.3%` leaf unresolved) and guest JS/Script API calls, no safe, independently verified BDS engine optimization patch can be justified without speculative binary hooking or benchmark-pack distortion. **Gate A remains OPEN.**

## Low-overhead 100 Hz deferred-symbol sampling & realistic gameplay workload (2026-12-22)

We upgraded [`benchmarks/tools/oncpu_sampler.cpp`](../benchmarks/tools/oncpu_sampler.cpp) with `--deferred-symbols` (all `DbgHelp` symbolization happens strictly after the capture loop finishes) and explicit wait-capture bias tracking (`confirmed_nonwait_samples` vs. `captured_in_wait_samples` / `wait_capture_bias_pct`). We also added [`benchmarks/pack/realistic_gameplay.js`](../benchmarks/pack/realistic_gameplay.js) (`realistic-gameplay` scenario, zero deliberate missing-dimension exception throws, bounded radius `getEntities` / `getPlayers`, `getTopmostBlock` + `getBlock`, periodic dynamic property updates, and `ItemStack` checks).

| Workload (25 packs, `n=30`) | Variant | Median MSPT | Mean MSPT | P95 / P99 MSPT | CPU (1 core) | Peak RSS | Overhead vs. Control |
| --- | --- | ---: | ---: | ---: | ---: | ---: | --- |
| `script-mixed` | Control (OFF) | `7.940` | `7.994` | `11.560 / 11.750` | `19.01%` | `739.0 MiB` | baseline |
| `script-mixed` | 100 Hz deferred-sym | **`7.805`** | `8.470` | `10.870 / 13.530` | `17.29%` | `736.6 MiB` | **`−1.7%` median** (self CPU `1,141 ms`) |
| `realistic-gameplay` | Control (OFF) | `10.675` | `10.881` | `12.710 / 13.110` | `24.01%` | `714.7 MiB` | baseline |
| `realistic-gameplay` | 100 Hz deferred-sym | **`10.640`** | `11.019` | `14.440 / 15.170` | `22.71%` | `715.6 MiB` | **`−0.3%` median** (self CPU `1,078 ms`) |
| `realistic-gameplay` | BDS Script prof (`F`) | `12.655` | `13.579` | `17.530 / 27.410` | `26.30%` | `768.1 MiB` | `+1.980 ms` (`+18.5%`) |

- **Sampling bias validated honestly**: Even with hardware TSC `QueryThreadCycleTime` gating, **`63.58%`** of `mixed25` samples (`323 / 508`) and **`54.45%`** of `realistic25` samples (`324 / 595`) were captured after the thread entered wait (`185` and `271` confirmed non-wait, respectively). Cycle-gated samples must never be treated as pure on-CPU without separating `captured_in_wait_samples`.
- **Overhead target met**: `100 Hz` deferred-symbol sampling cut median MSPT overhead from `+23.2%` (500 Hz live-sym) to **under `5%`** (`−1.7%` / `−0.3%`, within run-to-run noise) and cut profiler self-CPU nearly 3× (`3,000 → 1,141 ms`).
- **Realistic vs. synthetic comparison**: Eliminating `eobench_missing` exception throws still produced **`10.675 ms`** median MSPT (higher than `7.940 ms` synthetic `mixed25`) due to frequent `getEntities` (`133,400` calls), `getPlayers` (`133,400`), `getTopmostBlock` (`133,400`), `getBlock` (`133,400`), and `getComponent` (`133,400`). The same repeating `bedrock_server.exe` RVAs (`unknown+0x7ffeb7e7c055`, `bedrock_server.exe+0x68d3204`, `bedrock_server.exe+0x36c36d5`) dominate `MC_SERVER` non-wait leaves. Note also that BDS's `.cpuprofile` counts `533,601` `World::getDimension` calls (`42.59%`) even with valid dimension names only, so `.cpuprofile` exclusive percentages must be interpreted alongside exact call counts rather than treated as standalone proof of a single native bottleneck.

## Targeted isolated-operation instrumentation (Phase 11, exception-free)

To evaluate each Script API and world operation independently without deliberate missing-dimension throws, we added [`benchmarks/pack/isolated_ops.js`](../benchmarks/pack/isolated_ops.js) and [`benchmarks/scenarios/phase11_isolated_ops.json`](../benchmarks/scenarios/phase11_isolated_ops.json) and executed `n=3` independent repetitions (`30` samples each, `21/21` runs, `0` script failures, `20.0 TPS`) on stock Endstone `0.11.18` / BDS `1.26.71.1` build `54583804`.

| Isolated Operation | Calls / Tick | Median MSPT | P95 / P99 MSPT | CPU (1 core) | Median RSS | Est. ms / 1,000 calls |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `idle` | `0` | `1.515` | `7.59 / 11.76` | `3.07%` | `377.8 MiB` | — |
| `op-dimension-valid` | `1,200` | `5.590` | `17.60 / 21.21` | `8.41%` | `532.0 MiB` | `3.396` |
| `op-component-query` | `480` | `9.835` | `27.47 / 43.32` | `17.56%` | `538.8 MiB` | `17.333` |
| `op-block-query` | `240` | `6.120` | `24.52 / 44.22` | `11.25%` | `532.6 MiB` | `19.188` |
| `op-redstone` | `64` | `3.290` | `12.35 / 18.23` | `5.31%` | `480.8 MiB` | `27.734` |
| `op-player-query` | `800` | `26.350` | `108.64 / 130.76` | `16.07%` | `532.3 MiB` | `31.044` |
| `op-entity-query` | `240` | `29.460` | `72.34 / 86.95` | `32.32%` | `527.5 MiB` | `116.438` |

### `100 Hz` deferred-symbol server-thread leaf attribution (top 4 isolated ops)

| Operation | Confirmed non-wait | Wait-capture bias | `bedrock_server.exe` leaves | `endstone_runtime.dll` leaves | Top active proprietary leaf |
| --- | ---: | ---: | ---: | ---: | --- |
| `op-entity-query` | `11` | `0.00%` | `9` (`81.8%`) | `0` (`0.0%`) | all distinct stripped RVAs |
| `op-block-query` | `86` | `82.23%` | `76` (`88.4%`) | `1` (`1.2%`) | `bedrock_server.exe+0x36c36d5` (`8`) |
| `op-component-query` | `131` | `76.40%` | `105` (`80.2%`) | `0` (`0.0%`) | `bedrock_server.exe+0x36c36d5` (`8`), `+0x5db76bf` (`4`) |
| `op-redstone` | `48` | `91.44%` | `38` (`79.2%`) | `0` (`0.0%`) | `bedrock_server.exe+0x36c36d5` (`2`) |

**Stopping-rule verdict (Gate A)**: Across **276 confirmed non-wait server-thread samples** spanning four isolated workloads, **79%–88%** execute inside stripped proprietary `bedrock_server.exe` RVAs (`+0x36c36d5` recurs in every workload), while `endstone_runtime.dll` accounts for only **1 sample (`0.36%`)**. Because Endstone `0.11.18` already ships the six `#blameMojang` hooks and no accessible bound Endstone boundary shows >5% removable redundant work, **no speculative binary hook is shipped and Gate A remains OPEN.**
