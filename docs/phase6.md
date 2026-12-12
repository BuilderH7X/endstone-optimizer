# Phase 6 — Native runtime integration

Phase 6 verifies a real stock Endstone engine notification through its public C++ SDK. A native test plug-in receives load and unload events for the same chunk on the game thread. The notification is downstream of chunk preparation and cannot replace it. The production Optimizer module and engine worker counts are both zero.

A separate Endstone development patch moves the temporary chunk event adapter to stack storage. The reproducible experiment pins upstream source, applies the patch in an independent checkout, and tests stock and modified runtimes. The patch targets one explicit allocation in Endstone's event forwarding path. [Runtime integration](research/native-runtime-integration.md)

- [Main-thread and add-on evidence](benchmarks/phase6-results.md)
- [Core scaling](benchmarks/phase6-core-scaling.md)
- [Correctness](benchmarks/phase6-correctness.md) and [stability](benchmarks/phase6-stability.md)
- [Script execution](research/parallel-script-execution.md), [regions](research/region-threading.md) and [tick scheduling](research/tick-scheduling.md)

## Engineering decision

Keep transparent optimization of Script API and stock gameplay stages blocked until there is an upstream-supported operation boundary. Continue the small event forwarding patch as a reviewable loader contribution. For an engine target, request a read-only chunk preparation interface with an owned payload, stage timing, chunk revision and a safe ordered commit. A production worker engine becomes useful when that interface exposes demonstrably expensive independent work. [Ownership contract](architecture/native-engine-access.md)
