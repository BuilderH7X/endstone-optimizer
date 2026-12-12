# Phase 4 stability

The Windows runs used the pinned Bedrock runtime, isolated worlds and zero players. Servers overlapped on the same host. These runs check sustained execution, counter errors, sampled memory and graceful shutdown. They do not establish isolated throughput or absence of a leak.

The preliminary single-pack run completed a 900-second window with 216,024 successful cases, zero failures and 2.33 mean sampled MSPT. A same-world probe started before the saved ticking area finished preloading. It recorded 15 block failures. The repeat waited for loaded chunks and completed 180/180 cases with zero pending callbacks before clean shutdown.

## Mixed multi-pack runs

The 30- and 60-minute runs used a preliminary v0.4.0 DLL with SHA-256 `0f1fa6806250b7366832d7769e43e737b75fa2df1accbc9e4e65a221ed38ff67`. A workspace migration interrupted the outer benchmark driver's final serialization. The original server log and optimizer sample export survived and give the measurements below. The reopen checks used copies of the saved worlds and the CI DLL. The existing worlds and their ticking areas loaded successfully.

| Target | Active packs | Completed cases | Failures | Mean MSPT | Min TPS | CPU % of one core | RSS first/final/peak MiB | Shutdown |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- | --- |
| 15 minutes heavy | 20 | 4,326,204 | 0 | 10.47 | 20 | 21.86 | 792.1/266.4/1,054.0 | clean |
| 30 minutes mixed | 10 | 4,321,644 | 0 | 6.47 | 20 | 13.63 | 694.5/350.8/884.0 | clean |
| 60 minutes extended | 5 | 4,320,468 | 0 | 3.69 | 20 | 7.94 | 653.2/194.9/746.1 | clean |

The heavy 15-minute run used the rebuilt Windows CI DLL and recorded 900.0 measured seconds, with 40 scheduled callbacks pending at the end markers. It reopened from a copy of that saved world and completed 27,120 cases without failures before clean shutdown.

The 60-minute run delivered a 3,600-second telemetry span and recorded 10 pending callbacks across the final markers. Its saved-world reopen completed 6,204 cases without failures and shut down cleanly. The 30-minute telemetry span was 1,801 seconds. There were 20 deferred callbacks across end markers. The reopened copy produced 12,828 completions, zero failures and a clean exit. Declining sampled working-set size reflects residency and alone does not establish native memory release.

Connected-player coverage remains outstanding. [Manual verification](phase4-correctness.md)
