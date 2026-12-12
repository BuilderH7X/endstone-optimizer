# Phase 3 entity and AI research

Endstone Optimizer 0.3.0 adds opt-in native entity observation, an ordered shadow comparison, matched query workloads, and local machine-readable module status. The native implementation reduces redundant full-world scans for its own per-dimension diagnostic grouping. Minecraft entity queries, collision, AI and pathfinding have zero active optimization modules.

1. On the synchronous sampler, copy aggregate actor observations from public Endstone interfaces. Record no positions, runtime IDs or live actor references in the report.
2. In explicit shadow mode, compare ordered runtime IDs from one world traversal with per-dimension SDK enumeration on the same server thread. Pause observation on a mismatch and retain counters.
3. Write CSV, JSON, Markdown and optional HTML using the existing report worker. Use the offline analyzer to correlate sampled entity observations, workload counters and Spark or Microsoft profiles.

[Measured results](benchmarks/phase3-results.md) · [Correctness](benchmarks/phase3-correctness.md) · [Overhead](benchmarks/phase3-overhead.md) · [Stability](benchmarks/phase3-stability.md) · [Module matrix and commands](optimization-modules.md)

Phase 4 should start with the repeatable Script API dimension lookup pair and quantify wrapper creation, dispatch, validation and native lookup separately. Extend the same method to entity result conversion before changing any engine path. Earlier profiling provides an evidence-based reproduction. [Phase 2 script API findings](research/script-api-costs.md)
