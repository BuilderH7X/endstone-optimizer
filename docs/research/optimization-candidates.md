# Evidence-backed candidates

All observations below use Bedrock 1.26.65.1 build 53624742 and Endstone 0.11.16 on Windows. See the [trial measurements and profiler rankings](../benchmarks/phase2-results.md).

| Priority | Candidate | Evidence | Next experiment and acceptance |
| --- | --- | --- | --- |
| 1 · Phase 4 | Repeated Script API dimension lookup | Matched cases each ran 7,680 operations with equal checksum. The repeated binding received 49.6% of exported script delta weight and was absent from reuse. | Separate dispatch, wrapper creation and native lookup using upstream instrumentation. Compare add-on-local reuse and an upstream bulk or immutable lookup contract. Validate world shutdown, dimension identity, errors and lifecycle before any native reuse. |
| 2 · Phase 3 | Entity query candidates and result conversion | Empty and 100-entity cases produced different results and cost. Native capture did not isolate a verified search or conversion frame. | Run 0/50/100/250/500/1,000 in single and multiple loaded regions. Hold result size constant while varying candidates. Test filtered and unfiltered queries, movement, spawn, removal, chunk transition, order and identity. |
| 3 · Phase 3 | Custom entity dispatch and collision density | 100-entity AI case produced real native and allocation captures. No resolved label proved goal-step, collision or pathfinder cost. | Compare idle against moving entities and matched obstacle courses. Verify movement, targeting, world mutation and dense collision outcomes with equivalent work and client observations. |
| 4 · Phase 5 | Chunk generation, load and publish | Headless generation increased observed CPU with low sampled main-thread MSPT. Worker responsibility and publish cost remain unknown. | Repeat copied pregenerated and ungenerated worlds, then add an authenticated client movement trace. Track published chunks, storage and task ownership separately. |
| 5 · Phases 6–7 | Scheduler wait and allocation attribution | Waiting dominated several stacks. A native allocator label and unresolved addresses had large sampled allocations. | Use clock-aligned ETW scheduling and allocation traces to distinguish deliberate pacing, synchronization, allocation source and retention. Avoid caching or moving engine work solely on these profiles. |

## Proposed Phase 3 implementation gates

The evidence identifies research targets. It is insufficient to certify three entity or AI optimization operations. Begin with a reproducible query dataset, a result-order oracle, and a client-driven AI/terrain fixture. Match engine version, executable identity, simulation distance, world snapshot and add-on configuration. Require a resolved stack or upstream instrumentation for each candidate before selecting an implementation.

Prefer public APIs and additive upstream observations. Consider a versioned extension only if public interfaces cannot measure a demonstrated cost. Before interception, verify native function identity, calling convention, ownership, exceptions, compatibility, loader interactions and shutdown. Keep mutable world observations on the game thread. A cache requires a stable key and clear invalidation on every observed mutation, including same-tick movement and entity lifecycle. Phase 3 acceptance requires matched outputs, repeated performance improvement, resource limits and rollback evidence.
