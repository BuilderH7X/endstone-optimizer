# Native extension feasibility

Prefer public callbacks and telemetry now. Propose an upstream completed-tick observation interface with duration and tick identity. Seek public extension points before shipping a separate, build-specific native extension. Endstone uses loader and internal hook machinery to bridge BDS into its public interfaces. Those implementation details change with the runtime and provide no external stability contract. [Endstone source at the SDK pin](https://github.com/EndstoneMC/endstone/tree/23cb5758bdc070888cb89ecd1541ef25c4305b5c/src)

LeviOptimize documents independent chunk publishing, random tick, redstone, broadcast and scheduling changes for LeviLamina. The loader and GPL-3.0-or-later source are research references. Endstone Optimizer contains its own implementation. [LeviOptimize](https://github.com/LiteLDev/LeviOptimize/tree/4ee408258f8944a815f5b2094db1e6fe39ceadb8)

Spark independently samples native execution, including selected server threads, with bounded aggregation and symbol resolution outside the capture path. Allocation and sampling support vary by platform and release. Measure overhead separately at the chosen interval. Symbol names and plugin attribution can be incomplete, especially across interpreter boundaries or where matching symbols are unavailable. Prefer its local export option for private test data. [Spark architecture](https://github.com/EndstoneMC/spark/blob/2656b5315d17815fdabb420aa26c33d0eafea69f/docs/architecture.md) · [Spark commands](https://github.com/EndstoneMC/spark/blob/2656b5315d17815fdabb420aa26c33d0eafea69f/docs/using-spark.md)

## Gate for a future native module

Require explicit opt-in, exact verified executable and loader identifiers, known target function identity, calling convention, argument and return contracts, object lifetime and thread ownership. Define conflict detection and ordering, rollback or full restart, safe failure before partial activation, diagnostics, and update requalification. Unknown binaries fail closed. Runtime version strings alone are insufficient. Phase 1 registers capabilities as unavailable and has no production interception path.

## Background work and caches

Background work is limited to owned numeric snapshots, pure calculations, report formatting, compression or immutable metadata. Engine entities, BDS state, LevelDB operations, script runtime callbacks, networking callbacks, and chunk state stay on the verified owner thread until upstream establishes a safe alternative.

Classify proposed cache inputs as immutable, versioned, tick-local, entity-bound, world-bound, time-bound, or mutable. Document the key, owner, validity window, invalidating mutations, capacity, memory budget and synchronization for every cache. Same-tick calls can observe movement, death, spawn, dimension changes and component mutations. Stick to copied or revision-keyed data until tests demonstrate equivalent results after those transitions.
