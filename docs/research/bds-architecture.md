# Bedrock server architecture evidence

**Scope** Endstone 0.11.16 commit `23cb5758bdc070888cb89ecd1541ef25c4305b5c`, Windows x64 BDS **1.26.65.1** build **53624742** for runtime observations. See [compatibility](../compatibility.md) for executable identity. Source-derived statements describe upstream Endstone or documented Microsoft behavior.

## Observed in isolated runtime

The official launcher provisioned and started the pinned executable. The native plugin registered after world initialization, sampled public metrics from the synchronous scheduler, and exported recorded samples. Script events from the server console reached the original computation pack. Start, mark and stop records supply operation counters. These runs capture coarse timing and workload evidence. See [baseline evidence](../benchmarks/phase1-baseline.md).

## Source-derived system boundaries

| System | Evidence and remaining unknowns |
| --- | --- |
| Main loop and timing | Endstone invokes its synchronous scheduler in its tick wrapper and records elapsed work at the internal completion point. A mutex protects the stored latest measurement and the 20-value array. Current TPS is derived from MSPT and capped at 20. The SDK has no complete raw tick feed. BDS pacing internals and complete update order need further evidence. |
| Entity update and AI | The SDK exposes actors, dimensions, entity operations and events. Script API supports entity queries and components. Exact AI phase ordering, collisions, physics broad phase, pathfinding lifetime, and spatial structures remain unknown. |
| Chunk lifecycle | Public Level and Dimension APIs expose loaded chunks and blocks. Endstone's change notes describe terrain generation and publishing improvements. Worker ownership, queue lifetime, generation/publish sequencing, and client synchronization remain open. |
| Blocks, random ticks and redstone | Endstone exposes block state and events. Its changelog describes random tick and liquid event fast paths. Public APIs expose observations and mutations. Full redstone, neighbor update and random tick scheduling rules remain open. |
| Script and native boundary | Script callbacks share tick time. The script profiler can attribute calls including core API calls. Native marshalling details, object identity and internal scheduling or queue ownership remain open. |
| Networking and serialization | Public packet events exist. The pinned release history describes fast paths for absent packet listeners and packet compression. Packet serialization, connection ownership and broadcast lifetimes require version-scoped investigation. |
| Storage and memory | Bedrock worlds use LevelDB storage. Mojang's creator tooling reads table and journal files, and isolated worlds produced a db directory. The SDK has no database scheduling or storage-interception API. Endstone documents Linux mimalloc use from 0.11.14. Allocation hot sites, LevelDB batching, compaction and lock ownership remain unmeasured. |
| Workers and synchronization | The scheduler offers synchronous and asynchronous tasks. Use synchronous calls for game API access and move only copied numeric or immutable data to background workers. Internal worker order and BDS locks remain unknown. |

Primary evidence: [Endstone server source at the pin](https://github.com/EndstoneMC/endstone/blob/23cb5758bdc070888cb89ecd1541ef25c4305b5c/src/endstone/core/server.cpp), [public Server interface](https://github.com/EndstoneMC/endstone/blob/23cb5758bdc070888cb89ecd1541ef25c4305b5c/include/endstone/server.h), [release notes](https://github.com/EndstoneMC/endstone/blob/23cb5758bdc070888cb89ecd1541ef25c4305b5c/CHANGELOG.md), [Mojang LevelDB tooling](https://github.com/Mojang/minecraft-creator-tools/blob/main/app/src/minecraft/LevelDb.ts), and [Microsoft scripting guidance](https://learn.microsoft.com/en-us/minecraft/creator/documents/scripting/script-performance?view=minecraft-bedrock-stable).

## SDK and ABI

The [official C++ example](https://github.com/EndstoneMC/cpp-example-plugin) uses the SDK CMake helper and registration macro. The SDK builds the metadata and exports `init_endstone_plugin`. Endstone's loader resolves it, checks the advertised API version and integrates commands and permissions through the plugin manager. Post-world enable is the default. Use `onDisable` and task cancellation for shutdown. A Windows DLL built with another C++ ABI cannot rely on this interface. On Linux the SDK selects libc++. [Plugin SDK header](https://github.com/EndstoneMC/endstone/blob/23cb5758bdc070888cb89ecd1541ef25c4305b5c/include/endstone/plugin/plugin.h)

## Hypotheses and profiling

Spatial traversal, entity result materialization, chunk publication and script-to-native conversions are candidates for controlled tests. Coarse TPS/MSPT alone cannot identify their contribution. Use local script profiles for call-level time and a separate Spark experiment for server thread and worker stacks. Record profiler settings, exact process build, workload equivalence and overhead with every trace.
