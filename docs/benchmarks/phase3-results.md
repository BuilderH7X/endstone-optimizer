# Phase 3 results

Windows x64, clang-cl 21.1.8, Endstone 0.11.16 API 0.11 and BDS 1.26.65.1 build 53624742. Isolated authenticated test worlds used seed 4310926. No players connected. All Windows MSPT values below are periodic samples. Some exploratory trials shared the host, so system CPU and RSS differences are descriptive.

## One-pass diagnostic grouping

These comparisons measure the same ordered per-dimension actor IDs through both paths in the same callback. Three dimension comparisons are made for each listed observation. Order between timing paths alternates. These are median microseconds for the diagnostic grouping sub-operation. They exclude unrelated report and game work.

| Sampled loaded actors | Observations | One world scan µs | Per-dimension scans µs | Ordering or membership mismatches |
| ---: | ---: | ---: | ---: | ---: |
| 50 | 5 | 11.60 | 27.20 | 0 |
| 100, empty-result query load | 5 | 20.80 | 45.60 | 0 |
| 250, large-result query load | 7 | 38.70 | 78.80 | 0 |
| 500, idle actors | 9 | 60.10 | 132.30 | 0 |
| 1,000, idle actors | 15 | 132.00 | 287.70 | 0 |

The grouping pass at 500 actors measured about **55% less elapsed time** in this short run. The published observer reuses the one-traversal design. This result does not represent a BDS entity-processing or server-wide speedup. Engine module count is zero.

## Query and lifecycle workloads

| Scenario | Loaded actors at last sample | Completed calls | Returned results | Sampled MSPT |
| --- | ---: | ---: | ---: | ---: |
| 50 actor radius | 50 | 2,916 | 1,860 | 2.003 |
| 100 actor radius | 101 | 2,904 | 27,936 | 2.873 |
| 100 actor bounding box | 100 | 2,904 | 290,400 | 3.668 |
| 100 actor distributed moving centre | 101 | 2,904 | 4,798 | 3.325 |
| 250 actor large result | 250 | 2,916 | 729,000 | 7.330 |
| Same-callback spawn, teleport, damage and remove | 0 | 240 | 240 | 2.343 |

The 240-operation lifecycle run checked position and dynamic property values, reported no operation errors, and finished with checksum 295490808. These are test-pack invariants. Collision, dimension transfer and multiplayer outcomes require independent verification.

A stock/Endstone control with 50 actors was also executed. Stock returned 145,800 entries from 2,916 calls, and Endstone returned 145,200 from 2,904 calls. Both returned 50 per call. The stock harness has no MSPT sampler. Endstone sampled 2.713 MSPT at 20 TPS. Matching results per call support the intended fixture behavior, while the measured operation totals differ.

## Isolated fixed-work controls

Each case completed 2,880 calls. The query pack resolved its Overworld reference once when starting the workload. Empty-result tests returned zero and had checksum zero even as population increased.

| Query | Last sampled actors | Returned results | Sampled MSPT | CPU % | RSS MiB | Binding delta weight |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Empty result, no spawned chickens | 2 | 0 | 1.258 | 2.48 | 608.8 | 2,095.69 ms |
| Empty result, 100 spawned chickens | 101 | 0 | 3.072 | 6.92 | 608.5 | 2,101.01 ms |
| Large result, 100 spawned chickens | 100 | 288,000 | 2.772 | 11.63 | 610.6 | 171.57 ms |

The script exporter assigned 2,880 samples to the binding in each run. The weighted deltas moved in the opposite direction from returned result count. This capture format assigns time gaps to sampled frames and cannot isolate the per-call cost of native search, filtering or wrapper construction. A change in candidate population also changes simulation work. The three observations supply no basis for replacing the native query.

The 1,000-actor benchmark stayed at 20 sampled TPS with 38.902 mean MSPT, 80.08% of one logical core and 623.0 MiB mean working set. The highest sampled point was 41.12 MSPT. Population scaling stopped there in this dense fixture. A 2,000-actor run and larger workloads remain untested.

## AI and obstacle research

| 100 custom actors | Sampled MSPT | CPU % of one core | Mean RSS MiB | Native capture bytes |
| --- | ---: | ---: | ---: | ---: |
| Open control | 3.108 | 12.11 | 621.5 | 51,032 |
| Floor and barrier | 2.905 | 6.25 | 616.9 | 49,396 |

Both 12-second traces contained deliberate wait frames and allocator-adjacent or unresolved frames. `ZwDelayExecution` was the largest frame in both captures. Neither trace identified a verified AI goal, collision, or pathfinding bottleneck. The obstacle variation cannot establish route equivalence.

During the 100-actor large-result workload, a 16.3-second allocation capture exposed two roots. The largest sampled self weights were 30,408,646 bytes under the profiler's allocator label and 24,641,489 bytes at an unresolved address. These are sampling weights and cannot establish retained memory or identify the query's allocation source.

## Add-on count matrix

Eight-second exploratory empty-result trials used the new query pack. Fixed mode divided a requested 12 calls per tick among at most 12 active packs. Scaled mode requested one call per active pack per tick. At larger counts, per-pack console start and mark commands take longer. The observed call totals include per-pack boundary skew. Every captured result and error count was zero.

| Installed packs | Active, fixed / scaled | Calls, fixed / scaled | Sampled MSPT, fixed / scaled | RSS MiB, fixed / scaled |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 1 / 1 | 1,956 / 163 | 1.418 / 1.310 | 612 / 606 |
| 5 | 5 / 5 | 2,004 / 843 | 1.645 / 1.795 | 647 / 646 |
| 10 | 10 / 10 | 2,123 / 1,740 | 2.173 / 2.383 | 697 / 692 |
| 20 | 12 / 20 | 2,158 / 3,783 | 4.217 / 3.455 | 783 / 785 |
| 30 | 12 / 30 | 2,164 / 5,979 | 4.635 / 4.628 | 879 / 879 |
| 50 | 12 / 50 | 2,153 / 11,830 | 6.828 / 7.793 | 1,077 / 1,080 |

The original six packs also passed fresh short regression trials on Phase 3. No claim covers arbitrary third-party packs.

## Dense and distributed population

Two 22-second Spark runs started with 500 spawned chickens. The dense layout's sampled mean was 18.155 MSPT, 38.78% of one core and 614.0 MiB RSS. The distributed layout measured 11.297 MSPT, 22.02% of one core and 614.4 MiB RSS. Their last sampled populations were 500 and 501. Both had 39 ordered shadow matches and zero mismatches. Terrain, loaded regions and movement also varied. This comparison does not isolate collision processing.

The five-pack mixed stability smoke completed 300 seconds and shut down cleanly with 48,059 completed calls, 187,358 counted results, and no reported script errors. It recorded 2.162 MSPT, 5.01% of one core and 644.5 MiB mean working set.

## Monitoring-only comparison

One Phase 2 and one Phase 3 run with entity diagnostics off used a 60-second warm-up and 120 seconds of measurement. Both runs began with 250 spawned chickens. The final sampled populations were 250 and 251. The sample windows overlapped separate exploratory trials.

| Plugin | Sampled MSPT | Sampled TPS | CPU % of one core | Mean RSS MiB |
| --- | ---: | ---: | ---: | ---: |
| Phase 2 | 5.853 | 20.0 | 12.06 | 589.0 |
| Phase 3 | 5.868 | 20.0 | 13.82 | 589.7 |

This control confirms the Phase 3 default path ran at comparable sampled MSPT. The separate process CPU observations and unmatched final population do not establish work equivalence or an overhead delta.

## Fifteen-minute entity stability

The Windows entity run measured 15 minutes after a short warm-up and stopped cleanly. It started with 250 spawned chickens and ended with 258 observed loaded actors. It sampled 3.292 MSPT, 7.77% of one logical core and a mean working set of 469.8 MiB. Observed working set ranged from 28.1–595.9 MiB, while process commit and whole-host memory pressure were not controlled. The benchmark build retained 120 recent observations and reported 501 ordered shadow matches, 0 ordering differences, and no missing or unexpected actor IDs. Other isolated research workloads ran during part of this soak. The 30-minute mixed and 60-minute stability targets remain outstanding.

## Verification scope

`/eo report optimization` exposes the full nested status and snapshot data. Windows same-world startup, diagnostics and provider integration passed. [Correctness](phase3-correctness.md) · [Stability](phase3-stability.md) · [Module matrix](../optimization-modules.md)
