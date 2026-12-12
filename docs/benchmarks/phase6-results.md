# Phase 6 results

## Stock Script API ramp

The original 100-chicken entity scenario used unmodified Phase 4/5 packs. The reference Windows host used BDS build 53624742, Endstone 0.11.16, fresh worlds with the same seed, a 5-second warm-up, an 18-second measured interval and an empty player allowlist. Headless results are sampled. Per-pack marker windows can include some work outside the telemetry interval. All 50 pack hashes matched the Phase 5 reference.

| Packs | Completed queries | Failures | Mean sampled MSPT | Minimum TPS | CPU % of one logical core | Peak RSS MiB | Post-stop minimum TPS |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 5 | 11,022 | 0 | 6.90 | 20.00 | 12.5 | 651.8 | 20.00 |
| 10 | 22,440 | 0 | 10.85 | 20.00 | 24.7 | 694.3 | 20.00 |
| 20 | 46,464 | 0 | 23.10 | 20.00 | 51.8 | 790.9 | 20.00 |
| 30 | 72,132 | 0 | 29.09 | 20.00 | 59.3 | 888.3 | 20.00 |
| 50 | 126,546 | 0 | 47.48 | 17.53 | 94.0 | 1,092.8 | 20.00 |

These single-run points probe load and recovery. The 50-pack result is close to the previous stock v0.5 trial and differs in both completed work and timing. The comparison establishes no speedup attributable to Optimizer.

## Matched fixed work

Each of the 50 packs ran 60 callbacks at six queries per callback. Both releases completed exactly 18,000 queries, with no failures or pending callbacks. All 50 checksums matched. Each was 6,562,980 in both conditions. The first pack SHA-256 was `ceaf8ee37d5ee925a2246fb3ae31a898dc86929ce8a1eb2a4e04d1822e651f46` and the last was `40e4340540216c1a0c4a7fdb35259f3aa208ab6d47c1ce0e857a9be14fefd5ab`.

| Build | Cases | Time in measured window | Mean MSPT | Minimum TPS | CPU % of one core |
| --- | ---: | ---: | ---: | ---: | ---: |
| Published v0.5 | 18,000 | 3.058 s | 29.27 | 20.00 | 51.6 |
| v0.6 CI candidate | 18,000 | 3.039 s | 30.75 | 20.00 | 47.3 |

This single short pair establishes behavioral parity. Two-second status sampling is too coarse to claim a timing delta.

## Bounded profiler captures

The native E capture sampled all threads at 50 packs. It completed 91,974 query cases with no failures, 42.22 MSPT and a 19.66 TPS floor. Spark identified TID 28260 as `MC_SERVER`. It used 9.563 CPU seconds over 12 seconds. The next thread used 0.594 seconds without a verified provider label. These CPU deltas describe the profiled stock path.

The 20-pack Microsoft capture was valid JSON, but exceeded the conservative importer limit with 3,109,111 samples. The previous Phase 5 saturated export contained only `(null)`. An eight-second trial with five packs, 25 chickens and two cases per callback produced a successfully parsed 47,078-sample capture. The dimension and entity binding labels are present. Treat those labels and weights as observations in that lighter workload.

## Native boundary

The pinned chunk lifecycle event path supplies load and discard notifications after the engine makes the state transition. It does not grant access to preparing chunk content or publishing packets. The separately built Ubuntu wheel removes one explicit allocation of Endstone's temporary adapter for each of the two event types. The same fixture verified coordinate, owner-thread delivery, load followed by discard, mutation and persisted glass on both wheels.

| Same-job Ubuntu start | Stock load / unload | Patched load / unload |
| --- | --- | --- |
| 1 | 787.6 / 97.9 ms | 883.0 / 97.6 ms |
| 2 | 797.2 / 133.7 ms | 731.3 / 99.2 ms |

These are command-to-event intervals, including console scheduling and engine work. They are wider than the targeted allocation and show no reproducible gain. The development wheel is outside the release packages.

### Repeated runtime comparison

On hosted Ubuntu, stock and patched runtimes ran three sequential pairs with alternating order. Every run used a fresh world with the same seed, eight identical preload requests, a 60-second warm-up, a 120-second measurement window and one-second status sampling. All six peaked at 1,475 loaded chunks and shut down cleanly.

| Pair | Runtime | First sample with ≥1,400 chunks (s) | Mean sampled MSPT | Minimum TPS | CPU % of one core | Peak RSS MiB |
| ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 1 | stock | 7.027 | 1.649 | 20.00 | 21.36 | 891.9 |
| 1 | development | 7.023 | 1.846 | 20.00 | 22.17 | 869.7 |
| 2 | development | 7.033 | 1.754 | 20.00 | 22.11 | 882.8 |
| 2 | stock | 7.021 | 1.650 | 20.00 | 21.48 | 874.8 |
| 3 | stock | 7.025 | 1.665 | 20.00 | 21.43 | 886.6 |
| 3 | development | 7.026 | 1.721 | 20.00 | 21.40 | 878.3 |

Median readiness was 7.025 seconds stock and 7.026 seconds patched, within one sampling interval. Median sampled MSPT was 1.650 stock and 1.754 patched. The paired runs provide no evidence of an end-to-end speedup. The one-allocation source change is smaller than this benchmark can isolate. [Six-trial comparison](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/48995410800) [Paired runtime experiment](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/48993554414) · [Native integration and patch](../research/native-runtime-integration.md)
