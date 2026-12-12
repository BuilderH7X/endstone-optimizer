# Phase 2 measured results

The Windows tests used Endstone 0.11.16 and Bedrock 1.26.65.1 build 53624742 on the Ryzen 5 7600X host from Phase 1. All reported MSPT and TPS figures are sampled. No players connected. Trials used new test worlds and normal online authentication. Several exploratory trials shared the host with other isolated server trials. Treat the CPU and working-set readings as observations, with limited causal confidence.

## Longer baseline

Two runs per configuration used a 60-second warm-up and 120-second measurement. All configurations sampled 20 TPS. Ranges below show both run values rounded to the stated precision.

| Configuration | Sampled MSPT | CPU, % of one core | Mean working set, MiB |
| --- | ---: | ---: | ---: |
| Endstone | 0.458–0.598 | 1.13–1.45 | 495.8–513.2 |
| Endstone + Phase 1 | 0.396–0.500 | 1.46–1.54 | 495.7–496.4 |
| Endstone + Phase 2 | 0.385–0.416 | 0.76–0.98 | 495.7–496.8 |

An earlier additional 120-second pair measured 0.478/0.474 MSPT and 133.2/497.1 MiB for Endstone and Phase 1. The low working set recurred without an optimizer DLL. Neither code ownership nor memory leakage follows from process RSS differences. Commit, external memory pressure and working-set trimming were not isolated. In the ordinary 15-minute Phase 2 idle run, the working set moved from 514.8 to 517.2 MiB and the sampled peak was 517.3 MiB. That run averaged 0.493 MSPT and 1.23% of one core, recorded a mean callback duration of 38.07 µs with extended resources and incidents enabled, and stopped gracefully. Thirty-minute and one-hour stability remain unverified.

## Profiler overhead under arithmetic load

One 20-second observation per condition at 32 arithmetic operations per callback. Captures stayed local. Every run sampled 20 TPS. Work totals illustrate throughput variation. Differences between individual runs are insufficient to estimate causal overhead.

| Condition | MSPT | CPU % | RSS MiB | Completed operations | Capture bytes |
| --- | ---: | ---: | ---: | ---: | --- |
| Extended monitoring | 7.466 | 14.06 | 514.8 | 12,896 | — |
| Spark, 4 ms | 7.856 | 15.62 | 527.2 | 13,312 | 43,525 |
| Microsoft Script Profiler | 9.246 | 21.33 | 525.9 | 12,960 | 25,879 |
| Both | 8.830 | 19.84 | 539.5 | 13,440 | 25,277 + 49,522 |

A six-second monitor-disabled smoke measured 2.167 MSPT at the default lighter arithmetic workload. It exercised the control path. Same-work repeated overhead comparisons, saturation beyond the observed load, and sampling-interval tuning need further measurements.

## Matched Script API investigation

The repeated dimension lookup and reused-reference cases each executed **7,680 operations** with checksum **1,331,142,656**. They took 11.97 and 12.00 seconds, with sampled MSPT of **0.953** and **0.812**. The binding label `World::getDimension` received 7,680 samples and 49.6% of exported time-delta weight in the repeated case. It was absent from the reuse capture. The reused case recorded 244 samples in total, with `perform` at 57.0% of its own weighted capture. Sample counts and weights are profiler-derived. The measurements identify avoided calls in this pack. They do not identify the underlying native cost or establish a general speedup. The independent three-dimension workload completed 6,496 operations and assigned 31.5% of its script-profile time-delta weight to the binding.

## Native execution, allocation and add-on observations

- With 100 prepared chickens, the entity query workload completed 2,992 calls with 150,036 returned results and 3.776 sampled MSPT. The empty control completed 2,040 calls with 1,020 returned results and 1.725 sampled MSPT over a different interval. Returned result count and CPU changed together. The design cannot isolate filter cost from enumeration or result conversion.
- The 100-entity query native capture ranked `ZwDelayExecution` at 11,112.59 ms self weight (62.1%), `initMallocRedirect` at 3,124.86 ms (17.5%), and an unresolved address at 501.65 ms (2.8%). These are profiler-provided names and addresses. Pacing explains part of elapsed sample weight. The allocator label alone cannot identify the path that requested memory.
- The custom AI case retained 100 entities after warm-up and observed 3.608 MSPT with all-thread capture. Spark exposed 59 roots, including observed wait stacks in a LevelDB-named thread. The allocation run returned 33,554,368 sampled self bytes under the allocator label on its largest root and 11,534,314 at unresolved `0x207722`. Allocation weights describe sampled requests, with no estimate of retained bytes.
- The headless chunk-generation trial used 34.03% of one logical core and 1.582 sampled MSPT. The all-thread trace included waiting and unresolved frames. This workload exercises ticking-area generation. Client publishing, real player movement and matched pregenerated loading remain unverified.
- Twenty packs at a fixed total weight completed 12,482 operations and sampled 11.036 MSPT. Twenty packs at the higher total weight completed 15,744 operations and sampled 12.224 MSPT. A separate 50-pack mixed run sampled 13.498 MSPT and used a mean 1,086.2 MiB working set. These short runs cover execution and bounded setup. They cannot isolate installed pack count from workload.
- Native integration restarted the same Windows world twice. Both profiler types exported locally. An explicit low-threshold fixture captured 8.725 and 7.933 MSPT incidents at 20 sampled TPS. Incident cause was unknown. Offline reports rendered native, script and allocation flame graphs from real inputs. The script exporter used basename-only paths, so the analyzer left those samples unattributed.

A post-trigger smoke crossed a deliberately low threshold at **7.41 sampled MSPT**, started one native capture and exported it locally. The profile begins after detection. Two staged arithmetic load probes sampled **21.334 MSPT** at three active packs and **32.070 MSPT** at five. This did not establish 50–100 MSPT operating points.

Linux and player verification are tracked in [compatibility](../compatibility.md). Phase 1 data remains in the [original baseline](phase1-baseline.md).
