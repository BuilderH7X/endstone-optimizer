# Phase 8 stability

The first hosted Ubuntu endurance run used the exact pinned Linux executable and verification build `60d5a9b`. Three isolated servers shared the same runner. The benchmark logged a completed trial after each full measurement, clean shutdown, and zero measured and post-measurement failures. The outer workflow later timed out because it inherited three repetitions per case and attempted extra trials. It did not reach the saved-world reopen stage for these worlds. [Original endurance job](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49020099524)

| Trial duration | Workload | Mean sampled MSPT | CPU % of one logical core |
| ---: | --- | ---: | ---: |
| 15 min | Five entity-query packs | 3.26 | 5.76 |
| 30 min | Ten mixed packs with region cycling | 8.12 | 30.44 |
| 60 min | Five mixed packs with region cycling | 3.73 | 12.63 |

The corrected runner requests one trial per workload before reopening a copy of its world. It replaces the benchmark's named spawn area in the copy because the saved world retains that area. The quick workflow uses one, two and three minutes. The driver checks that the spawn fixture is readable before starting the Script API workloads. It reports warm-up and measurement failures, pending callbacks, and failures between the final marker and stop. [Corrected hosted reopen workflow](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49026960552)

Shutdown is checked separately from in-world measurement. The shared runner is suitable for regression coverage. Use the Windows sequential matrix for performance comparisons.
