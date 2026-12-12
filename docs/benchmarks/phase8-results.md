# Phase 8 results

Benchmarks use BDS 1.26.65.1 and Endstone 0.11.16. The Windows reference host has a Ryzen 5 7600X, six physical cores, twelve logical processors and 31.1 GiB of installed RAM. Trials use isolated worlds with authentication enabled and an empty allowlist. TPS and MSPT readings are periodic samples.

Phase 8 provides performance advice, hardware-aware setting proposals, native pack inspection, the official Windows archive workflow, and experimental Overworld preparation. There are zero active Minecraft engine optimizations and zero Optimizer engine workers. Source reference reuse reduces work in a particular benchmark add-on. Stock BDS gains from removing a low worker cap are configuration results. The Endstone loader is stock and unchanged.

## BDS worker configuration

Three trials per setting used the eight separated ticking-area requests from the Phase 5 stock chunk fixture. The second repetition ran in reverse order. Each used a fresh world with the same seed, five seconds of warm-up and a 30-second window. The sampled threshold was 1,400 loaded Overworld chunks, and all trials eventually observed 1,475. This measures stock preparation activity. It does not measure connected chunk delivery, complete generated payload equivalence or a process-wide worker count.

| BDS max-threads | Median seconds to milestone | Range (s) |
| ---: | ---: | ---: |
| 1 | 18.05 | 18.00–20.06 |
| 2 | 20.02 | 18.04–20.03 |
| 3 | 9.01 | 9.01–12.02 |
| 4 | 7.05 | 7.04–8.02 |
| 6 | 5.06 | 5.01–7.04 |
| 8 | 5.01 | 5.01–7.02 |
| 12 | 5.07 | 5.06–6.05 |
| 0 (automatic) | 6.05 | 5.06–6.05 |

Six, eight, twelve and automatic were close at the one-second sampling resolution. This fixture supports trialing a higher worker setting when the existing cap is one or two. It does not establish a universal best setting. The host's earlier affinity tests measured a distinct change in CPU availability and observed 22.07 seconds on one physical core down to 5.00 seconds on twelve logical processors. [Affinity results](phase5-core-scaling.md)

## Reviewed add-on source

The native scanner flagged six named-import-bound dimension lookups in the original mixed fixture and produced a linkable source excerpt. That is a static suggestion. The benchmark isolates reuse in the project-owned dimension fixture. Both modes validate the same `dimension.id`, update the same sequence checksum and execute the same callback count.

| Active packs | Completed calls per trial | Repeated resolution mean sampled MSPT | Reference reuse mean sampled MSPT |
| ---: | ---: | ---: | ---: |
| 1 | 8,960 | 0.706 | 0.610 |
| 5 | 44,800 | 1.226 | 1.066 |
| 10 | 89,600 | 1.913 | 1.421 |
| 20 | 179,200 | 3.314 | 3.346 |
| 50 | 448,000 | 7.614 | 5.523 |

The first four rows are scouting pairs. The last row reports medians across three alternating pairs. The 50-pack ranges were 7.470–8.491 and 5.484–6.023 ms, with about seven seconds of fixed work after eight seconds of warm-up. Each pack completed 8,960 calls with checksum `440111104`, zero failures and zero pending callbacks. Trial median sampled MSPT was 27.5% lower for this modified workload. Median process CPU use was 14.73% and 11.61% of one logical core. Working sets were roughly 1,000 MiB in both. Ticks kept pace with the schedule in both modes, so equal work took about the same wall time. [Reviewed source fixture](../addon-performance-advisor.md)

## Official Windows pack archives

The native tool used the exact Windows BDS binary to bake five project-owned Script API packs. It verified original hashes and output manifests. Loose files fell from 15 to 10 per five-pack set. Stored size rose from **35,195 to 36,580 bytes**. These small source packs show archive consolidation without a disk-space saving.

Across three alternating fresh-start pairs, the median time to the server startup marker was 6.095 s loose (5.992–6.246) and 6.021 s archived (5.988–6.158). The median work interval was 4.571 and 4.633 s. All trials completed exactly 2,700 operations, with checksum `292140` per pack, zero warm-up and measurement failures, and zero pending callbacks. Sampled MSPT was 1.170 and 1.074 at the trial median. These ranges and short runs provide pack behavior parity and no clear startup or gameplay speedup. One loose trial showed low working-set residency with private commit near the other runs. The packaged-tool smoke independently reopened a world with the baked workload. [Windows runtime smoke](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49023996042) · [Pack tool and client requirements](../pack-optimization.md)

## Overworld preparation

The controller verified one explicit loaded target on each platform and removed its named area. Pausing and canceling also cleared the temporary operation. This is a positive SDK observation of a loaded coordinate during a headless session. [Experimental controller and rollback](../world-pregeneration.md)

Three headless fresh/prepared pairs used identical route coordinates, seed, stock automatic workers, and view and simulation settings. The prepared copy was produced by the stock route's 30-second preload run and reached the 1,400-loaded-chunk marker at 6.05 seconds during preparation. Its saved database occupied 2,344,989 bytes before reopen. The live-readiness medians were **5.05 s fresh** (5.02–5.10) and **5.02 s prepared** (4.04–5.04), with all conditions observing 1,475 loaded chunks. Median mean sampled MSPT was 1.881 and 1.805. Median peak sampled RSS was 752.5 and 753.8 MiB. Fresh worlds occupied about 2.15–2.32 MiB after the route. Prepared copies occupied about 0.92–0.94 MiB after replay and save. On-disk differences include the saved database's current representation. These results give no clear readiness gain at one-second resolution. Authenticated exploration and client chunk receipt are unmeasured.

## Memory and monitoring overhead

Each point is one Windows trial with ten mixed Script API packs, ten seconds of warm-up and 90 seconds of process sampling. The fixed fixture keeps its spawn area loaded. The cycle fixture requests three waves of four additional areas. Trials completed roughly 217,500 work items with no measured failures, but callback counts and checksums varied with time. A bare BDS trial lacks Endstone's sampled MSPT command.

| Runtime | Fixed private commit first → last MiB | Cycle private commit first → last MiB | Cycle peak RSS MiB | Fixed / cycle mean sampled MSPT |
| --- | ---: | ---: | ---: | ---: |
| Bare BDS | 463.4 → 486.3 | 483.1 → 563.8 | 662.7 | unavailable |
| Stock Endstone | 955.5 → 979.1 | 981.4 → 1,057.3 | 791.8 | 4.77 / 5.17 |
| Optimizer installed, monitoring disabled | 957.3 → 980.8 | 985.6 → 1,057.9 | 793.4 | 4.66 / 5.17 |
| Optimizer monitoring enabled | 978.6 → 999.0 | 984.6 → 1,053.0 | 787.6 | 4.71 / 5.20 |

Cycling raised commit by about 68–81 MiB across all configurations, including bare BDS. The fixed-region workloads grew by about 20–24 MiB. This supports a workload correlation. It cannot explain every allocation in the Phase 7 30-minute result or prove a leak. No allocation-lifetime or comparable Windows virtual-address measurement was obtained in this matrix. RSS and private commit describe different memory counters.

A sequential 10-minute follow-up with 20 identical region waves and ten mixed packs reproduced a nearly equal commit increase on the bare and stock loader builds. Bare BDS rose from 482.9 to 735.2 MiB and stock Endstone rose from 979.7 to 1,231.0 MiB. They completed 1,440,756 and 1,441,068 operations, respectively, with zero setup, warm-up, measurement or post-measurement failures. The Endstone process began at a higher memory level. The repeated-region growth was present in the bare process. The data does not attribute the growth to a specific allocation or establish its long-term retention.

With monitoring enabled, the mean telemetry callback was 31.86 µs in the fixed fixture and 31.03 µs during cycling. The single runs cannot resolve a whole-server overhead delta. The adaptive controller defers optional entity diagnostics only and the default leaves it off. Earlier repeated disabled-monitoring comparisons offer a separate control. [Phase 7 profiling overhead](phase7-memory.md#runtime-overhead-and-allocation-sampling)

## Optimizer export regression

The existing component benchmark repeated five pairs at 36,000 samples. It preserved the Phase 7 allocation count of 3,816,790 and 151,151,232 requested bytes. Median isolated peak RSS was 76.8 MiB in the follow-up. CSV, Markdown and JSON retained byte parity after masking measured timing fields. AddressSanitizer and UndefinedBehaviorSanitizer passed for export and the native toolkit. [Component and sanitizer workflow](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49024001438)

## Evidence and reproduction

Use `benchmarks/tools/phase8_matrix.py` to run one comparison group on the verified runtime. The terrain comparison accepts the saved world from a completed `world-chunk-ramp` run. The archive comparison requires the native Windows toolkit. Each trial uses a new output directory. The adviser and platform limitations are documented in [Phase 8](../phase8.md).
