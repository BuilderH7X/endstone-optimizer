# Upstream Endstone Contribution Package: `IChunkLifecycleApi` (Draft — Not Submitted)

> **Status:** Complete local draft package — **do NOT submit publicly without owner approval.**
>
> **Target repository:** `EndstoneMC/endstone` (complements open [PR #527](https://github.com/EndstoneMC/endstone/pull/527) at `2572cd304b5ca2d094e02a1b2f969f7632ea44f6`)
>
> **Audited Endstone baseline:** `v0.11.18` (`d90d27a2add4991c5fd24c6440bf80f3bedc92e5`), BDS `1.26.71.1` (Win64 build `54583804`, Linux x86-64 build `54583820`)

## 1. Contents

- [`include/endstone/level/chunk_lifecycle.h`](include/endstone/level/chunk_lifecycle.h): Public C++20 SDK header following Endstone conventions (`Apache-2.0`, `namespace endstone`, `[[nodiscard]]`, `endstone::Result<T>`, `std::formatter`, `Plugin &owner` lifetime scoping matching `endstone::Scheduler`). Contains **zero** BDS internal headers or proprietary symbols.
- [`tests/chunk_lifecycle_contract_test.cpp`](tests/chunk_lifecycle_contract_test.cpp): Standalone C++20 contract test suite (wired into CTest as `optimizer-upstream-chunk-api`) validating all 8 lifecycle invariants against a deterministic in-memory reference model.
- This document: implementation boundary separation, runtime acceptance tests, compatibility analysis, and separate low-risk Endstone C++ collection improvements.

## 2. Explicit Separation: Public SDK Contract vs. BDS-Internal Implementation

| Capability | Public SDK Contract (`chunk_lifecycle.h`) | Required BDS-Internal Implementation (Upstream-Owned) | Present in `0.11.18`? |
| --- | --- | --- | :---: |
| Scoped request & cancellation | `requestChunk`, `cancelRequest`, `cancelAll` | Hooked scheduler queue respecting player chunk priority and bounded per-plugin quotas | Partial (`LevelChunkBuilderData` enqueue exists; PR #527 open for `1.26.45`) |
| Terrain-origin witness | `ChunkLoadOrigin` enum (`LoadedFromStorage`, `GeneratedFresh`, `MetadataOnlyRegenerated`) | Verified `DBChunkStorage` / `ChunkSource::loadChunk` / `ChunkSource::createNewChunk` hooks identifying whether a column loaded terrain payload vs. regenerated | **No** (zero bindings in `windows.h` / `linux.h`) |
| Durable-save fence | `flushChunkSaveFence` + `ChunkSaveReceipt` (`terrain_payloads_written`, `metadata_only_records`, `allTerrainDurable()`) | Storage-layer acknowledgement fired after `LevelChunk::serialize` commits terrain subchunk payloads to LevelDB (never merely when a save task is enqueued) | **No** (neither `saveLiveChunk` nor `ILevel::save` exposes completion or payload count) |
| Non-ticking residency lease | Move-only `ChunkResidencyLease` + `ChunkResidencyStats` | Separate non-ticking chunk hold decoupled from ticking areas, actor ticks, random ticks, and client delivery, with pressure eviction hook | **No** |
| Lifecycle safety | Server-thread check, `onWorldClosing()`, RAII release | Called from `ServerInstanceLifecycleListener::onServerThreadStopped` / plugin disable before unloading handlers | Yes (listener hook exists in `server_instance.cpp`) |

### Non-Negotiable Honesty Rules
- **Never** return `allTerrainDurable() == true` merely because a save call returned or a task was queued.
- **Never** report `ChunkLoadOrigin::LoadedFromStorage` merely because a chunk exists in memory or returned matching block reads (matching reads can follow transparent regeneration).
- **Never** count `FinalizedState=2` (`0x36`) metadata records as terrain payload persistence.

## 3. Compatibility Analysis (`Endstone 0.11.18` & PR #527)

- **Source & ABI compatibility:** Adding `chunk_lifecycle.h` as a new optional capability interface (`IChunkLifecycleApi`) introduces **zero breaking changes** to `endstone::Dimension`, `endstone::Level`, `endstone::Chunk`, or `endstone::Scheduler`. Existing plugins compiled against `0.11.18` continue working unchanged.
- **Relationship to PR #527 (`2572cd30`):** PR #527 targets the older BDS `1.26.45` layout and proposes asynchronous lookup, load-with-optional-generation, force-loading, and plugin tickets. That addresses **scheduling**, not **origin witness**, **durable-save completion**, or **non-ticking residency**. `IChunkLifecycleApi` can layer directly alongside PR #527 once updated for `1.26.71.1+`.
- **Fail-closed migration:** Runtimes lacking any required BDS-internal hook return `false` from the corresponding `supports*()` method and reject calls with `FailedUnsupported`.

## 4. Runtime Acceptance Test Specification (When Upstream Hooks Land)

On a disposable BDS world with zero artificial block edits and zero direct LevelDB writes:
1. Request unmodified target `(-128, -128)` with `allow_generate = true`; require `Completed` + `GeneratedFresh`.
2. Call `flushChunkSaveFence({{-128, -128}})`; require `allTerrainDurable() == true` (`chunks_committed == 1`, `terrain_payloads_written == 1`, `metadata_only_records == 0`).
3. Independently verify on a stopped copy of LevelDB that recognized terrain subchunk payloads exist with non-zero bytes.
4. Request `(-128, -128)` on a metadata-only (`0x36`) control fixture; verify `allTerrainDurable() == false`.
5. Shut down gracefully; confirm zero dangling leases or callbacks.
6. Reopen in a **separate process** with `allow_generate = false`; require `Completed` + `LoadedFromStorage` and matching payload hash.
7. Run off-thread call, quota overflow, plugin disable mid-flight, world close mid-flight, and memory-pressure eviction checks.

## 5. Independent Low-Risk Endstone `0.11.18` C++ SDK Collection Improvements

Auditing `src/endstone/core/level/dimension.cpp` and `level.cpp` at `d90d27a2` identified three genuine, self-contained **Endstone C++ / Python SDK** inefficiencies (note: these affect Endstone plugins — **not** BDS JavaScript Script API packs):

1. **`EndstoneDimension::getActors()` (`dimension.cpp:123–136`)**: Calls `level_.getActors()` (allocating & populating a vector of *every* actor in *every* dimension across the whole world), then filters by `&actor->getDimension() != this`. Filtering directly over `level_.getHandle().getUsers()` / `getEntities()` before constructing the return vector eliminates redundant cross-dimension `Actor*` wrapper lookups and copies.
2. **`EndstoneLevel::getActors()` (`level.cpp:56–75`)**: Builds `std::vector<Actor *> result` without `result.reserve(users.size() + entities.size())`, causing repeated geometric reallocations on large actor counts.
3. **`EndstoneDimension::getLoadedChunks()` (`dimension.cpp:86–98`)**: Allocates a `std::unique_ptr<EndstoneChunk>` on the heap for every loaded chunk even when a plugin only needs the count. Adding `Dimension::getLoadedChunkCount()` avoids O(N) heap allocations for telemetry/monitoring callers.
