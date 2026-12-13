# Phase 9 — Stock Bedrock worker settings

Windows 11 build 26300 reference host with a Ryzen 5 7600X (six physical cores, twelve logical processors and 31.1 GiB RAM). Stock Endstone 0.11.17 and Bedrock 1.26.70.3 build 53798458, with online authentication and an empty allowlist. Each setting had three fresh seeded worlds, 5 s warm-up and 30 s sampling. The second repetition reversed the order. The test requested the same eight separated ticking areas and sampled status once per second.

| BDS max-threads | Median seconds to 1,400 loaded chunks | Range in seconds | Median mean sampled MSPT |
| ---: | ---: | ---: | ---: |
| Automatic | 4.05 | 4.03–5.06 | 1.695 |
| 1 | 17.03 | 17.02–18.06 | 1.266 |
| 2 | 17.03 | 17.01–17.07 | 1.220 |
| 3 | 9.06 | 9.04–10.03 | 1.698 |
| 4 | 7.01 | 6.04–7.05 | 1.539 |
| 6 | 4.06 | 4.03–5.03 | 1.684 |
| 8 | 5.02 | 5.01–5.05 | 1.670 |
| 12 | 5.02 | 4.04–5.04 | 1.994 |

Each trial observed a peak of 1,475 loaded Overworld chunks and a minimum sampled 20.00 TPS. Automatic was about 76% quicker than the one-worker setting for this milestone. Both automatic and six were within one sampling interval. This reproduces the earlier advantage of avoiding a low worker cap for this workload. The largest configured setting was 12, with all twelve logical processors available to the process. The setting does not measure actual internal concurrency, main-thread CPU, workload affinity, or client chunk delivery.

## Process affinity

A separate 21-trial sweep used stock automatic workers and constrained the owned Bedrock process before the measured chunk workload. The one- through six-core cases used one logical processor per physical core. The eight- and twelve-logical-processor cases added SMT siblings. Results are medians across three trials and ranges in seconds.

| Available CPU allocation | Median | Range |
| --- | ---: | ---: |
| 1 physical core | 19.06 | 18.13–22.06 |
| 2 physical cores | 9.06 | 9.05–9.07 |
| 3 physical cores | 7.03 | 6.03–7.04 |
| 4 physical cores | 5.04 | 5.01–5.05 |
| 6 physical cores | 4.04 | 4.04–4.07 |
| 8 logical processors | 4.07 | 4.04–5.01 |
| 12 logical processors | 4.04 | 4.03–5.03 |

Every trial observed 1,475 loaded chunks and a sampled minimum of 20.00 TPS. Six physical cores, eight logical processors and twelve logical processors were close within the one-second sampling resolution. There was no reference host with an allocation larger than twelve.

Reproduce the worker-cap test with `benchmarks/tools/phase8_matrix.py threads`. See the [Phase 8 results](phase8-results.md).
