# Native engine capabilities

| Candidate | Verified stock path | Missing interface for acceleration |
| --- | --- | --- |
| Chunk generation and load | Seeded headless regions and public enumeration after load | Request scheduling, stable chunk revisions and owned preparation data. The pin has no asynchronous public chunk loader. |
| Block access | Live owner-thread lookup, mutation observed through public API | Immutable snapshot acquisition plus unload, revision and block mutation contracts |
| Chunk publication | Existing server path | Per-recipient representation key and ordered publish seam with current revision verification |
| World storage | Ordinary save and saved-world restart | Engine-owned preparation, durability and completion contract |
| Script API | JavaScript benchmark and public C++ adapters | Supported resolver and result conversion stages. The native adapter does not replace the Script API binding. |
| Actor changes and AI | Public observations and earlier lifecycle tests | Supported actor inputs, revision validation and deterministic main-thread application |
| Runtime workers | BDS settings and local per-thread CPU/profiler samples | Supported task submission with ownership, completion, cancellation and profiler correlation |

The stock plugin is sufficient for these observations and isolated native tests. A separate supported engine or loader development build is needed for the first engine-side timing and replacement experiment. Runtime identity alone cannot verify ABI or ownership. [Phase 4 boundary](script-native-boundaries.md) · [Phase 5 design](../architecture/native-engine-access.md)
