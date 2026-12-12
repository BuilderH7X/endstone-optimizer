# Original benchmark Behavior Packs

Generate installable pack directories with Python 3.11+.

```sh
python benchmarks/tools/packs.py runs/generated-packs
```

The generator emits manifests, scripts, isolated namespaces, reproducible UUIDs and pack checksums. Custom entity definitions are emitted for the AI and mixed variants. Source is kept in [the shared workload script](../pack/main.js) and [generator](../tools/packs.py) so changes apply to every generated variant.

| Mode | Workload |
| --- | --- |
| Entity query | Unfiltered, type-filtered and two radius queries |
| Script computation | Deterministic 32-bit arithmetic with a checksum |
| Custom entity AI | Controlled spawning of a walk-capable custom entity |
| Block query | Repeated, sequential and distributed block reads |
| Scheduler stress | Deferred callback activity with a completion counter |
| Mixed workload | Entity and block calls, arithmetic and a custom entity |
| Dimension repeated, reused and multi | Paired same-dimension lookup/reference and independent multi-dimension lookup workloads |
| Phase 3 entity queries | Empty result, radius, bounding volume, moving centre and large result with deterministic result-length checksums |
| Phase 4 dimensions and entities | Reference equality, invalid identifiers and cardinality and uniqueness of query results |
| Phase 4 blocks and components | Loaded block type and position and durability component access |
| Phase 4 properties and items | Read/write/delete round trip, pack-scoped persistence and stand-alone item cloning |
| Phase 4 callbacks and mixed | Callback delivery and checksums. The portfolio rotates API modes and a custom mob pack. |

Use only an isolated server. The runner installs packs into individual world copies and restricts allowed script modules. Work starts via a server-origin script event and stops via a server event or a bounded timeout. Each generated pack has a distinct channel. Example commands for a bench console are `scriptevent eobench:script_computation_01 start 8 2400` and `scriptevent eobench:script_computation_01 stop`.
