# Phase 9 — Workload stress and saturation

The guarded ladder uses fresh authenticated headless instances with the native plugin installed. The combined fixture adds original mixed Script API packs and vanilla chickens, with actual entity counts read back from the server. The world workload requests fresh ticking regions and replaces them while running. A level uses three trials with 10 s of warm-up and up to 35 s of measurement, followed by 6 s of recovery sampling.

Each passing level required a sampled minimum of 18 TPS, mean sampled MSPT below 50, and clean shutdown in all three trials. The guard looks for three consecutive samples below 18 TPS or at least 50 MSPT, working set above 3 GiB, or less than 3 GiB free. Escalation stops on a failed level. These are per-fixture headless limits on the runner used. Client load and arbitrary behavior packs can have different costs.

## Combined run on hosted Ubuntu 24.04

The runner exposed two physical cores and four logical processors from an AMD EPYC 7763 host, with 15.6 GiB RAM. Each row used the same mixed-pack and fresh-region cycling scenario.

| Active packs | Requested / observed entities | Trial median of mean sampled MSPT | Minimum sampled TPS | Peak sampled RSS | Outcome |
| ---: | --- | ---: | ---: | ---: | --- |
| 5 | 50 / 50–51 | 4.36 | 20.00 | 779 MiB | Sustained |
| 10 | 100 / 100 | 8.38 | 20.00 | 838 MiB | Sustained |
| 20 | 250 / 250 | 25.44 | 20.00 | 948 MiB | Sustained |
| 50 | 500 / 501–502 | 101.95 | 7.26 | 1,239 MiB | Safety stop |

The 50-pack level crossed the guard in every repetition after about 4.0–4.2 seconds of measurement. Every process shut down gracefully. Once pack workloads stopped and report collection finished, the first recovery sample showed 20.00 TPS and 16.09–23.05 MSPT. The largest saved world database at this level was part of a 3.25 MB world directory. The exact time between stopping the last workload and stable recovery was unavailable.

An initial 50-pack attempt tripped a CSV bug while recording the guard, and a later rerun selected the wrong scenario after its first level. The corrected run verified the scenario identity and produced complete samples. [Corrected combined run and raw artifact](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49075859050) · [Initial attempt](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49073130917)

## Mixed packs and dense entities

The first fixed and scaled mixed-pack ladders passed all three trials through 50 packs. At 75 packs both reported script operation failures, so the drivers stopped escalating. At 50 packs, the median mean sampled MSPT was 7.07 for 200 work units distributed across the packs and 8.89 for 12 units assigned to every pack. These results include each pack's own Script API validation and describe the tested mixed workload. [Fixed workload](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49073126460) · [Scaled workload](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49073124297)

The guarded scaled rerun again passed at 50 packs (8.65 median sampled MSPT) and failed at 75 packs despite a sampled 20.00 TPS. Each 75-pack trial recorded 31,000 failures during measurement. The fixed-budget rerun captured the first errors from packs 66–75 as `ItemStack` native class registration failures, with 5,165–5,175 measurement failures per trial. Both sweeps stopped on the workload failures. [Scaled rerun](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49074937145) · [Fixed rerun and error artifact](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49074939684)

A targeted stock Endstone run with Optimizer unloaded sustained 60, 64 and 65 active mixed packs under the 200-unit shared budget. At 65 the trial median of mean sampled MSPT was 9.24 and all trials held 20.00 sampled TPS with zero workload failures. At 66 it reproduced the `ItemStack` registration error in the 66th pack, with 766 measured failures per trial while still sampling 20.00 TPS. This places the tested Script API workload boundary between 65 and 66 packs on that stack. [Stock Endstone boundary check](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49076941389)

One mixed pack sustained 50, 100, 250, 500 and 1,000 dense chickens with 20.00 minimum sampled TPS in all three trials at each level. Median mean sampled MSPT at those levels was 1.21, 1.70, 4.03, 10.26 and 25.18. Peak sampled RSS at 1,000 was approximately 692 MiB. The first 2,000-chicken attempt triggered the CSV issue when the safety marker appeared. The rerun confirmed 1,000–1,001 observed chickens at 20.00 minimum sampled TPS and 37.87 median mean sampled MSPT. All 2,000-chicken trials hit the safety limit. The sampled minimum reached 11.66 TPS and trial median mean sampled MSPT was 79.18 with 2,000–2,002 observed entities. [First dense workload](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49073128671) · [Guarded rerun](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49075337436)

The distributed chicken fixture sustained 1,000 requested entities with a moving query center, four seeded areas, 19.03 median mean sampled MSPT and a minimum 20.00 TPS. At 2,000, a safety stop was reached and the minimum sampled TPS fell to 15.36. [Distributed results](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49075863490)

The separate custom AI and obstacle fixture sustained 50, 100 and 250 original custom mobs with all three trials at 20.00 minimum sampled TPS. It confirmed the requested owned population in each trial. Median mean sampled MSPT was 1.39, 1.98 and 3.17. [Custom AI results](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49075865824)

A separate pure computation fixture sustained 100 active packs at 20.00 sampled TPS with 38.76 median mean sampled MSPT. The 150-pack attempt did not reach world readiness within the startup timeout. The run stopped there and produced no 150-pack tick measurement. These packs use the original integer computation workload rather than the mixed ItemStack fixture. [Computation ladder](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49075861336)

Run `tests/runtime_saturation.py RUNTIME PLUGIN OUTPUT LADDER` with the pinned runtime. `scaled` uses 12 units of work per pack per tick. `fixed` distributes a 200-unit budget over every active pack starting with five. `entity` increases vanilla chickens with one mixed pack. `distributed` uses a moving query center, `custom-ai` uses original mobs and obstacles, and `combined` increases pack and entity counts together. `item-boundary` isolates the same fixed-budget Script API workload on stock Endstone. Raw results retain process CPU, hot thread deltas, working set, script work, recovery, and region counts. Main-thread ownership is unavailable from external per-thread sample totals.
