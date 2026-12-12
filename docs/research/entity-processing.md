# Entity processing research

The pinned SDK's `Level::getActors()` builds a vector from users and entities, filtering invalid entries and level ownership. `Dimension::getActors()` calls it and filters by owning dimension. Repeated dimension observations therefore repeat vector construction and world iteration. The Phase 3 diagnostic uses a world traversal once and groups by owning dimension. Originals and replacements are compared in shadow mode against ordered runtime IDs. This evidence concerns diagnostic enumeration. It does not identify Bedrock's Script API or engine query implementation. [Pinned Level source](https://github.com/EndstoneMC/endstone/blob/23cb5758bdc070888cb89ecd1541ef25c4305b5c/src/endstone/core/level/level.cpp) · [Pinned Dimension source](https://github.com/EndstoneMC/endstone/blob/23cb5758bdc070888cb89ecd1541ef25c4305b5c/src/endstone/core/level/dimension.cpp)

| Reference | Applicable concept | Boundary |
| --- | --- | --- |
| Lithium | Section-level locality, reduced repeated work, equivalence tests | Java data structures and mixin targets cannot establish Bedrock behavior. LGPL-3.0. |
| Paper | Measure real workloads and separate configuration changes from engine efficiency | Java server patch and licensing boundaries apply to individual components. |
| C2ME | Measure scheduling and world ownership before introducing parallel processing | Java chunk work is a separate subsystem. Repository component licenses must be checked before reuse. |
| LeviLamina / LeviOptimize | Exact loader identity, narrow independently controlled targets | Separate Bedrock loader, LGPL-3.0 and GPL-3.0 respectively. The release reviewed targets a different loader/runtime configuration. |
| Endstone / Spark | Public API first, local weighted stack evidence and symbol confidence | Endstone SDK is Apache-2.0. Spark is a separately installed GPL-3.0 profiler. |

Only original source and existing dependencies are used. [Lithium](https://lithiummods.com/about/) · [Paper](https://github.com/PaperMC/Paper) · [C2ME](https://github.com/RelativityMC/C2ME-fabric) · [LeviLamina](https://github.com/LiteLDev/LeviLamina) · [LeviOptimize](https://github.com/LiteLDev/LeviOptimize) · [Spark](https://github.com/EndstoneMC/spark)
