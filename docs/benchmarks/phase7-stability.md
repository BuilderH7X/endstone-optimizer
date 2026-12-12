# Phase 7 stability

Windows reference host, BDS 1.26.65.1 build 53624742 and stock Endstone 0.11.16. All endurance instances use isolated output roots, the original benchmark packs, authenticated operation with an empty allowlist, the default watchdog, and an extended process sample every ten seconds. The Windows report-export build under test is SHA-256 `9db784057355e5174a1b74d3ed13f365223adb7bd9340ed5d7f452a96d4fbdba`. Later CI rebuilt and smoke-tested the final source. These are headless stress observations. The endurance instances overlap on the host and their measurements cannot be used as isolated throughput comparisons.

| Requested run | World and Script API workload |
| ---: | --- |
| 15 minutes | 50 original entity-query packs and 25 chickens |
| 30 minutes | 20 mixed packs and waves of four ticking areas |
| 60 minutes | 10 mixed packs and waves of two ticking areas |

For each saved-world check, the runner reopens a copy of the resulting world and executes the mixed Script API fixture. Working set samples indicate resident pages. Private commit and process peaks are separate. Neither counter establishes object retention or allocator fragmentation.

| Minutes | Packs | Region waves | Completed operations | Mean sampled MSPT | Minimum TPS | CPU % of one logical core | RSS MiB first/last/peak | Private commit MiB first/last/peak | Reopen operations |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- | --- | ---: |
| 15 | 50 | 0 | 5,420,316 | 30.46 | 20.00 | 59.0 | 1,077.1 / 325.1 / 1,081.0 | 1,346.3 / 1,349.6 / 1,349.6 | 3,624 |
| 30 | 20 | 60 | 8,646,132 | 15.70 | 20.00 | 50.9 | 800.9 / 485.7 / 1,321.9 | 1,064.2 / 2,169.8 / 2,169.8 | 3,624 |
| 60 | 10 | 60 | 5,760,601 | 6.77 | 20.00 | 19.2 | 690.8 / 245.9 / 885.3 | 950.7 / 1,695.4 / 1,695.4 | 3,648 |

The 15-minute run recorded 900 seconds of query traffic and closed cleanly. The copy reopened for a 15-second mixed workload. There were zero operation failures, with two scheduled callbacks pending at the end-marker. The large drop in working set occurred while sampled private commit stayed close to the starting observation.

The 30-minute run added 60 waves of ticking areas, executed 8.65 million mixed operations with zero failures, and closed cleanly. Private commit rose during the region waves from 1,064.2 through 1,662.7 to 2,169.8 MiB. Final RSS was 485.7 MiB. The reopened world completed 3,624 operations with zero failures and two scheduled callbacks pending at the marker, with a roughly 941.4 MiB private commit in that short run. The archived Phase 6 10-pack cycle also showed rising private commit, from 994.1 to 1,603.2 MiB, in a different workload. The Phase 7 growth occurred before the export, and cannot be attributed to live allocations, allocator fragmentation or a leak from these counters.

The 60-minute run completed 3,600 seconds, shut down cleanly and reopened the saved world. Its warm-up logged 193 `Block conversion` failures, with the first reported failure in every pack on the initial block read. This is consistent with the seeded chunk still loading during concurrent startup. The cumulative failure counters were identical at the first and last measurement markers. The measured hour had zero failures across 5,760,601 completed operations. The reopened world completed 3,648 cases with zero failures and two pending callbacks at the marker. The peak private commit was 1,695.4 MiB.

Reproduce using `benchmarks/tools/run.py` with `--variants D --repeats 1 --warmup 5 --interval 10 --extended`, the verified Windows runtime and isolated output paths and ports. Set `--duration` to 900, 1800 or 3600 and use `script-entity`, `world-mixed-cycle` or `world-extended-cycle` respectively. Reopen the saved world with `--world-template`, `--scenario script-mixed --packs 1 --warmup 3 --duration 15 --interval 1`.
