# Phase 9 — Workload stress and saturation

The guarded ladder uses fresh authenticated headless instances with the native plugin installed. The combined fixture adds original mixed Script API packs and vanilla chickens, with actual entity counts read back from the server. The world workload requests fresh ticking regions and replaces them while running. A level uses three trials with 10 s of warm-up and up to 35 s of measurement, followed by 6 s of recovery sampling.

Each passing level required a sampled minimum of 18 TPS, mean sampled MSPT below 50, and clean shutdown in all three trials. The guard looks for three consecutive samples below 18 TPS or at least 50 MSPT, working set above 3 GiB, or less than 3 GiB free. Escalation stops on a failed level. These are per-fixture headless limits on the runner used. Client load and arbitrary behavior packs can have different costs.

## First combined run on hosted Ubuntu 24.04

| Active packs | Requested / observed entities | Trial median of mean sampled MSPT | Minimum sampled TPS | Peak sampled RSS |
| ---: | --- | ---: | ---: | ---: |
| 5 | 50 / 50 | 4.47 | 20.00 | 785 MiB |
| 10 | 100 / 100–101 | 7.07 | 20.00 | 836 MiB |
| 20 | 250 / 250–251 | 17.22 | 20.00 | 939 MiB |

The first 50-pack and 500-entity attempt exposed a CSV bug when the safety marker appeared. The prior successful levels are usable. The affected level requires a rerun with a stable sample schema. [First combined run](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49073130917)

Run `tests/runtime_saturation.py RUNTIME PLUGIN OUTPUT LADDER` with the pinned runtime. `scaled` uses 12 units of work per pack per tick. `fixed` distributes a 200-unit budget over every active pack starting with five. `entity` increases vanilla chickens with one mixed pack. `combined` increases pack and entity counts together. Raw results retain process CPU, hot thread deltas, working set, script work, recovery, and region counts. Main-thread ownership is unavailable from external per-thread sample totals.
