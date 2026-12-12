# Phase 6 stability

The pinned Windows BDS instances used isolated worlds, authenticated operation, the default watchdog and zero players. The 15-minute workload uses the original 50 query packs with 100 chickens. The mixed runs replace bounded ticking areas throughout execution and run the original mixed Script API packs. The instances overlap on the same host, so their timings describe stress and stability.

The tests capture pack counters, process CPU and sampling of RSS, TPS and MSPT, plus clean shutdown and reopening from a copy of the same saved world. A separate hosted Windows and Ubuntu smoke repeats the native lifecycle witness on the same saved world. These observations cannot establish the absence of a memory leak or validate all Bedrock concurrency behavior.

The 15-minute run completed 5,328,498 queries, with zero failures, 49.19 mean sampled MSPT and 14.93 minimum TPS. Process CPU was 95.3% of one logical core. Sampled RSS began at 1,095.0 MiB, peaked at 1,100.1 MiB and ended at 153.3 MiB. The server shut down cleanly. A copy of the saved world reopened and completed 5,856 mixed pack cases with zero failures, with four scheduled callbacks pending at the measurement markers. The RSS change is a residency observation.

The 30-minute mix ran 60 region waves and completed 4,319,868 cases with zero failures. Mean sampled MSPT was 11.71 and minimum sampled TPS stayed at 20.0. CPU was 42.3% of one logical core and peak sampled RSS was 849.7 MiB. Shutdown and saved-world reopening were clean, with 5,844 cases completed after reopen.

The 60-minute mix ran 60 region waves and completed 2,880,285 cases with zero failures. Mean sampled MSPT was 3.97, minimum sampled TPS was 20.0, and process CPU was 13.8% of one logical core. Sampled RSS started at 656.7 MiB, peaked at 715.0 MiB, and ended at 326.2 MiB. Shutdown and saved-world reopening were clean. The reopen completed 5,856 cases without failures.

Connected-player verification remains outstanding. [Manual coverage](phase6-correctness.md)
