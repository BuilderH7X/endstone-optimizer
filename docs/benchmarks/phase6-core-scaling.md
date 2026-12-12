# Phase 6 core scaling

The previous stock matrix provides the reproducible bound for chunk readiness through 12 logical CPUs on a Ryzen 5 7600X. The three physical core condition reached the threshold within 7–8 seconds, compared with 21–22 seconds with one. The measured workers belonged to BDS's streaming pool. [Stock matrix](phase5-core-scaling.md)

Phase 6 also constrained Windows affinity during an identical 50-pack, 100-chicken fixed-work query. Fixture setup occurred before applying the process mask. The masks selected one logical sibling per physical core at budgets one through six. Eight processor IDs used both siblings across four physical cores. Twelve used all six sibling pairs. The seven runs used identical pack hashes, 18,000 completed queries, zero failures and identical per-pack checksums.

| Allowed logical CPUs | Time (s) | Mean MSPT | Minimum sampled TPS | Busiest thread CPU (s) | Completed |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 3.088 | 37.77 | 17.07 | 2.078 | 18,000 |
| 2 | 3.269 | 44.49 | 15.69 | 2.547 | 18,000 |
| 3 | 3.001 | 39.52 | 19.46 | 1.672 | 18,000 |
| 4 | 2.993 | 45.31 | 13.85 | 1.938 | 18,000 |
| 6 | 3.042 | 35.29 | 17.02 | 2.000 | 18,000 |
| 8 | 3.001 | 35.57 | 20.00 | 1.906 | 18,000 |
| 12 | 3.001 | 35.65 | 18.01 | 1.703 | 18,000 |

Each condition was a single short scout with other endurance instances running. The results do not resolve dependable per-core scaling for the scripted workload. The three-core and full-affinity work windows were both about three seconds. An initial one-core launch hit delayed chunk preload during actor setup. The retry applied affinity after preparing the same fixture.

The Phase 6 launch still has zero Optimizer engine workers and a null engine worker budget. The upstream adapter patch changes a synchronous allocation strategy. It has no scheduler or parallel operation. No new one-worker versus three-worker engine comparison is possible without a supported worker operation.
