# Phase 7 report export memory

Hosted Ubuntu 24.04, Clang 18 Release, five fresh processes per treatment at each sample count, alternating order. The fixture uses the actual native `write_report` on generated telemetry rows with varied numbers, nullable fields and UTF-8 metadata. Both treatments write the complete CSV, JSON and Markdown files. [Workflow and raw numeric output](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49001859409)

| Rows | C++ allocation calls before → after | Cumulative requested bytes before → after | Median peak RSS MiB before → after | Median wall ms before → after |
| ---: | ---: | ---: | ---: | ---: |
| 0 | 715 → 700 | 71,272 → 46,352 | 3.14 → 3.15 | 0.343 → 0.362 |
| 1 | 831 → 816 | 75,688 → 50,728 | 3.27 → 3.26 | 0.362 → 0.363 |
| 3,600 | 382,450 → 382,379 | 21,823,648 → 15,078,272 | 13.68 → 10.48 | 45.67 → 45.98 |
| 36,000 | 3,816,880 → 3,816,790 | 209,201,280 → 151,151,232 | 99.42 → 76.66 | 449.93 → 456.56 |

At 36,000 rows the JSON was about 22.53 MB. Streaming the finished JSON file avoids an intermediate string of that size and its growth. Vector reservation prevents reallocations, and moved metadata and CSV buffers avoid ownership-preserving copies. The fixture requested 27.7% fewer bytes through the instrumented ordinary C++ `new` calls, with 22.9% lower peak process RSS. Cumulative requested bytes measure traffic across calls. This counter excludes over-aligned allocations and direct allocations inside C or the kernel, and provides no retained-byte, fragmentation, or private-commit estimate.

The 36,000-row wall range was 442.78–476.13 ms before and 450.64–483.59 ms after. Median process CPU was 449.89 → 456.55 ms. At 3,600 rows the wall ranges were 44.30–50.15 ms and 45.46–50.46 ms. The measured benefit is lower temporary memory use. The change runs in the existing on-demand report worker. Server ticks, network packets and the telemetry collection path never enter this exporter during ordinary monitoring.

The export includes the same schema and all sample values. The fixture checked exact output bytes after masking only measured elapsed-time fields. Linux AddressSanitizer and UndefinedBehaviorSanitizer completed a 36,000-row export. [Correctness and run method](phase7-correctness.md) · [Ownership and memory-counter definitions](../research/native-memory-ownership.md)

## Runtime overhead and allocation sampling

A separate Windows 2022 hosted run compared bare Endstone with Optimizer installed with monitoring disabled. Three alternating pairs used the same seed and five mixed packs, 60 seconds of warm-up and 120 seconds of sampling. These are throughput runs with potentially different executed callback counts. The median of trial mean sampled MSPT was 3.97 ms bare and 3.89 ms disabled, with overlapping ranges (3.82–3.99 ms and 3.82–4.04 ms). Median working set was 458.4 and 458.1 MiB respectively. Minimum sampled TPS stayed at 20. The process CPU readings ranged from 0.10% to 0.21% of one logical core across both variants on this hosted fixture. The comparison found no detectable overhead at its resolution.

A separate single 20-second treatment added Spark allocation sampling to enabled monitoring. Mean sampled MSPT was 3.96 ms without Spark and 4.34 ms with Spark. Mean RSS was 559.7 and 582.1 MiB. The exported allocation profile had 98,565,956 bytes of cumulative sampled weight across three roots. Sample count and allocation lifetime were unavailable. This treatment establishes that local allocation export can be read. Its overhead observation combines process variance and profiler cost. [Disabled-monitoring and allocation profiling run](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49002770121)
