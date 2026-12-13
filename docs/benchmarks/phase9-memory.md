# Phase 9 — Memory and monitoring cost

Memory counters describe separate quantities. Windows working set measures resident pages, while private commit measures private committed virtual memory. Linux hosted raw results record RSS and virtual address size, with Windows-equivalent private commit unavailable. Region churn can raise retained process memory even on bare Bedrock. Benchmark outputs treat that observation separately from an allocation leak.

The report-export component replay preserved 3,816,790 allocations and 151,151,232 requested bytes per 36,000-sample candidate report. CSV, Markdown and JSON remained equivalent after excluding measured timing fields. A representative candidate peak was 80,572,416 bytes. AddressSanitizer and UndefinedBehaviorSanitizer passed. These are offline export timings and allocations. [Component CI](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49073722398)

## Hosted Windows monitoring controls

Three alternating 120-second pairs used the five-pack mixed script fixture. Minimum sampled TPS was 20.00 in every trial.

| Configuration | Trial median of mean sampled MSPT | Trial range | Median of mean working set |
| --- | ---: | ---: | ---: |
| Stock Endstone | 2.604 | 2.569–2.710 | 437.4 MiB |
| Optimizer installed, monitoring disabled | 2.563 | 2.519–2.631 | 429.3 MiB |

The ranges overlap. A separate 20-second allocation profile recorded two sampled threads and a combined sampled weight of 91,750,225 bytes. That profiler weight describes sampled allocation activity. It cannot establish retained memory or private commit. [Windows memory evidence](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49073122043)

## Windows reference host

Each cell shows a 90-second trial with ten mixed Script API packs, a ten-second warm-up and about 217,500 completed operations. The fixed fixture kept its initial area. The cycling fixture requested three waves of four areas.

| Configuration | Fixed private commit, first → last | Cycling private commit, first → last | Cycling peak RSS | Fixed / cycling mean sampled MSPT |
| --- | ---: | ---: | ---: | ---: |
| Bare BDS | 420.9 → 444.3 MiB | 444.8 → 526.9 MiB | 631.0 MiB | unavailable |
| Stock Endstone | 814.6 → 837.3 MiB | 840.0 → 910.7 MiB | 681.4 MiB | 3.364 / 3.604 |
| Optimizer installed, monitoring disabled | 814.1 → 837.8 MiB | 845.5 → 915.2 MiB | 683.9 MiB | 3.238 / 3.593 |
| Optimizer monitoring enabled | 811.1 → 834.6 MiB | 837.7 → 914.6 MiB | 681.3 MiB | 3.309 / 3.605 |

On this fixture, cycling added roughly 70–82 MiB of private commit, including 82 MiB on bare Bedrock. Fixed runs added about 23 MiB in each configuration. The telemetry callback averaged 25.09 µs fixed and 25.05 µs cycling with monitoring active. These single comparisons show the memory correlation and the approximate callback cost. They do not establish a whole-server performance improvement or the lifetime of those allocations.

Run `benchmarks/tools/phase8_matrix.py memory` with the Phase 9 executable and package. See [Phase 8 memory measurements](phase8-results.md#memory-and-monitoring-overhead) for the historical comparison.
