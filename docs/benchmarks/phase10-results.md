# Phase 10 benchmark results

The runtime target is Endstone 0.11.17, BDS 1.26.70.3 and stable Script API 2.11.0. Each playerless trial used an isolated seeded world. Online authentication and the allowlist remained enabled. See the [binary identities and build numbers](../compatibility.md).

## Native report export

Five alternating pairs on hosted Ubuntu 24.04 exported 36,000 rows. Median peak RSS declined from 76.83 MiB in Phase 9 to 73.81 MiB. Requested allocation bytes declined from 151,151,424 to 144,860,016, with equivalent report contents after normalizing timing fields. This measures the Optimizer report exporter. [Method, allocation counts and tests](../phase10.md#report-export)

## Combined workload saturation

The hosted Ubuntu 24.04 runner reported an Intel Xeon Platinum 8573C, two physical cores, four logical processors and approximately 15.6 GiB RAM. Each level used three trials with a 10-second warm-up, up to 35 seconds of measurement at two-second cadence and six seconds of recovery sampling. Every 30 seconds the fixture requested a wave of four regions. The mixed packs exercised Script API entity queries, block reads, calculations and dynamic properties. Memory below is the highest sampled working set across the three trials. [Combined workload artifact and logs](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49114361410)

| Mixed packs | Seeded entities | Median mean MSPT | Minimum sampled TPS | Peak RSS | Outcome |
| ---: | ---: | ---: | ---: | ---: | --- |
| 5 | 50 | 4.324 | 20.00 | 774.5 MiB | Sustained |
| 10 | 100 | 7.843 | 20.00 | 844.5 MiB | Sustained |
| 20 | 250 | 21.389 | 20.00 | 931.9 MiB | Sustained |
| 50 | 500 | 93.047 | 9.37 | 1,245.5 MiB | Safety stop in all three trials |

The guard stopped the last level after three consecutive samples crossed the TPS or MSPT limit. All four levels recorded zero warm-up, measured and post-measurement workload errors. The tested ceiling is specific to this load and runner.

A separate fixed-work ladder using stock Endstone without Optimizer passed at 60, 64 and 65 mixed packs. At 66 packs all three trials still sampled 20 TPS, but BDS logged a Script API `ItemStack` registration error and the work counters recorded 3,320 failures overall. Throughput or TPS alone would miss this correctness limit. [Stock runtime control](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49114370060)

## Reproduction

Run on a disposable, downloaded runtime with the verified binary identity and follow the [benchmark methodology](methodology.md). The headless stress suite is available in the Linux workflow or through `tests/runtime_saturation.py`. Use the matrix's overhead group with both the current and previous plugin paths for the seven operating modes. Its advisor group compares normal recording and explicit advice requests, with enough warm-up for the advisor's observation window. The matrix also has worker-cap, dimension reference, immutable serialization, loose-versus-archived pack, and request-driven advisor comparisons. Run these sequentially on a quiet reference host for comparable timings. [Benchmark scripts](../../benchmarks/tools)
