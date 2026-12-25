# Module status and local integration

| ID | State | Scope and gate |
| --- | --- | --- |
| entity-observation | Available as a diagnostic on the pinned SDK, off by default | Groups public SDK actors in one pass. A shadow mismatch pauses diagnostics until configuration reload. |
| snapshot-grid | Research only | Original C++ point index over immutable test data. Requires live maintenance, complete geometry and engine-order contracts before any engine use. |
| entity-query | Unavailable | Requires verified query identity, ordering, lifecycle and output ownership. |
| chunk-work | Unavailable | Requires a supported immutable snapshot, chunk ownership and ordered commit interface. |
| chunk-publishing | Unavailable | Requires a verified per-recipient representation and ordered publish interface. |
| script-dimension | Unavailable | No verified Script API dimension resolver extension point in stock Endstone. |
| script-result-conversion | Unavailable | No verified Script API wrapper lifetime or conversion contract. |
| collision | Unavailable | Requires verified broad-phase and narrow-phase boundaries and movement equivalence. |
| ai | Unavailable | Requires verified goal/target cost and unchanged reaction and decisions. |
| pathfinding | Unavailable | Requires verified navigation requests, terrain and capability invalidation. |

For the complete 10-point contract specification, ownership/threading requirements, and acceptance criteria for all eight API-blocked capabilities (`entity-query`, `chunk-work`, `chunk-publishing`, `script-dimension`, `script-result-conversion`, `collision`, `ai`, `pathfinding`), see the [Endstone API Dependency Roadmap](api-dependency-roadmap.md).

The Phase 6 native fixture verifies stock chunk notifications. The loader-side storage experiment is separate from Optimizer's module registry. The `chunk-work` and `chunk-publishing` activation reasons apply to preparation and publication replacement. [Integration detail](research/native-runtime-integration.md)

Phase 7 improves the report writer that runs on demand through the existing report lane. This operation uses Optimizer-owned data, adds no runtime switch and does not count toward active engine modules. The separate loader vector-reserve patch is outside the module registry. Packet benchmarks exercise standalone codecs. The status report gives a zero engine worker count and a null engine worker budget. There are no packet-stage counters or network listeners. [Phase 7 results](benchmarks/phase7-results.md)

The JSON configuration accepts schemas 1, 2 and 3. To opt in, use schema 3 and set `entity_analysis.enabled` in `plugins/optimizer/config.json`. `interval_seconds` accepts 5–3,600, `max_entities` accepts 1–8,192 and `shadow_validation` adds real repeated SDK reads. Reload applies settings, clears observation history and resets validation fault state. Existing settings retain their original semantics.

Admin commands include `/eo optimize status`, `modules`, `info <id>`, `validation`, `conflicts`, `diagnostics`; `/eo entities stats`, `types`, `dimensions`, `density`, `queries`, `hotspots`; and `/eo report optimization`. `/eo optimize enable <id>` and `disable <id>` explain the activation gate. AI, collision, pathfinding and cache commands identify unavailable counters. Existing Phase 1 and 2 commands remain available. Console commands omit the slash.

The local report keeps the previous top-level report schema. `optimization.schema_version` identifies the nested status contract. Consumers can read `modules`, `active_engine_modules`, `configuration`, `validation`, `runtime`, and `native_hook_conflicts`. Null fields represent unavailable observations. `entity_observations` stores up to 120 snapshots with aggregate counts and monotonic/UTC timestamps. The nested status records how many snapshots aged out. A full `loaded_entities` value comes from the public SDK vector. Per-type, dimension and occupancy counts may be partial, as indicated by `complete` and `omitted_type_observations`. There is no listener or Manager dependency.
