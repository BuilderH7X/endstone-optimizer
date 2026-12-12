# Optimization feasibility

Potential impact is qualitative and unmeasured. Risks apply to actually changing the engine path. “Native/upstream” means the public API can observe part of the path but cannot replace it.

| System | Suspected cost | Available public API | Required research and likely route | Difficulty | Potential impact | Gameplay / thread / world / version risk | Phase |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Entity searches | Range filtering, result materialization | Actors, dimensions and events | Compare result-equivalent query shapes. Native/upstream for core traversal. | High | Workload-dependent | High / high / medium / high | 3 |
| Entity components | Repeated lookup and wrappers | Selected actor methods | Trace lookup frequency and object lifetime. Native/upstream. | High | Workload-dependent | High / high / medium / high | 3 |
| Collisions | Candidate pairs | Entity positions and bounding boxes | Measure spatial density and exact contact semantics. Native/upstream. | Very high | Uncertain | High / high / high / high | 3 |
| AI | Goals and target reevaluation | Actors and events | Inspect active goals on representative custom mobs. Native/upstream. | Very high | Uncertain | High / high / medium / high | 3 |
| Pathfinding | Repeated requests and searches | Movement observations | Verify path validity and world mutation barriers. Native/upstream. | Very high | Uncertain | High / high / medium / high | 3 |
| Script API calls | Cross-runtime overhead | No public Endstone script interceptor | Compare pure computation and native queries using script profiles. Upstream first. | High | Workload-dependent | High / high / medium / high | 4 |
| Script scheduling | Many callbacks per tick | Endstone task scheduler is separate | Microsoft Script API batching in test packs. Upstream for engine change. | High | Workload-dependent | High / high / medium / high | 4 |
| Native object conversion | Wrapping and allocation | No public conversion optimizer | Attribute conversion and GC costs. Upstream first. | High | Uncertain | High / high / medium / high | 4 |
| Chunk lookup | Repeated coordinate mapping | Dimension chunk access | Track validity across unload and dimension changes. Native/upstream for core path. | High | Uncertain | High / high / high / high | 5 |
| Chunk publishing | Work queues, payload generation | Chunk access and packet events | Measure connected-client lifecycle, worker ownership and order. Native/upstream. | Very high | Workload-dependent | High / high / high / high | 5 |
| Block access | Repeated state retrieval | Block accessors | Verify mutation visibility and call attribution. Native/upstream. | High | Workload-dependent | High / high / high / high | 5 |
| Block updates | Repeated neighbor work | Block events | Prove equivalent cascades and observation order. Native/upstream. | Very high | Uncertain | High / high / high / high | 5 |
| Random ticks | Traversal and filtering | No raw random tick optimizer | Compare RNG order and distribution. Native/upstream. | Very high | Uncertain | High / high / high / high | 5 |
| Scheduling | Queue contention | Sync/async plugin scheduler | Measure handoff, supported async purity and backpressure. Public API for plugin work, upstream for engine. | High | Uncertain | High / high / high / high | 6 |
| Allocation | Frequent temporary objects | Process telemetry, external Spark | Attribute with allocation profiles before changing pools or ownership. Native/upstream. | High | Uncertain | Medium / high / high / high | 7 |
| Entity broadcasts | Per-client filtering and fanout | Packet events and player list | Verify observers, priorities and despawn semantics. Native/upstream. | Very high | Workload-dependent | High / high / medium / high | 7 |
| Packet serialization | Repeated payload encoding | Packet events | Identify compatibility keys for protocol versions and connection state. Native/upstream. | Very high | Workload-dependent | High / high / medium / high | 7 |
| Database operations | Flush, batching and contention | No storage scheduling API | Correlate trace I/O and recovery, prove durability with fault testing. Upstream first. | Very high | Uncertain | High / high / very high / high | 5 |

Public API candidates are for observation and plugin-side improvements. Choose an engine intervention after profiling identifies a dominant cost and an equivalent-work experiment.
