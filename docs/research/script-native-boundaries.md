# Native Script API boundaries

The source review targeted Endstone 0.11.16, API 0.11, and BDS 1.26.65.1. Exact binaries, build IDs and hashes are in the [compatibility record](../compatibility.md).

| Path | Finding |
| --- | --- |
| Public Endstone SDK | The name lookup aliases the end dimension and scans Endstone's dimension adapters. An integer overload is private to the implementation and rejected by compilation through public Level. Public Level and Dimension abstractions offer no native registration for the JavaScript World binding. [Pinned implementation](https://github.com/EndstoneMC/endstone/blob/23cb5758bdc070888cb89ecd1541ef25c4305b5c/src/endstone/core/level/level.cpp) |
| Microsoft Script API | The World API defines supported calls. Native dispatch registration, runtime allocator and script realm lifetimes are opaque to an ordinary plugin. [World API](https://learn.microsoft.com/en-us/minecraft/creator/scriptapi/minecraft/server/world?view=minecraft-bedrock-stable) |
| Version-specific native extension | Builds and executable hashes are verified. Profiler labels establish hotspots. There is no verified callable ABI, allocator ownership, thread, exception, or hook ordering contract for the candidate bindings. |
| Spark and Microsoft Script Profiler | Local native execution samples, allocation weights and JavaScript delta weights provide different observations. The captures lack exact per-stage resolver and conversion costs. [Profiling](../profiling.md) |
| LeviLamina and LeviOptimize | LeviOptimize changes native paths through LeviLamina with its own loader version dependency. LeviLamina identifies LGPL-3.0 for open portions and LeviOptimize declares GPL-3.0-or-later. Neither supplies a verified extension for the stock pin. Phase 4 references their design and includes no code from either. [LeviLamina](https://github.com/LiteLDev/LeviLamina) · [LeviOptimize](https://github.com/LiteLDev/LeviOptimize) |

Reviewed stages were argument decoding, string and identifier validation, native resolution, wrapper construction, lifetime, allocator traffic and error handling. The pinned interfaces cannot isolate or replace these stages. No third-party hook, inferred layout, address list or proprietary binary is bundled.
