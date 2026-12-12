# Phase 5 stability

Test instances use isolated seeded, authenticated BDS with the watchdog enabled and with zero connected players. Region cycle scenarios replace a bounded set of ticking areas at fixed intervals to submit fresh disjoint chunk work throughout the measurement. The mixed and extended variants also run the original Script API mixed pack. Logs retain completed workloads, requested region waves and clean shutdown. Platform smoke verifies block persistence after restart.

The Windows CI candidate with DLL SHA-256 `52681ebe0200bdc17e9a132c9d29a44f29661027011eab83f02d48421c627f24` completed all three requested durations. The instances overlapped on the same host. The local checks used the candidate code, with exact-release smoke run separately on both platforms.

| Measured minutes | Region waves | Active packs | Completed script cases | Failures | Mean MSPT | Minimum TPS | CPU % of one core | Peak RSS MiB | Peak sampled chunks |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 15 | 30 | 0 | 0 | 0 | 1.44 | 20.00 | 23.1 | 687.4 | 231 |
| 30 | 60 | 10 | 4,320,648 | 0 | 10.78 | 20.00 | 40.9 | 1,146.7 | 330 |
| 60 | 60 | 5 | 2,880,270 | 0 | 3.85 | 20.00 | 13.2 | 819.7 | 236 |

Every run shut down cleanly. Each saved world was copied and reopened under the pinned runtime. The 30- and 60-minute reopens completed 30,384 and 14,796 pack cases respectively with zero failures. The 15-minute chunk-only world reopened without a scripted workload. Connected-player verification remains outstanding.

The benchmark driver records sampled TPS and MSPT, process CPU and memory, observable chunk counts, script counters and per-thread CPU totals. It cannot independently determine a leak or characterize every race inside proprietary engine code. Production Phase 5 has no engine worker queue, so its telemetry does not report missed or invalidated engine jobs.
