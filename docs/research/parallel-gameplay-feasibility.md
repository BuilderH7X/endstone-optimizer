# Parallel gameplay feasibility

Minecraft actions can share entity, region, RNG, callback, packet-order and storage dependencies across apparent region boundaries. This phase retains owner-thread gameplay execution. Entity count and chunk-loaded count are useful workload measurements but cannot demonstrate equivalent gameplay. Phase 4 already showed that a lookup reached through a native Endstone adapter does not grant access to the Script API binding. [Script resolver research](script-dimension-optimization.md)

## Proposed upstream contract

1. Observe explicit chunk preparation request IDs, stage durations, queue waits, execution thread identity and commit order in a supported development build.
2. Select an operation that is read-only, already spends measurable time on the critical path, and can consume an owned immutable payload. Initially favor chunk preparation or compression with a verified recipient representation key.
3. Require a ticket describing runtime, world, dimension, coordinate, generation and revision. Give the worker a separately bounded owned payload. Document cancellation and shutdown behavior.
4. Route completion through the engine owner. On a mismatch, run baseline preparation or discard an obsolete read-only result according to the engine's contract. Commit action tokens exactly once through the normal order. Preserve all validation and durability.
5. Begin with dry-run parity on small generated and pregenerated fixtures. Proceed to connected-player tests and repeated one-core/three-core comparisons only once a verified seam exists. Report synchronization, CPU, throughput, MSPT, and state equivalence before accepting the module.

If the development build cannot expose that boundary, stop adding production worker infrastructure. A stock plugin can continue running isolated public probes and profiling. Real chunk encoding, pathfinding, script resolver replacement and tick scheduling stay blocked until their respective ownership contracts exist.
