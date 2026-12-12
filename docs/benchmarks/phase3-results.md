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

## AI and obstacle research

| 100 custom actors | Sampled MSPT | CPU % of one core | Mean RSS MiB | Native capture bytes |
| --- | ---: | ---: | ---: | ---: |
| Open control | 3.108 | 12.11 | See trial notes | Captured locally |
| Floor and barrier | 2.905 | 6.25 | 616.9 | 49,396 |

Both 12-second traces contained deliberate wait frames and allocator-adjacent or unresolved frames. `ZwDelayExecution` was the largest frame in both captures. Neither trace identified a verified AI goal, collision, or pathfinding bottleneck. The obstacle variation cannot establish route equivalence.

## Verification scope

`/eo report optimization` exposes the full nested status and snapshot data. Windows same-world startup, diagnostics and provider integration passed. [Correctness](phase3-correctness.md) · [Stability](phase3-stability.md) · [Module matrix](../optimization-modules.md)
