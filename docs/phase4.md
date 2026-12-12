# Phase 4 — Script API optimization feasibility

Endstone Optimizer v0.4.0 is a research prerelease with **zero active engine optimization modules**. The pinned stock Endstone SDK has no verified entry point to replace the observed Bedrock Script API bindings. The native plugin uses the existing telemetry and opt-in loaded-actor diagnostics. It runs on stock Endstone without a custom runtime or Endstone Manager.

Phase 4 adds original Script API workload packs, fixed-work controls using vanilla BDS, stock Endstone, v0.3 and v0.4, and real-server checks for dimension identity and pack-scoped properties across restart. The status report gives explicit reasons that dimension resolution and result conversion are unavailable.

- [Native boundaries](research/script-native-boundaries.md)
- [Dimension lookup and proposed resolver interface](research/script-dimension-optimization.md)
- [Result conversion and alternate targets](research/script-result-conversion.md)
- [Object lifetime gates](research/script-object-lifetimes.md)
- [Feasibility and Phase 5 decision](research/script-optimization-feasibility.md)
- [Measured results](benchmarks/phase4-results.md), [correctness](benchmarks/phase4-correctness.md), [pack scaling](benchmarks/phase4-addon-scaling.md), [overhead](benchmarks/phase4-overhead.md) and [stability](benchmarks/phase4-stability.md)

The benchmark packs and raw profiling data are separate from the release archives. [Supported runtime](compatibility.md)
