# Phase 5 core scaling

Reference Windows hardware was a Ryzen 5 7600X with 6 physical cores and 12 logical processors. Tests used BDS build 53624742 and Endstone 0.11.16 with stock Endstone, no Optimizer loaded, no connected clients, equivalent seeded worlds, and eight separated radius-two preload requests. Sampling interval was one second. Each row is a single scouting run.

## Stock BDS max-threads

The 20-second window starts after submitting the preload commands. The two-setting row had only 1,387 loaded chunks at the last sample. Treat its MSPT as an observation under incomplete work. Intervals report peak process CPU seconds divided by elapsed wall seconds for qualifying samples. This includes the entire BDS process. The thread columns are the three largest per-thread CPU deltas over the full measurement.

| max-threads | Last loaded chunks | Milestone | Mean MSPT | Mean CPU % of one core | Peak CPU equivalents | Top three thread CPU seconds |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| default | 1475 | - | 2.31 | 121.3 | 5.01 | 4.75, 4.67, 4.64 |
| 1 | 1475 | - | 1.45 | 93.9 | 1.12 | 17.98, 0.69, 0.08 |
| 2 | 1387 | - | 1.13 | 98.2 | 1.13 | 18.83, 0.69, 0.11 |
| 3 | 1475 | - | 1.89 | 119.1 | 2.34 | 10.84, 10.69, 1.97 |
| 4 | 1475 | - | 1.79 | 115.7 | 3.17 | 7.31, 7.20, 7.19 |
| 6 | 1475 | - | 1.55 | 117.2 | 4.97 | 4.67, 4.59, 4.58 |
| 8 | 1475 | - | 2.53 | 124.8 | 4.95 | 5.00, 4.84, 4.75 |
| 12 | 1475 | - | 2.43 | 125.9 | 4.91 | 5.05, 4.86, 4.84 |
| 0 | 1475 | - | 1.77 | 113.5 | 5.19 | 4.41, 4.27, 4.22 |

The omitted default used about 1.21 logical CPU equivalents on average and peaked around five. Setting one or two did not cap the whole process to the same number of threads. At setting three, the two leading threads accumulated 10.84 and 10.69 seconds over a 20-second window. The default's three leading threads accumulated 4.75, 4.67 and 4.64 seconds. This is evidence of existing engine execution. [BDS threading](../research/bedrock-threading.md)

## Windows process affinity

These 30-second tests leave `max-threads` at the stock default and apply an explicit process mask after startup. The 1, 2, 3, 4 and 6 cases use one logical processor from each selected physical core. The 8 case enables both SMT siblings on four physical cores, and 12 enables all six pairs. The three-core case used 0, 2 and 4. Every row sampled 1,475 loaded chunks by the end.

| Logical processors allowed | Last loaded chunks | First sample ≥1,400 chunks (s) | Mean MSPT | Mean CPU % of one core | Peak CPU equivalents | Top three thread CPU seconds |
| ---: | ---: | ---: | ---: | ---: | ---: | --- |
| 1 | 1475 | 22.07 | 1.29 | 65.9 | 0.95 | 4.12, 3.80, 3.73 |
| 2 | 1475 | 11.03 | 1.87 | 65.2 | 1.92 | 4.50, 4.41, 3.61 |
| 3 | 1475 | 8.02 | 2.26 | 68.4 | 2.90 | 4.27, 3.88, 3.77 |
| 4 | 1475 | 6.04 | 1.73 | 71.5 | 3.87 | 4.34, 4.16, 3.94 |
| 6 | 1475 | 5.04 | 1.64 | 71.2 | 4.73 | 4.08, 4.02, 3.97 |
| 8 | 1475 | 6.03 | 1.92 | 84.9 | 5.02 | 4.84, 4.81, 4.78 |
| 12 | 1475 | 5.00 | 1.62 | 74.6 | 5.01 | 4.23, 4.23, 4.23 |

BDS reached the 1,400-chunk milestone at about 22.07 seconds with one core and 8.02 with three cores in this exploratory comparison. The peak in the three-core case was 2.90 logical CPU equivalents. Reaching 1,400 records a sampled readiness threshold. It does not verify full chunk equivalence, timing within the one-second sample, or an Optimizer speedup. The eight-logical case used fewer physical cores than the six-logical case. No automatic affinity or new worker setting is applied in the plugin.

Two follow-ups per condition in alternating one/three/three/one order reproduced the stock affinity observation. One core reached the threshold at 21.04 and 21.08 seconds. Three physical cores reached it at 8.03 and 7.06 seconds. All four runs sampled 1,475 loaded chunks. They used 15 seconds of warm-up before submitting chunk work and 45 seconds of measurement. The extended stability workload was active on the host during these follow-ups.

The saved-world reload reached the same milestone at 5.06 seconds and sampled 1,475 loaded chunks. A fresh run with all 12 logical CPUs reached it at 5.00 seconds. The comparison uses Headless BDS chunk readiness with a copied database and limited sampling. Loading serialized data, retaining a working set, and initial generation are not individually timed.

To reproduce a three-physical-core scout on the reference topology, run `python benchmarks/tools/run.py --runtime runs/provision-verified --scenario world-chunk-ramp --variants B --cpu-affinity 0 2 4 --repeats 1 --warmup 3 --duration 30 --interval 1 --out runs/phase5-affinity-3`. Check the machine's sibling topology before reusing those IDs.
