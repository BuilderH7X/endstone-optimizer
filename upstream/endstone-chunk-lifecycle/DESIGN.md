# Upstream Endstone Contribution Package: `IChunkLifecycleApi` (Draft — Not Submitted)

> **Status:** Final reviewed draft package — an Endstone GitHub Discussion has already been opened by the project owner. **Do NOT create another Discussion, issue, or PR, and do NOT submit any public message without owner approval.**
>
> **Target repository:** `EndstoneMC/endstone` (live verified `2026-12-22`: latest official release `v0.11.18` published `2026-12-16T22:48:32Z`; open [PR #527](https://github.com/EndstoneMC/endstone/pull/527) remains `state=open`, `merged=False`, HEAD `2572cd304b5ca2d094e02a1b2f969f7632ea44f6`, 1 `codecov[bot]` comment only).

## 1. Layout (Mirrors Endstone's Actual Separation)

| File | Visibility | Role |
| --- | --- | --- |
| [`include/endstone/level/chunk_lifecycle.h`](include/endstone/level/chunk_lifecycle.h) | Public SDK (`namespace endstone`) | Plugin-facing C++20 contract (`Apache-2.0`, zero BDS internals, zero `core` types, zero private storage encodings). |
| [`src/endstone/core/level/chunk_lifecycle_host.h`](src/endstone/core/level/chunk_lifecycle_host.h) | Internal (`namespace endstone::core`) | Implementation-only host-lifecycle hooks (`onPluginDisabled`, `onWorldClosing`), mirroring `src/endstone/core/level/dimension.h` and `level.h`. Plugins never include it. |
| [`tests/chunk_lifecycle_contract_test.cpp`](tests/chunk_lifecycle_contract_test.cpp) | Tier 1 (CTest `optimizer-upstream-chunk-api`) | 20 deterministic **in-memory** contract tests. |

## 2. Three-Tier Verification Boundary

1. **Tier 1 — In-memory contract tests (implemented, 20/20):** Verify API semantics (thread affinity, identity, deduplication, durability floors, deferred exactly-once callbacks, running-save completion safety, plugin disable, world close, lease RAII/move semantics). **Do NOT prove real BDS storage durability.**
2. **Tier 2 — Endstone integration tests (future upstream):** Verify plugin-loader lifecycle hooks, `Dimension::getChunkLifecycleApi()` acquisition, and Python/C++ bindings inside Endstone's runtime.
3. **Tier 3 — Real BDS storage & persistence acceptance tests (future upstream):** Verify unmodified single chunk `(-128, -128)` → `GeneratedFresh` → durable save fence → offline LevelDB terrain payload check → graceful shutdown → separate-process reopen with `allow_generate = false` → `LoadedFromStorage` (`was_already_resident == false`), plus metadata-only rejection and non-ticking lease verification.

## 3. Final Review Resolutions

### A. Internal Host Interface Separation
Removed `namespace detail` / `IChunkLifecycleHost` completely from the public header and moved it to [`src/endstone/core/level/chunk_lifecycle_host.h`](src/endstone/core/level/chunk_lifecycle_host.h) under `namespace endstone::core`, matching Endstone's established `include/endstone/` vs. `src/endstone/core/` layout.

### B. Stable World & Dimension Identity + Safe String Lifetimes
- Added `Dimension &getDimension() const` on `IChunkLifecycleApi` (matching `Chunk::getDimension()`), guaranteeing exact **in-process** dimension identity by object ownership (`&api.getDimension() == &dim`).
- Changed `getWorldName()`, `getDimensionName()`, and `ChunkResidencyLease::getDimensionName()` from `std::string_view` to **`std::string` by value**, matching `Level::getName()` and `Dimension::getName()` and eliminating dangling `string_view` lifetimes.
- Explicitly documented that `world_name` and `dimension_name` are descriptive labels, not globally unique cross-process UUIDs. (Endstone `0.11.18` does not define a canonical opaque cross-process world UUID in `Level`.)

### C. Honest Durability Semantics (Grounded in `ChunkSource` Audit)
Direct inspection of `src/bedrock/world/level/chunk/chunk_source.h` in `0.11.18` shows `saveLiveChunk`, `flushPendingDiscardedChunkWrites`, `flushThreadBatch`, and `isChunkSaved` — none expose a LevelDB commit barrier or `fsync` completion signal. `ChunkDurabilityLevel` therefore separates:
- `Accepted` — validated on server thread (not queued)
- `Queued` — enqueued onto an internal save queue (not written)
- `StorageWriteAcknowledged` — active database handle acknowledged write (process-termination/power-loss survival **not** guaranteed)
- `CleanShutdownVerified` — commit/flush barrier expected to survive normal graceful shutdown (report **only** if backend exposes such a barrier)
- `PowerLossDurable` — explicit synchronous flush/`fsync` to non-volatile media (report **only** if backend enforces it)

`ChunkSaveReceipt::allTerrainVerified(min_durability = CleanShutdownVerified)` rejects any `min_durability < StorageWriteAcknowledged`, empty receipts, non-`Completed` statuses, or any entry missing `VerifiedTerrainStored && terrain_verified && durability >= min_durability`.

### D. Unified Save-Fence & Request Callback Lifecycle
- Added `cancelSaveFence(Plugin &owner, std::uint64_t fence_id)` matching `cancelRequest`.
- Always deferred, server-thread dispatched, reentrancy-safe, and **exactly-once** terminal callback for every accepted `request_id` / `fence_id` (unless the plugin disables first).
- Queued save fences can be cancelled before storage submission (`Cancelled`, zero write executed).
- **Already-running storage writes are never forcibly aborted mid-write.** They finish safely inside the engine; disabled plugins receive **zero** callbacks while enabled plugins receive exactly one terminal receipt.
- During `core::IChunkLifecycleHost::onWorldClosing()`, unstarted fences fail with `FailedWorldClosing`, running writes finish safely, and disabled plugins receive zero callbacks.

## 4. Remaining Questions for Endstone Maintainers
1. Should `getChunkLifecycleApi()` live on `Dimension` (returning `nullptr` when unsupported) or on `Level`/`Server`?
2. Does Endstone want a canonical opaque cross-process world identifier (e.g. persistent level ID/UUID) beyond `Level::getName()`?
3. What highest `ChunkDurabilityLevel` can Endstone's BDS storage layer honestly expose (`StorageWriteAcknowledged` vs. `CleanShutdownVerified` vs. `PowerLossDurable`)?
4. Should `IChunkLifecycleApi` expose a `std::future`/coroutine adapter matching PR #527?
5. Should the 3 low-risk Endstone C++ SDK collection fixes (`EndstoneDimension::getActors()`, `EndstoneLevel::getActors()` `reserve()`, `Dimension::getLoadedChunkCount()`) be tracked separately?

## 5. Gate Status & Acceleration Separation
- **Instrumentation efficiency** (`NativeObserverExtension` gating: `30.6–37.2 µs` self-overhead), **Endstone C++ SDK collection efficiency** (single-pass `level->getActors()` microbenchmark: `4.8 µs` vs. `9.9 µs`), and **BDS engine acceleration** remain strictly separate.
- **Gate A (BDS engine acceleration):** **OPEN**
- **Gate B (spawn-centered pregeneration with verified persistence):** **OPEN**
