# Phase 7 — Memory and networking

The standard v0.7.0 C++20 plugin uses less temporary memory to export telemetry. Its background writer reserves known row counts, moves owned metadata and CSV storage, and streams JSON to disk. A 36,000-sample fixture used 22.9% less peak RSS and 27.7% fewer cumulative requested allocation bytes. The same fixture showed no repeatable export speedup. Ordinary Endstone users get the improved exporter with the same commands and file schema. [Before-and-after measurements](benchmarks/phase7-memory.md)

Active Minecraft engine optimizations and Optimizer engine workers both remain **zero**. The only production change runs at report export. It does not change BDS gameplay, serial packet processing, compression or stock worker scheduling. A separate loader patch reduced the Linux SDK actor vector from 128 to 100 slots for 100 actors. The matched-build comparison showed mixed timing results. The standard release uses the stock loader. [Phase 7 results](benchmarks/phase7-results.md)

- [Memory ownership, allocator research and rejected approaches](research/native-memory-ownership.md)
- [Network and serialization boundaries, compression and the draft upstream request](research/network-native-boundaries.md)
- [Offline compression evidence](benchmarks/phase7-network.md)
- [Correctness and authenticated client coverage](benchmarks/phase7-correctness.md)
- [Stability and world reopening](benchmarks/phase7-stability.md)

## Engineering decision

Keep the monitoring and diagnostics product on stock Endstone. The verified production gain is inside the Optimizer. Offer loader changes as reviewable experiments with distinct versions and clean rollback. The most useful Phase 8 prerequisite is a repeatable authorized 26.65 multiplayer baseline with stage timings and a supported upstream boundary. Consider workers only after identifying an owned batch with measured CPU cost and an ordered commit. Preserve Phase 6's chunk-event patch as a separate contribution.
