# Bedrock threading and related projects

Microsoft documents `max-threads` as the number of threads the server tries to use, with zero or omission allowing the runtime to choose. The provisioned template shows an explicit value of eight. The benchmark's default row omits the setting and records explicit overrides separately. This setting is not a CPU affinity mask. A stock engine worker can run independently of gameplay on the server thread. [BDS server properties](https://learn.microsoft.com/en-us/minecraft/creator/documents/bedrockserver/server-properties)

| Project | Applicable concept and licensing |
| --- | --- |
| Endstone and Spark | Endstone's Apache-2.0 SDK bridges supported BDS paths and dispatches owned tasks. Spark is a separate GPL-3.0 profiler used for local captures. [Endstone](https://github.com/EndstoneMC/endstone) · [Spark](https://github.com/EndstoneMC/spark) |
| LeviLamina and LeviOptimize | Their own version-specific loader and engine integrations demonstrate that publication, random ticks and scheduling can be approached when ownership and the target are known. The open loader portions use LGPL-3.0 and LeviOptimize uses GPL-3.0-or-later. [Loader](https://github.com/LiteLDev/LeviLamina) · [Optimizer](https://github.com/LiteLDev/LeviOptimize) |
| Folia and Paper | Region ownership, explicit region/entity schedulers and global coordination are engine features. Folia uses a GPL-3.0 base and Paper documents inherited GPL-3.0 with individual permissive grants. [Folia overview](https://docs.papermc.io/folia/reference/overview/) · [Paper license](https://github.com/PaperMC/Paper/blob/main/LICENSE.md) |
| C2ME | Separates generation, I/O and loading for Fabric under Java Edition lifecycle assumptions. The monorepo is generally LGPL-3.0-only and lists a separate proprietary OpenCL directory. [C2ME license](https://github.com/RelativityMC/C2ME-fabric/blob/dev/26.3.0/LICENSE.md) |
| Lithium | Models independent, behavior-preserving optimization of data structures and algorithms. It uses LGPL-3.0. [Lithium](https://github.com/CaffeineMC/lithium) |

Use these designs to evaluate ownership, staged dependencies, wake-up overhead and lock contention. Phase 5 imports no implementation from them. Region semantics or thread IDs observed in Java Edition do not carry a Bedrock contract.

Windows process-affinity experiments bind after the startup banner and before submitting world work. Windows core relationships on the reference Ryzen 5 7600X place sibling logical processors in pairs (0,1), (2,3), (4,5), (6,7), (8,9), and (10,11). We used one representative from each pair for the 2–6 physical core experiments. Eight logical CPUs are four paired cores. Linux `sched_getaffinity` is per thread. The process-wide benchmark control is Windows-only. [Linux affinity](https://man7.org/linux/man-pages/man2/sched_setaffinity.2.html)

OS process/thread CPU deltas give CPU time over the window. They are not placement measurements or waiting/runnable samples. Thread names in the local Spark capture are provider labels. Cross-worker stacks and aggregate CPU rates above one logical CPU show existing stock work, without proving specific core assignment or an Optimizer effect. [Measurements](../benchmarks/phase5-core-scaling.md)
