# Phase 5 results

**Minecraft engine speedup attributable to Optimizer: unverified. Active engine modules: 0.** Phase 5 measures stock BDS task execution and tests the public native boundary. The production plugin has no engine workers.

## Native chunk probe and topology

The separate C++ test plug-in read real loaded blocks using Endstone. On both platforms it verified 256 matching block IDs for stone, glass after mutation, and glass on restart. Serial classification and two asynchronous partitions plus the caller produced identical counts. In the hosted tests, capture cost was 48.12–110.90 µs, serial classification was 1.60–3.96 µs and transient dispatch plus join was 82.60–244.54 µs. The measured dispatch added cost to this small classification job. The copied inputs have no connection to the engine's internal preparation or commit stages. [Overhead](phase5-overhead.md)

The local Windows startup report identified 6 physical cores, 12 logical CPUs, one group and one NUMA node. The hosted Windows and Ubuntu runtimes each reported four eligible logical CPUs and two eligible physical cores. The maximum tested stock thread setting was 12 and the maximum verified affinity scope was 12 logical CPUs. Production Optimizer worker count remained zero. [Core scaling](phase5-core-scaling.md)

## Actual server thread measurements

The native all-worker chunk capture ran 25 seconds. It reached the sampled 1,400-chunk threshold at 5.00 seconds and peaked at 1,475 loaded chunks. Mean sampled MSPT was 1.817 and minimum sampled TPS was 20. Aggregated process CPU reached 5.22 logical equivalents over a sampled interval.

| Spark label | OS TID | CPU seconds in window |
| --- | ---: | ---: |
| Streaming Pool(3) | 33584 | 4.297 |
| Streaming Pool(4) | 31964 | 4.156 |
| Streaming Pool(0) | 33016 | 4.141 |
| Streaming Pool(1) | 14244 | 4.094 |
| Streaming Pool(2) | 13164 | 4.063 |
| MC_SERVER | 33248 | 1.313 |

These are stock BDS workers. Sleep frames and unresolved symbols are present in the stack exports. The recorded thread CPU deltas distinguish active work from profiler wall weights. They cannot resolve individual terrain, storage or serialization stages.

## Script API saturation

All 50 pack hashes matched the Phase 4 100-chicken query workload. The Phase 5 combined-profiler condition completed 104,496 queries in the measured marker windows with zero case failures. Mean sampled MSPT was 67.29, minimum sampled TPS was 6.15, and process CPU was 108.1% of one logical core. The 18-second window attributed 17.938 seconds of CPU to Spark's `MC_SERVER` thread, TID 32480. The next-largest thread, 24892, used 1.250 seconds and had no verified provider label. This directly identifies the server thread's high CPU use under this profiled workload.

All ten post-stop samples returned 20 TPS. The all-thread Spark export parsed. The Microsoft Script Profiler wrote an unreadable six-byte export in this condition, so no script-frame attribution is made from it. Routine smoke tests exported and imported valid Script Profiler captures on both operating systems. The Phase 5 unprofiled control used the same 50 pack hashes and completed 127,908 queries, with 46.26 sampled MSPT, 16.64 minimum TPS and 89.67% of one logical core. It returned to 20 TPS in the post-stop samples. The Phase 4 unprofiled result of 51.88 MSPT and 15.54 TPS supplies context. The windows had different durations and completed work, so these observations do not show an improvement from v0.5.0.

## Combined world and add-on scouting

The original mixed packs ran while the harness issued eight fresh region requests. Spawn commands prepared targets of 100, 250, and 500 chickens in the origin area. Counts come from the sampled world. The measurements were 18 seconds each. MS/TPS are sampled values.

| Active packs | Sampled entities | Completed cases | Failures | Mean MSPT | Minimum TPS | CPU % of one core | Peak loaded chunks |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 10 | 100 | 44,796 | 0 | 11.71 | 20.00 | 150.5 | 1,574 |
| 20 | 250 | 93,216 | 0 | 28.39 | 20.00 | 189.1 | 1,574 |
| 30 | 501 | 108,696 | 0 | 68.75 | 10.90 | 226.7 | 1,574 |

The ramp stopped at 30 packs after crossing the MSPT and TPS limits. The combined 50-pack and 1,000-entity condition was outside the supported scouting envelope on this host. Earlier failure to collect pack marks during a mixed ramp was traced to the harness submitting chunk requests and marks into the same console queue. The retried runs acknowledge pack markers before submitting the chunk requests.

The separate distributed-entity check used 500 explicitly prepared chickens across four regions. It completed 120 moving-center cases, returned 10,807 results, recorded checksum 4,110,988,253 and zero failures.

[Stability and shutdown](phase5-stability.md) · [Native access decision](../architecture/native-engine-access.md)
