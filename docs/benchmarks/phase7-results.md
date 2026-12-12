# Phase 7 results

**Verified outcome for the ordinary plugin:** lower temporary memory use in the native report exporter. Runtime gameplay, networking and engine worker counts are unchanged. The release uses stock Endstone 0.11.16. [36,000-row comparison](phase7-memory.md)

## Windows heavy add-on regression

Windows x64 Ryzen 5 7600X, six physical cores and twelve logical processors. The test used BDS build 53624742, stock Endstone, Script API 2.11.0, the original entity-query packs and a 25-chicken sweep. All 50 pack hashes match Phase 6. Isolated worlds started from the same seed and configuration. Warm-up was five seconds. Host timing, TPS and MSPT are sampled. The DLL in these local trials came from the report-export candidate workflow. Subsequent tested source changes cover experiment code, workflow and documentation.

| Active packs | Completed queries | Mean sampled MSPT | Minimum TPS | CPU % of one logical core | Peak RSS MiB | Peak private commit MiB |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 5 | 11,010 | 3.68 | 20.00 | 9.3 | 647.6 | 911.1 |
| 10 | 22,422 | 6.96 | 20.00 | 9.6 | 692.6 | 956.1 |
| 20 | 46,332 | 13.21 | 20.00 | 26.8 | 785.0 | 1,051.8 |
| 30 | 72,042 | 19.41 | 20.00 | 33.9 | 881.7 | 1,150.1 |
| 50 | 128,016 | 34.08 | 20.00 | 61.9 | 1,086.2 | 1,358.3 |

One 18-second throughput run per load point. Zero workload failures and 20 TPS throughout the three-second recovery sample. The 50-pack run overlapped the start of endurance instances, so treat it as a load regression. Operation totals come from pack markers and may extend outside the periodic telemetry window. These points do not establish a speedup over Phase 6.

## Fixed work comparison with 25 chickens

Three alternating v0.6/v0.7 pairs completed 27,000 queries per trial, with 540 per pack, zero failures and the same per-pack checksum `3797820`. The runner checked all 50 pack hashes and captured workload counts. No other server on the host was under benchmark during these pairs. Each query workload lasted about 4.6 seconds. The three pairs offer parity and a regression check. The 60-second warm-up and 120-second timing target was outside this short fixed-work witness.

| Metric | v0.6 median (range) | v0.7 median (range) |
| --- | ---: | ---: |
| Work time (s) | 4.554 (4.548–4.624) | 4.573 (4.571–4.618) |
| Mean sampled MSPT | 23.778 (22.970–24.116) | 23.688 (17.684–26.320) |
| CPU % of one logical core | 44.66 (35.48–48.37) | 48.18 (34.51–48.54) |
| Mean working set (MiB) | 1,085.0 (97.6–1,088.5) | 1,088.3 (1,088.2–1,089.2) |
| Median trial mean of telemetry callback (µs) | 25.5 | 37.1 |

One baseline trial had a low sampled working set while private commit was comparable to the other trials. Peak sampled private commit was 1,357.6–1,362.2 MiB before and 1,359.8–1,361.5 MiB after. This is consistent with differing page residency. The short trials did not show lower whole-server memory, lower total CPU, or faster gameplay. Callback timings characterize the existing sampled path with engine modules inactive in both releases. The export happens after the measured gameplay window. Prior profiler overhead is reported separately. [Spark and Script Profiler overhead](phase4-overhead.md)

## Original 100-chicken reference

A separate Windows run set `--entities 100` explicitly. Three alternating v0.6/v0.7 fixed-work pairs used 50 original packs and completed 27,000 queries per trial with zero failures. All pack hashes matched Phase 6. Each pack completed 540 queries with the expected 100-chicken checksum `14753070`.

| Metric | v0.6 median (range) | v0.7 median (range) |
| --- | ---: | ---: |
| Work time (s) | 4.992 (4.911–5.461) | 4.901 (4.848–5.245) |
| Mean sampled MSPT | 49.272 (49.040–57.345) | 48.962 (48.490–53.160) |
| CPU % of one logical core | 81.39 (77.96–82.12) | 79.39 (75.75–84.31) |
| Mean working set (MiB) | 1,205.3 (1,204.6–1,207.2) | 1,205.6 (1,197.0–1,206.3) |

All observed ranges overlap. The result supports add-on parity at this load. No gameplay speed or whole-server memory improvement was demonstrated.

The v0.7 100-chicken throughput sweep used the same short 18-second protocol and finished every point with zero failures. The 50-pack saturation point recovered to 20 TPS once the workload stopped.

| Active packs | Completed queries | Mean sampled MSPT | Minimum TPS | CPU % of one logical core | Peak RSS MiB | Peak private commit MiB |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 5 | 11,040 | 9.47 | 20.00 | 21.7 | 759.2 | 909.6 |
| 10 | 22,452 | 16.63 | 20.00 | 28.9 | 806.6 | 958.4 |
| 20 | 46,512 | 28.82 | 20.00 | 53.9 | 904.3 | 1,056.9 |
| 30 | 72,276 | 38.50 | 20.00 | 76.7 | 999.9 | 1,154.6 |
| 50 | 88,788 | 73.32 | 12.31 | 92.4 | 1,205.2 | 1,365.3 |

## Mixed behavior pack regression

One 18-second run per release exercised eight identical original packs for mixed operations, dimension resolution, entity and block queries, dynamic properties, item operations, delayed callbacks and custom entity AI. Both trials closed cleanly and had zero recorded failures. The v0.6 and v0.7 runs completed 13,337 and 13,341 result-producing operations respectively. The custom entity pack recorded five live custom mobs at the start and end of both trials. The headless fixture observes presence and workload completion. It cannot assess AI decision parity or client display. These tests overlapped the endurance run and the operation counts differ. Use the result for regression coverage.

## Isolated Endstone loader patch

The reviewable patch reserves the returned pointer vector in `EndstoneLevel::getActors()` using the total sizes of the BDS user and entity containers, capped at 4,096 pointers. The loader still filters every entry as before. It never takes ownership of an actor. On this x64 fixture the cap bounds speculative reserve to 32 KiB. Larger results continue through normal growth. This patch is separate from the earlier chunk-event patch and has a distinct runtime version, `0.11.16+eo.actorreserve`. [Loader patch](../research/patches/endstone-0.11.16-actor-vector-reserve.patch) · [Pinned scan](https://github.com/EndstoneMC/endstone/blob/v0.11.16/src/endstone/core/level/level.cpp)

The hosted Linux build ran with the exact BDS 53624744 executable. All measured batches completed 200 scans and 20,000 actor visits. The repeated SDK result had matching pointer order and actor count. The measured stock vector held 128 slots for 100 actors and the reserved vector held 100. The source removes growth reallocations within the capped hint. The fixture measures result capacity, which excludes other loader or BDS allocations.

In the first comparison, the official wheel took 716.01, 420.36 and 442.28 µs per 200 scans at the three trial medians. The rebuilt patched wheel took 473.21, 361.05 and 336.65 µs. Both used the same runner, five batches per fresh server and alternating order. This first comparison includes wheel build differences and characterizes synchronous lookup work. It makes no claim about any gameplay tick. [Official-wheel comparison](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49001456755)

The follow-up rebuilt the patched and unpatched sources with the same wheel recipe on one hosted runner. The unpatched wheel used the distinct version `0.11.16+eo.actorcontrol`. All six server starts delivered the same scan counts and stable order within the command. The vector result used 128 slots in every control scan and 100 in every candidate scan.

| Pair | Unpatched median µs per 200 (range) | Patched median µs per 200 (range) |
| ---: | ---: | ---: |
| 1 | 396.05 (389.97–424.93) | 335.86 (334.17–343.77) |
| 2 | 645.61 (640.98–646.64) | 602.94 (339.78–610.42) |
| 3 | 458.96 (452.20–488.05) | 610.11 (358.65–618.37) |

Two pairs improved and one regressed. The follow-up confirms a smaller vector in this fixture and provides no repeatable timing gain. These results cover the native SDK lookup on the owner thread. Gameplay TPS, Script API performance and server memory gains are unverified for the loader patch. [Matched-build comparison](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49003711948)

To reproduce, use the [development-runtime workflow](../../.github/workflows/endstone-development.yml) and apply only the actor-vector patch to upstream commit `23cb5758bdc070888cb89ecd1541ef25c4305b5c`. The experiment installs its wheels in isolated environments. Roll back by reverting to the official Endstone 0.11.16 wheel and restarting. Development wheels are excluded from both standard plugin packages.

## Engine, network and multicore scope

Stock Endstone already batches and sends asynchronously where supported and reuses compression contexts. The offline DEFLATE improvement compared two codecs; the pinned loader already uses the faster encoder in that comparison. Phase 7 keeps codec quality, packet state and algorithm choice under the loader. Connected-player data remains unavailable. No verified serial operation was eligible for a production worker. The last fixed-work core matrix remains the relevant Script API bound. [Compression and networking](phase7-network.md) · [Phase 6 core scaling](phase6-core-scaling.md)

## Reproduce

Use the [phase 7 component workflow](../../.github/workflows/phase7-evidence.yml) for direct export, byte parity, sanitizer and compression runs. For the Windows fixed-work witness, run the existing driver with both builds, the pinned provisioned runtime, a new output path, and `--scenario script-entity --variants C D --packs 50 --repeats 3 --work-ticks 90 --warmup 5 --duration 18 --interval 1 --extended`. Pass the published v0.6 binary as `--baseline-plugin`. Add `--entities 100` for the original reference. For the ramp, use variant D without the fixed-work argument, one repeat per pack count and `--recovery-seconds 3`.
