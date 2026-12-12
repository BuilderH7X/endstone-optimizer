# Phase 5 — Native engine access and multicore feasibility

Endstone Optimizer v0.5.0 is a research prerelease with zero active engine optimization modules. It runs as a standalone C++20 plugin on the pinned stock Endstone runtime. Phase 5 exercised a public native world path on Windows and Linux and measured the cost of copying real block data for parallel work. The accessible SDK boundary remains on the gameplay owner thread. No supported chunk snapshot, worker execution lease or ordered result commit is available at this pin.

- [Engine access and activation gates](architecture/native-engine-access.md)
- [Parallel design and current runtime behavior](architecture/parallel-engine.md)
- [BDS threading](research/bedrock-threading.md)
- [Native capability matrix](research/native-engine-capabilities.md)
- [Chunk generation](research/chunk-generation.md), [chunk publishing](research/chunk-publishing.md) and [world storage](research/world-storage.md)
- [Gameplay and upstream feasibility](research/parallel-gameplay-feasibility.md)
- [Results](benchmarks/phase5-results.md), [core scaling](benchmarks/phase5-core-scaling.md), [correctness](benchmarks/phase5-correctness.md), [overhead](benchmarks/phase5-overhead.md) and [stability](benchmarks/phase5-stability.md)

Phase 6 should start with a supported, versioned read-only chunk-preparation boundary and matching instrumentation. A production worker scheduler is justified once a supported engine stage shows reproducible savings with correct, equivalent work.
