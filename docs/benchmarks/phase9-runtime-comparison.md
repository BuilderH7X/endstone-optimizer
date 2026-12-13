# Phase 9 — Paired runtime comparison

The Windows reference machine uses a Ryzen 5 7600X with six physical cores, twelve logical processors and 31.1 GiB RAM. The two stock Endstone stacks are Phase 8 `0.11.16` with BDS `1.26.65.1` build 53624742 and Phase 9 `0.11.17` with BDS `1.26.70.3` build 53798458. The comparison reuses the exact old benchmark source from v0.8.0 and the same seeds, workload bytes, properties and warm-up. Each runtime uses a new isolated world, online authentication and an empty allowlist. Trials alternate order in the middle pair. The test measures the combined runtime upgrade.

## Reproduced source optimization

The original benchmark compares repeated Overworld dimension lookup with reuse of an already validated reference. The callback cadence, checksums and completed work match. Each active pack completed 8,960 operations with checksum `440111104`. All runs reported zero measurement failures and a minimum sampled 20.00 TPS.

| Active packs | Operations per trial | Repeated lookup mean sampled MSPT | Reference reuse mean sampled MSPT |
| ---: | ---: | ---: | ---: |
| 1 | 8,960 | 0.60 | 0.54 |
| 5 | 44,800 | 1.14 | 0.88 |
| 10 | 89,600 | 1.81 | 1.13 |
| 20 | 179,200 | 2.88 | 2.19 |
| 50 | 448,000 | 6.52 | 5.77 |

The first four rows are scouting pairs. The 50-pack row uses the medians of three alternating pairs. It measured about 11.5% lower sampled MSPT for this specific source change, with broadly equivalent completion time. The same Phase 8 fixture measured 27.5% on the old runtime. The source change is in the controlled add-on and can apply only where the reference has the same lifetime and behavior. The plugin runs zero active engine optimization modules. [Phase 8 source results](phase8-results.md#reviewed-add-on-source)

Use `benchmarks/tools/phase9_runtime.py` for a paired stock-runtime comparison and `benchmarks/tools/phase8_matrix.py source` for the reviewed add-on case.
