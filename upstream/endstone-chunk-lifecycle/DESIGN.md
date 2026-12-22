# Upstream Endstone Contribution Package: `IChunkLifecycleApi` (Draft — Not Submitted)

> **Status:** Hardened local draft package — **do NOT submit publicly without owner approval.**
>
> **Target repository:** `EndstoneMC/endstone` (live verified `2026-12-22`: latest official release is `v0.11.18` published `2026-12-16T22:48:32Z`; open [PR #527](https://github.com/EndstoneMC/endstone/pull/527) remains `state=open`, `merged=False`, HEAD `2572cd304b5ca2d094e02a1b2f969f7632ea44f6`, updated `2026-12-01T12:05:07Z`, 1 comment from `codecov[bot]` only).

## 1. Contents & Verification Boundary

| Artifact | Status | What It Proves (and Does NOT Prove) |
| --- | --- | --- |
| [`include/endstone/level/chunk_lifecycle.h`](include/endstone/level/chunk_lifecycle.h) | Proposed contract | Public C++20 SDK header (`Apache-2.0`, zero BDS internal headers, zero private storage encodings). |
| [`tests/chunk_lifecycle_contract_test.cpp`](tests/chunk_lifecycle_contract_test.cpp) | Implemented (16 tests, CTest `optimizer-upstream-chunk-api`) | Validates API semantics against a **deterministic in-memory reference model only**. Does **NOT** prove real BDS storage durability or terrain persistence. |
| Real BDS runtime acceptance suite | **Not yet implemented** (requires upstream engine hooks) | Required before any claim of real pregeneration persistence (Gate B). |

## 2. Hardened Design Resolutions (Review Pass)

### A. World & Dimension Ownership
- Each `IChunkLifecycleApi` instance is **strictly dimension-scoped**, retrieved via proposed:
  ```cpp
  IChunkLifecycleApi *Dimension::getChunkLifecycleApi(); // nullptr when unsupported
  ```
- `IChunkLifecycleApi` exposes `getWorldName()` and `getDimensionName()`.
- Every `ChunkRequestResult`, `ChunkSaveEntry`, `ChunkSaveReceipt`, `ChunkResidencyLease`, and `ChunkResidencyStats` carries `dimension_name`, eliminating cross-dimension ambiguity for identical `(x, z)` coordinates.

### B. Per-Chunk Persistence Receipts & Durability Ladder
- Replaced aggregate counters with deduplicated per-chunk `ChunkSaveEntry` records inside `ChunkSaveReceipt`.
- **Duplicate coordinates** are deterministically deduplicated so a single chunk cannot inflate verified counts.
- **Empty coordinate requests** are rejected upfront (`empty_coordinates`), and `ChunkSaveReceipt::allTerrainVerified()` returns `false` on empty receipts.
- Defined an explicit `ChunkDurabilityLevel` ladder:
  1. `Accepted` — validated on server thread
  2. `Queued` — enqueued onto an internal save queue (**not** persisted)
  3. `StorageAcknowledged` — storage layer acknowledged receiving the write
  4. `DatabaseCommitted` — database commit completed (survives clean shutdown)
  5. `CrashDurable` — synced to survive sudden power loss (**never** claimed unless guaranteed by backend)
- `allTerrainVerified()` requires `!entries.empty()`, `status == Completed`, `achieved_durability >= DatabaseCommitted`, and **every** entry having `outcome == VerifiedTerrainStored && terrain_verified && durability >= DatabaseCommitted`.
- Private Bedrock storage encodings (for example, the `0x36` metadata-record finding documented in `docs/chunk-persistence.md`) are kept **strictly outside** the public header.

### C. Chunk Origin vs. Memory Residency
- `ChunkRequestResult` includes `bool was_already_resident`.
- `ChunkLoadOrigin` describes **terrain provenance**, not memory presence:
  - A repeated request for an already-resident chunk with `Unknown` provenance **MUST remain `Unknown`** (never silently upgraded to `LoadedFromStorage`).
  - Matching block reads or memory presence alone never establish `LoadedFromStorage`.
  - Metadata-without-terrain followed by regeneration reports `MetadataOnlyRegenerated`.

### D. Non-Ticking Residency Guarantees
A `ChunkResidencyLease` MUST NOT create a ticking area and MUST NOT enable or alter:
1. Actor ticking
2. Block entity ticking
3. Random block ticks
4. Neighbor simulation
5. Natural entity spawning
6. Client chunk delivery

If a backend cannot guarantee **all six** invariants, `supportsNonTickingLease()` MUST return `false`.

### E. Plugin Lifecycle, Deferred Exactly-Once Callbacks & Host Split
- **Removed `onWorldClosing()` from public `IChunkLifecycleApi`.** Internal host lifecycle notifications live in `endstone::detail::IChunkLifecycleHost` (`onPluginDisabled(Plugin &)`, `onWorldClosing()`), invoked only by Endstone's runtime.
- Callbacks are **always deferred** (never synchronous inside `requestChunk`, `flushChunkSaveFence`, or `cancelRequest`), **server-thread dispatched**, and **reentrancy-safe**.
- Every accepted request receives **exactly one** terminal outcome unless its plugin is disabled first (in which case pending callbacks are dropped and zero callbacks run into the unloaded plugin).
- Queued cancellation delivers `Cancelled`; running cancellation is best-effort and delivers either `Cancelled` or `Completed`, never both.

### F. Independent Capability Fail-Closed Reporting
`supportsOriginWitness()`, `supportsDurableSaveFence()`, `supportsNonTickingLease()`, and `maxSupportedDurability()` are queried independently. Unsupported capabilities fail closed without faking support.

## 3. Compatibility & Acceleration Separation
- **Zero breaking changes** to `Dimension`, `Level`, `Chunk`, or `Scheduler` on `Endstone 0.11.18`.
- **Complements PR #527** (`2572cd30`, targeting `1.26.45` scheduling); adds provenance, durable-save verification, and non-ticking residency contracts PR #527 does not provide.
- **Acceleration research kept strictly separate:**
  - `NativeObserverExtension` chunk-refresh gating (`30.6–37.2 µs` self-overhead) = **instrumentation efficiency**.
  - Single-pass `level->getActors()` grouping (`4.8 µs` vs. `9.9 µs` in a 5-observation microbenchmark) = **Endstone C++ SDK collection efficiency** (not an overall server speedup).
  - **BDS engine acceleration (Gate A)** and **verified spawn-centered pregeneration (Gate B)** both remain **OPEN**.

## 4. Separate Real-Server Acceptance Tests (Upstream Requirement)
When upstream BDS hooks land, the real-server test suite must verify on an unmodified disposable world (no artificial block edits, no direct LevelDB writes):
1. Fresh generation of unmodified `(-128, -128)` → `Completed` + `GeneratedFresh`.
2. `flushChunkSaveFence` → `allTerrainVerified() == true` at `DatabaseCommitted` or stronger, corroborated by offline LevelDB inspection.
3. Graceful shutdown with zero dangling leases.
4. Separate-process reopen with `allow_generate = false` → `Completed` + `LoadedFromStorage` (`was_already_resident == false`).
5. Metadata-only control fixture → `MetadataOnlyNoTerrain` and `allTerrainVerified() == false`.
6. Safe rejection when `allow_generate = false` on a missing chunk.
7. Non-ticking lease verification (zero actor ticks / block entity ticks / random ticks / client delivery) and clean teardown on disable/close/pressure.

## 5. Open Questions for Endstone Maintainers
1. Should `getChunkLifecycleApi()` live on `Dimension` (returning `nullptr` when unsupported) or as an optional capability accessor on `Server`/`Level`?
2. Does upstream prefer keeping `detail::IChunkLifecycleHost` internal to `endstone::core` rather than shipping it in a public header?
3. What is the realistic maximum `ChunkDurabilityLevel` BDS's LevelDB storage wrapper can guarantee (`DatabaseCommitted` vs. `CrashDurable`)?
4. Should `ChunkRequestResult` expose an asynchronous `std::future`/coroutine adapter in addition to deferred callbacks, matching PR #527's style?
5. Should the 3 low-risk Endstone C++ SDK collection improvements (`EndstoneDimension::getActors()`, `EndstoneLevel::getActors()` `reserve()`, `Dimension::getLoadedChunkCount()`) be tracked in a separate standalone PR?
