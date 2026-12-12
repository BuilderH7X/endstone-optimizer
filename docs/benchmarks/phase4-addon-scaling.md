# Phase 4 pack scaling

These Windows scouting trials used three seconds of warm-up and eight seconds of telemetry in fresh isolated worlds. Other stability runs were active on the host. Bounded console batches reduce marker skew. The counters span each pack's start-to-end marks and include some work outside the telemetry window.

- **Fixed total** divides 60 dimension cases per tick across active packs.
- **Fixed per pack** assigns each pack 60 dimension cases per tick.
- **Portfolio** rotates six API-specific workloads, a combined mixed pack, and a custom mob AI pack at weights four through six.

| Model | Active/installed | Calls | Results | Failures | Mean MSPT | CPU % of one core | Peak RSS MiB | Min TPS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| fixed | 1/1 | 9,780 | 9,780 | 0 | 1.36 | 3.3 | 532 | 20 |
| fixed | 5/5 | 10,008 | 10,008 | 0 | 1.35 | 3.5 | 568 | 20 |
| fixed | 10/10 | 10,398 | 10,398 | 0 | 2.20 | 9.0 | 617 | 20 |
| fixed | 20/20 | 11,190 | 11,190 | 0 | 2.83 | 10.0 | 711 | 20 |
| fixed | 30/30 | 11,884 | 11,884 | 0 | 3.85 | 7.0 | 807 | 20 |
| fixed | 50/50 | 13,432 | 13,432 | 0 | 8.45 | 20.9 | 1,009 | 20 |
| scaled | 1/1 | 9,720 | 9,720 | 0 | 1.29 | 3.7 | 532 | 20 |
| scaled | 5/5 | 50,100 | 50,100 | 0 | 3.70 | 10.2 | 596 | 20 |
| scaled | 10/10 | 103,680 | 103,680 | 0 | 5.87 | 7.8 | 683 | 20 |
| scaled | 20/20 | 225,480 | 225,480 | 0 | 16.78 | 30.5 | 864 | 20 |
| scaled | 30/30 | 358,620 | 358,620 | 0 | 17.25 | 32.4 | 1,061 | 20 |
| scaled | 50/50 | 682,920 | 682,920 | 0 | 29.84 | 58.2 | 1,517 | 20 |
| portfolio | 1/1 | 978 | 978 | 0 | 2.25 | 3.3 | 613 | 20 |
| portfolio | 5/5 | 4,346 | 4,346 | 0 | 3.76 | 0.6 | 649 | 20 |
| portfolio | 10/10 | 8,885 | 8,015 | 0 | 4.47 | 10.7 | 693 | 20 |
| portfolio | 20/20 | 19,049 | 16,976 | 0 | 6.17 | 25.8 | 789 | 20 |
| portfolio | 30/30 | 30,131 | 27,115 | 0 | 11.14 | 31.6 | 888 | 20 |
| portfolio | 50/50 | 56,506 | 49,740 | 0 | 17.42 | 33.8 | 1,099 | 20 |

At 50 portfolio packs there were 55 sampled overworld entities, 30 pack-maintained custom mobs and 37 pending callbacks across the individual end markers. The first mixed pack checksum was 603,285,374. The fifth pack's property workload checksum was 37,797,520. Each local trial records every pack hash and workload checksum.

A separate fixed-work series ran `--scenario script-dimension --weight 60 --fixed-work --work-ticks 120`. Each of the six sizes produced exactly 7,200 completed cases, zero failures, and zero pending callbacks. The 50-pack result reproduced with bounded marker batches.

## Dimension ramp and post-load sampling

These sequential scouts used 16 measured seconds at 60 cases per callback per pack. The 64-case run used a 20-second measurement window and bounded command batches. Each run sampled 12 seconds after stopping load. The watchdog remained enabled.

| Active packs | Results | Load mean MSPT | Load min TPS | After mean MSPT | After min TPS |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 10 | 200,100 | 6.72 | 20 | 0.96 | 20 |
| 20 | 417,300 | 13.25 | 20 | 1.88 | 20 |
| 30 | 683,820 | 20.68 | 20 | 3.07 | 20 |
| 50 | 1,250,040 | 36.37 | 20 | 3.39 | 20 |
| 50 at weight 64 | 1,498,432 | 36.73 | 20 | 3.41 | 20 |

At weight 64, CPU was 74.1% of one logical core and peak sampled RSS was 1,540 MiB. The dimension ramp maintained sampled TPS during load and observed lower sampled MSPT after stopping work. The optional 75/100 pack counts were outside the tested cap.

## Entity-query saturation and TPS recovery

Each pack issued six cases per callback against a fixed population of 100 chickens. There were 20 seconds of telemetry under load and six post-stop samples over 12 seconds. The 50-pack follow-up used the Windows CI build of the same Phase 4 code after the local checkout moved. Smaller runs used the locally built DLL. These are sequential observational loads.

| Active packs | Completed queries | Load mean MSPT | Load minimum TPS | Post-stop mean MSPT | Post-stop minimum TPS |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 5 | 12,210 | 8.08 | 20 | 3.01 | 20 |
| 10 | 24,834 | 11.04 | 20 | 2.77 | 20 |
| 20 | 51,114 | 22.74 | 20 | 4.09 | 20 |
| 30 | 79,128 | 31.49 | 20 | 5.66 | 20 |
| 50 | 131,772 | 51.88 | 15.54 | 6.91 | 20 |

The 50-pack condition consumed 98.0% of one logical core. All six samples after the stop markers and report completion showed 20 TPS. The sampling does not resolve exactly when TPS first recovered. The ramp stopped after reaching the saturation band. The 75 and 100 MSPT targets remain untested.

To reproduce the 50-pack entity load, use `--scenario script-entity --entities 100 --packs 50 --weight 6 --variants D --repeats 1 --warmup 5 --duration 20 --interval 2 --recovery-seconds 12` on an isolated pinned runtime.
