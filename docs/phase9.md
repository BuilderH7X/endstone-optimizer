# Phase 9 — Runtime migration and workload limits

Endstone Optimizer 0.9.0 targets Endstone 0.11.17 and Bedrock Dedicated Server 1.26.70.3. This is a monitoring, diagnostics, reviewed tuning, and compatibility release. It reports zero active Minecraft engine optimizations and zero Optimizer engine workers.

- [Runtime provenance and platform support](compatibility.md)
- [CPU scaling on the Windows reference machine](benchmarks/phase9-core-scaling.md)
- [Benchmark results](benchmarks/phase9-results.md)
- [Runtime migration and comparison](benchmarks/phase9-runtime-migration.md)
- [Stress and recovery](benchmarks/phase9-extreme-stress.md)
- [Memory and monitoring cost](benchmarks/phase9-memory.md)
- [Stability and saved-world reopening](benchmarks/phase9-stability.md)
- [Optional Manager integration](manager-integration.md)

The upgrade keeps the stock Endstone runtime. The SDK header comparison found 14 changed files, including shared ownership for event handlers and changes to command handling. The rebuilt native components use the new headers. Public dimension operations and asynchronous plugin scheduling still provide no contract for moving live engine work off its owning thread or assigning an engine worker budget. The proxy, packet limiter and connection throttle handle separate runtime concerns. Keep runtime security defaults and recheck TOML on a staged copy. Endstone's early console prompt can appear before the world is ready. Wait for the server startup marker and use the console stop command.

The add-on advisor produces source locations and distinguishes lexical hints from attached sampled profiles. Additional hints cover repeated filtering, serialization, property writes and deferred callbacks. Diagnose actual call frequency and compare equivalent behavior before changing a pack. Exports retain the existing fields and add a versioned `optimization.evidence` object identifying sampled runtime monitoring. The live SDK cannot supply the exact build ID or actual stock engine worker count, so those fields are null. The isolated benchmark runner records the exact executable build and hash separately.

The Windows toolkit asks the pinned Bedrock executable for `brarchive` because 26.70 defaults to `.brpak`. Linux can invoke Mojang's official converter directly. The native Linux toolkit provides inspection and tuning. Experimental Overworld preparation uses supported owner-thread chunk observation. A loaded target is evidence of coordinate availability during the fixture.

Authenticated client join, movement, resource pack delivery and multiplayer soak are separate verification steps. Isolated fixtures use online authentication and an empty allowlist. Use the [authenticated verification procedure](multiplayer-verification.md) for connected testing.

[Endstone release](https://github.com/EndstoneMC/endstone/releases/tag/v0.11.17) · [Bedrock changelog](https://www.minecraft.net/it-it/article/minecraft--bedrock-edition-26-70-changelog)
