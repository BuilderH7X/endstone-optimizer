# Upstream Endstone Chunk API Draft (Not Submitted)

> **Status:** Hardened local draft package — **do NOT submit publicly without owner approval.**
>
> **Full package:** [`upstream/endstone-chunk-lifecycle/`](../upstream/endstone-chunk-lifecycle/DESIGN.md)
> - Public header: [`chunk_lifecycle.h`](../upstream/endstone-chunk-lifecycle/include/endstone/level/chunk_lifecycle.h)
> - In-memory contract tests (16 tests, CTest `optimizer-upstream-chunk-api`): [`chunk_lifecycle_contract_test.cpp`](../upstream/endstone-chunk-lifecycle/tests/chunk_lifecycle_contract_test.cpp)
>
> **Live upstream status (verified `2026-12-22`):** Latest official release `v0.11.18` (`2026-12-16`); [PR #527](https://github.com/EndstoneMC/endstone/pull/527) remains `open` (`merged=False`, HEAD `2572cd304b5ca2d094e02a1b2f969f7632ea44f6`, 1 `codecov[bot]` comment only).

## 1. Summary of Proposed Surface

Each `IChunkLifecycleApi` instance is **dimension-scoped** via proposed `Dimension::getChunkLifecycleApi()` (returns `nullptr` when unsupported) and exposes `getWorldName()`, `getDimensionName()`, independent `supports*()` capability queries, and `maxSupportedDurability()`.

| Type | Role | Key Hardened Guarantee |
| --- | --- | --- |
| `ChunkLoadOrigin` | Terrain provenance enum | Already-resident `Unknown` origin never silently upgrades to `LoadedFromStorage`. |
| `ChunkDurabilityLevel` | Explicit persistence strength | Separates `Accepted` / `Queued` / `StorageAcknowledged` / `DatabaseCommitted` / `CrashDurable`. |
| `ChunkSaveEntry` / `ChunkSaveReceipt` | Deduplicated per-chunk receipt | Duplicate coords deduplicated; empty requests rejected; `allTerrainVerified()` requires `>= DatabaseCommitted` for every entry. |
| `ChunkResidencyLease` | Move-only RAII non-ticking hold | Six non-ticking invariants (no actor, block-entity, random, neighbor, spawning, or client-delivery side effects). |
| `detail::IChunkLifecycleHost` | Internal host lifecycle | `onWorldClosing()` and `onPluginDisabled(Plugin &)` moved out of the public plugin-facing interface. |

## 2. Exact `v0.11.18` Symbol Gaps

Direct inspection of `src/bedrock/symbols/windows.h` and `src/bedrock/symbols/linux.h` at `d90d27a2add4991c5fd24c6440bf80f3bedc92e5` confirms:
- Present: scheduling (`checkAndLaunchChunkGenerationTasks`, `enqueueChunkForProcessing`, `_createChunkBuildOrderPolicy`), ticking/autosave (`tickImpl`, `getRandomChunk`), and network publishing (`sendQueuedChunks`, `_sendQueuedChunk`, `_updateChunkPublisherView`).
- **Absent:** `DBChunkStorage` / `loadChunk` / `createNewChunk` origin witness, `LevelChunk::serialize`, and any durable-save completion fence.

Research evidence on private Bedrock storage encodings (such as `0x36` metadata-only records) stays strictly in [chunk-persistence.md](chunk-persistence.md) and out of the public SDK header.

## 3. Gate Status

- **Gate A (BDS engine acceleration):** **OPEN** (keep instrumentation efficiency and Endstone C++ SDK collection efficiency strictly separate from BDS engine acceleration).
- **Gate B (spawn-centered pregeneration with verified persistence):** **OPEN** (16 in-memory tests validate API contract semantics only; real-server acceptance requires upstream hooks).
