# Phase 1 benchmark evidence

Windows 11 build 26300, Ryzen 5 7600X (6 cores, 12 logical processors), 31.1 GiB RAM, clang-cl 21.1.8. Tests used isolated, authenticated servers, no connected clients, seed 4310926, simulation distance 4 and view distance 10. Bedrock 1.26.65.1 build 53624742 ran as vanilla and under Endstone 0.11.16. The exact executable identity is in the [compatibility record](../compatibility.md).

## Idle baseline

Three independent runs per variant with alternating order, 12-second warm-up and 25-second measurement. Each cell shows the median of per-trial values and the observed range. MSPT is the mean of each trial's sampled points. CPU is a percentage of one logical core. RSS is the mean working set per trial.

| Variant | Sampled MSPT | Sampled TPS | CPU % | RSS MiB |
| --- | ---: | ---: | ---: | ---: |
| A · Vanilla Bedrock | unavailable | unavailable | 0.875 (0.625–1.375) | 323.0 (322.2–323.0) |
| B · Endstone | 0.397 (0.397–0.416) | 20.0 | 0.937 (0.687–1.625) | 495.0 (494.2–495.6) |
| C · Endstone + Optimizer | 0.401 (0.374–0.407) | 20.0 | 1.687 (1.625–2.062) | 495.9 (334.3–497.5) |

Endstone and the monitoring configuration both sampled 20 TPS throughout the idle series. The idle DLL SHA-256 was `0a6c952fa361d134c72eb8384a739a9f853ef8c8e3c4e6ae9cae420a4ef50d7b`. The later DLL moves admin configuration reload I/O off the game thread. The median optimizer callback run mean was **20.14 µs** at one sample per 20 ticks, with run means of **18.84–21.40 µs** and sampled callback p95s of **19.88–34.98 µs**. Callback time excludes scheduler dispatch, the optional recording copy and report execution. Process-level results include all BDS activity. One C run reported a much smaller working set. The resource measurements are a short-run baseline and do not establish a causal CPU or memory delta.

## Computation baseline

The corrected stable Script API pack ran 32 arithmetic operations per scheduled tick. Each operation executes 1,024 deterministic integer updates. Three B/C pairs used a 6-second warm-up and a 12-second observation window. These were short exploratory runs. The measured DLL SHA-256 was `6da30484676e2c86dc65485d7bb4e2bcc99e71ffa5ef2417b8d67bb767d4ad8e`.

| Pair | B/C completed operations | B/C sampled mean MSPT | B/C CPU % | B/C mean RSS MiB | Work matched |
| --- | ---: | ---: | ---: | ---: | --- |
| 1 | 7,744 / 7,776 | 7.825 / 6.825 | 21.48 / 26.04 | 525.97 / 526.23 | No |
| 2 | 7,744 / 7,744 | 7.398 / 7.710 | 18.23 / 21.22 | 523.75 / 525.79 | Yes |
| 3 | 7,712 / 7,712 | 7.192 / 7.242 | 24.35 / 9.37 | 526.11 / 524.53 | Yes |

Every trial sampled 20 TPS and reported zero workload errors. Pair 1 captured one extra scheduled tick in C, so only pairs 2 and 3 had equal captured counters. Across the three C trials, the callback run means were 21.47–22.08 µs. Variation in measured process CPU is too large for a causal overhead estimate. An earlier exploratory series used the contaminated computation control and is excluded here.
## Real-server verification

CTest passed both suites. The native integration fixture loaded the DLL twice using one isolated world, verified console commands and configuration reload, rejected an invalid configuration, recorded real TPS/MSPT, exported reports, and stopped cleanly. Shutdown flushed an in-flight history export. Both startup cycles in the first profiled fixture counted 3,424 operations and zero errors. The final DLL passed both cycles again with the corrected computation pack, recording 3,392 and 3,456 operations with zero errors.

All six generated packs ran on the pinned Bedrock build. Separate headless smoke tests exercised entity, AI, block, scheduler and mixed workloads on Endstone and the computation pack on both vanilla BDS and Endstone. The entity setup verified 100 spawned chickens and the AI run reported 100 custom entities. These smoke results verify workload execution and clean shutdown.

The fixture verified console admin command execution. Permission-denial logic was exercised by the C++ tests. Player-side permissions and multiplayer behavior still need live client validation. Linux build and runtime and hosted CI still need validation.

## Profiler observations

An early version of the computation control called `World.getDimension` inside each arithmetic operation. The Microsoft Script Profiler attributed 3,105 of 3,140 samples and 3,169 of 3,204 samples to `World::getDimension` in two local captures. Exported time deltas assigned it 68.8% and 69.4% of the respective profiles. This established a Script API boundary cost in that synthetic workload and prompted removal of the call from the computation path. Two captures of the corrected pack contained 725 and 868 samples. Neither contained `World::getDimension`, and the arithmetic function `perform` accounted for 697 and 840 samples respectively. These observations describe the synthetic workload.

A separate local Spark 0.6.3 report captured the server thread at a 4 ms requested interval alongside the first Script Profiler exercise. It contains 4.94 seconds of weighted samples, including resolved `Level::tick` and `SleepEx` frames. Spark's guessed server-update labels were treated as tentative. This short instrumented trace validates the sampling workflow. It does not rank production BDS engine bottlenecks or establish a native allocation profile. Profile files remained local.

The runner stores raw per-trial CSV, JSON and Markdown under its chosen output directory. It leaves individual-tick percentiles and slow-tick counts unavailable in the core sampled telemetry export. No engine performance improvement is claimed from Phase 1.
