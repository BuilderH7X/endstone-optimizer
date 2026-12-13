# Phase 9 — Real-server stability

The hosted Ubuntu 24.04 smoke used the pinned Linux BDS 1.26.70.3 build 53798479 and Endstone 0.11.17. It checked the plugin, stable Script API, local Spark and Script Profiler, two same-world startups, and two sets of 12,000 vanilla dimension lookups with no mismatches. The official converter produced a 6,731-byte scripts archive. The second startup loaded the baked fixture. Experimental Overworld preparation observed its target coordinate during the run. [Hosted Linux runtime smoke](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49073329747)

The quick endurance fixtures ran on isolated server instances sharing the runner. Every case stopped gracefully, reopened a copy of its saved database, and completed its scripted workload with zero measured or post-measurement failures.

| Time | Conditions | Completed operations | Mean sampled MSPT | Lowest sampled TPS | Peak sampled RSS |
| ---: | --- | ---: | ---: | ---: | ---: |
| 1 min | Five entity-query packs | 36,180 | 2.503 | 20.00 | 666 MiB |
| 2 min | Ten mixed packs, four region waves | 289,200 | 5.387 | 20.00 | 853 MiB |
| 3 min | Five mixed packs, three region waves | 144,205 | 2.473 | 20.00 | 745 MiB |

The 15-, 30- and 60-minute cases completed on a shared hosted runner. Each case stopped gracefully and reopened a copy of its saved world. Warm-up, measurement and post-measurement failure counters were all zero. [Full hosted 15/30/60-minute run](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49072680969)

| Time | Conditions | Completed operations | Mean sampled MSPT | Lowest sampled TPS | Peak sampled RSS |
| ---: | --- | ---: | ---: | ---: | ---: |
| 15 min | Five entity-query packs | 540,150 | 3.343 | 20.00 | 672 MiB |
| 30 min | Ten mixed packs, 60 region waves | 4,321,320 | 7.470 | 20.00 | 1,296 MiB |
| 60 min | Five mixed packs, 60 region waves | 2,880,040 | 2.959 | 20.00 | 1,077 MiB |

Two independent longer runs used five mixed packs and one region wave per minute. The two-hour case completed 5,760,205 work items at 2.838 mean sampled MSPT and 1,422 MiB peak sampled RSS. The four-hour case completed 11,520,085 items at 2.656 MSPT and 2,064 MiB peak sampled RSS. Both held a minimum sampled 20.00 TPS, recorded zero workload failures, saved and shut down cleanly, and ran 3,612 more operations in reopened world copies. The eight-hour target was optional. [Two-hour run](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49073530714) · [Four-hour run](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49073532702)

The end-of-window markers recorded pending callbacks on the mixed workloads. Pending callbacks at a sample boundary are distinct from an operation failure. The results cover playerless fixtures, saved-world reopening and scoped local APIs. Multiplayer sessions and client chunk or resource-pack delivery need an authenticated client.

The Windows smoke verified the pinned BDS build 53798458, same-world reopens with the loose and baked workload, and recovery from an unwritable report destination. Linux repeated the report failure and verified that EOF kept the ready server running and SIGTERM sent to the launcher reached the owned Bedrock child. [Windows runtime smoke](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49074257679) · [Linux EOF and report recovery](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49074259907)

The component replay verified report output parity across repeated runs and passed AddressSanitizer and UndefinedBehaviorSanitizer for the report writer, native advisor and inspection toolkit. [Component CI](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49073722398)
