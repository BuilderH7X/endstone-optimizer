# Phase 10 benchmark results

The runtime target is Endstone 0.11.17, BDS 1.26.70.3 and stable Script API 2.11.0. Each playerless trial used an isolated seeded world. Online authentication and the allowlist remained enabled. See the [binary identities and build numbers](../compatibility.md).

## Native report export

Five alternating pairs on hosted Ubuntu 24.04 exported 36,000 rows. Median peak RSS declined from 76.83 MiB in Phase 9 to 73.81 MiB. Requested allocation bytes declined from 151,151,424 to 144,860,016, with equivalent report contents after normalizing timing fields. This measures the Optimizer report exporter. [Method, allocation counts and tests](../phase10.md#report-export)

## Windows runtime operating modes

Windows 11 build 26300 and Ryzen 5 7600X with six physical cores, twelve logical processors and 31.1 GiB RAM. Each mode ran three separate seeded ten-pack trials with 10 seconds of warm-up, 45 seconds of measurement and one-second sampling. The second trial block reversed the mode order. Each recorded a clean stop and zero measurement errors. Endstone modes held a sampled minimum of 20 TPS. Bare BDS supplied process metrics and script counters without Endstone TPS or MSPT readings.

| Mode | Mean sampled MSPT, median (range) | CPU as % of one logical core, median (range) | Mean working set, median (range) |
| --- | ---: | ---: | ---: |
| Bare BDS | Unavailable | 9.72 (9.72–13.06) | 535.8 MiB (531.6–537.7) |
| Stock Endstone | 4.897 (4.668–5.229) | 9.13 (8.16–9.55) | 586.1 MiB (584.0–587.8) |
| Installed, telemetry disabled | 5.349 (4.842–6.028) | 11.11 (8.82–12.36) | 587.8 MiB (585.6–588.5) |
| Monitoring without recording | 5.275 (5.211–5.393) | 10.80 (8.33–13.12) | 586.2 MiB (443.3–586.5) |
| v1.0.0 recording | 4.679 (4.654–4.943) | 11.63 (11.49–14.72) | 585.7 MiB (585.4–587.4) |
| v1.0.0 recording, incidents, entity scans and adaptive control | 4.812 (4.774–4.934) | 8.78 (7.40–11.53) | 588.2 MiB (586.4–588.4) |
| v0.9.0 recording | 4.820 (4.708–5.119) | 8.47 (6.28–9.97) | 587.1 MiB (586.4–589.5) |

Every trial completed 109,512 to 109,692 workload operations. The median of per-trial mean Optimizer callback times was 31.9 µs in v0.9.0 recording and 31.0 µs in v1.0.0 recording. With incidents, entity scans and adaptive control it was 36.6 µs. Several MSPT ranges overlap and one monitoring-only working-set trial dropped well below the others. These data do not establish a whole-server memory or gameplay gain from installing the plugin.

## Advisor request cost

On a separate hosted Windows Server 2022 runner (AMD EPYC 9V74, two visible physical cores and four logical processors), three alternating pairs ran the same ten mixed packs with a 65-second warm-up and a 45-second window. The advisor mode requested an analysis every ten seconds. All 12 requests returned the observed state. Each trial held a sampled minimum of 20 TPS and ran without measured workload errors.

Normal recording measured 3.430 median mean MSPT (3.405–3.450). Recording with four advice requests measured 3.458 (3.379–3.548). The ranges overlap and completed work was within approximately 0.14% across all six trials. The hosted process CPU readings were too close to zero for a meaningful CPU cost comparison. [Advisor comparison artifacts](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49116962107)

## Reviewed add-on source

The Windows reference repeated the stock Endstone fixture with two versions of the original add-on. Each pair executed the same work and checked the same output. At fifty packs, three alternating pairs each completed 448,000 dimension operations with checksum `440111104` per pack and zero workload failures. Reusing a validated reference reduced median mean MSPT from 11.654 (11.323–12.000) to 7.813 (7.273–8.270), about 33% for this fixture. Phase 9 found about 11.5% on an earlier run. The direction repeated at fifty packs, while the magnitude varied. The one-pack scouting pair favored repeated lookup. [Original methods and scope](phase9-runtime-migration.md#reproduced-source-optimization)

The immutable serialization fixture completed three alternating pairs. Every trial made 6,720 calls, checked 7,795,200 serialized characters with checksum 4239093248, and held 20 sampled TPS with zero measured failures. Reusing the serialized representation of the deeply frozen record reduced median mean MSPT from 11.313 (10.584–12.056) to 8.966 (8.861–9.071), about 20.7%. The owning add-on must establish whether its input and serialization options remain unchanged. [Original fixture](phase9-runtime-migration.md#immutable-serialization-fixture)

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

The scaled mixed-pack ladder sustained 50 packs at median 8.919 MSPT and minimum sampled 20 TPS. The fixed-total-work ladder sustained 50 packs at 5.268 MSPT. In both ladders the 75-pack level logged the Script API registration error first reproduced at pack 66, and the tests stopped escalation. [Scaled workload](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49114358415) · [Fixed-total-work workload](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49116100158)

A dedicated entity fixture sustained 1,000 seeded entities at 31.757–34.071 mean sampled MSPT across the three trials. The 2,000-entity level triggered the guard and reached 13.19 minimum sampled TPS. An independent obstacle course with 250 original custom mobs sustained 20 TPS at 4.515 median mean MSPT with zero measured workload errors. These headless fixtures exercised stock BDS entity behavior. [Dense entity ladder](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49114367269) · [Custom AI workload](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49116100172)

At 100 computation-only packs, all three trials sustained 20 TPS with 23.924 median mean MSPT. The 150-pack fixture did not reach the server-ready marker within its 120-second readiness window. The ladder ended at that setup failure. The distributed entity fixture sustained 1,000 entities at 23.336 median mean MSPT. At 2,000 entities, its guard stopped the trial and the minimum sampled TPS was 17.03. [Computation workload](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49114364339) · [Distributed entity workload](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49116100338)

## Endurance and saved-world reopening

The native candidate ran on Ubuntu 24.04 with BDS build 53798479 and Endstone 0.11.17. The 15-, 30- and 60-minute fixtures shared a hosted runner. The two- and four-hour fixtures ran separately. Every run had zero warm-up, measured and post-measurement errors, shut down cleanly and reopened a copy of its saved world. Each reopened world completed at least 3,612 additional scripted operations. [15/30/60-minute runs](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49113925566) · [Two-hour run](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49113928607) · [Four-hour run](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49113931293)

| Duration | Fixture | Completed operations | Mean sampled MSPT | Minimum sampled TPS | Peak sampled RSS |
| --- | --- | ---: | ---: | ---: | ---: |
| 15 min | Entity queries | 540,150 | 3.813 | 20.00 | 682 MiB |
| 30 min | Mixed scripts, 60 region waves | 4,321,200 | 7.124 | 20.00 | 1302 MiB |
| 60 min | Mixed scripts, 60 region waves | 2,880,165 | 2.962 | 20.00 | 1084 MiB |
| 2 h | Mixed scripts, 120 region waves | 5,760,205 | 2.382 | 20.00 | 1436 MiB |
| 4 h | Mixed scripts, 240 region waves | 11,520,000 | 3.132 | 20.00 | 2057 MiB |

Peak RSS reflects each complete Bedrock process under its own workload and residency conditions. Mixed cases recorded callbacks still in flight at the measurement boundary. The authenticated test covers one Windows client. [Client verification](../multiplayer-verification.md)

## Stock workers and pack format follow-up

The Windows reference finished 24 stock Bedrock worker trials. Each worker cap had three trials and each reached 1,400 loaded chunks at 20 sampled TPS. The median time was 18.02 seconds for one worker and 5.01 seconds for automatic workers. Six, eight and twelve workers each had a 5.03-second median. These are Bedrock settings on the six-physical-core, twelve-logical-processor host. Optimizer engine worker count is zero. [Earlier worker trials](phase9-core-scaling.md)

Three alternating pairs then compared five small loose packs with their copies converted by the official Windows tool. Every trial completed 540 calls per pack with matching checksum 292140, 20 sampled TPS and zero measured failures. Median readiness was 6.110 seconds for loose and 6.220 for archived, with overlapping ranges. The archive result provides no evidence of a startup speedup for these fixtures. [Converter scope](../pack-optimization.md)

## Reproduction

Run on a disposable, downloaded runtime with the verified binary identity and follow the [benchmark methodology](methodology.md). The headless stress suite is available in the Linux workflow or through `tests/runtime_saturation.py`. Use the matrix's overhead group with both the current and previous plugin paths for the seven operating modes. Its advisor group compares normal recording and explicit advice requests, with enough warm-up for the advisor's observation window. The matrix also has worker-cap, dimension reference, immutable serialization, loose-versus-archived pack, and request-driven advisor comparisons. Run these sequentially on a quiet reference host for comparable timings. [Benchmark scripts](../../benchmarks/tools)
