# Upstream Endstone Chunk API Draft (Not Submitted)

> **Status:** Complete local draft package (not submitted publicly — **do not submit without owner approval.**)
>
> **Full package:** [`upstream/endstone-chunk-lifecycle/`](../upstream/endstone-chunk-lifecycle/DESIGN.md) — includes the Endstone-style public header [`chunk_lifecycle.h`](../upstream/endstone-chunk-lifecycle/include/endstone/level/chunk_lifecycle.h), contract test suite [`chunk_lifecycle_contract_test.cpp`](../upstream/endstone-chunk-lifecycle/tests/chunk_lifecycle_contract_test.cpp) (CTest target `optimizer-upstream-chunk-api`, 8 invariants), implementation boundary design, compatibility analysis, and runtime acceptance spec.
>
> **Target upstream:** `EndstoneMC/endstone` (building on open [PR #527](https://github.com/EndstoneMC/endstone/pull/527) at `2572cd304b5ca2d094e02a1b2f969f7632ea44f6`)
>
> **Audited pinned baseline:** Endstone `v0.11.18` (`d90d27a2add4991c5fd24c6440bf80f3bedc92e5`), BDS `1.26.71.1` (Win64 build `54583804`, Linux x86-64 build `54583820`)

## 1. Summary

Endstone Optimizer's chunk pregeneration workflow can deterministically plan coordinates, but on Endstone `0.11.18` it cannot safely implement durable, verifiable spawn-centered pregeneration or non-ticking chunk residency because the required lifecycle and persistence boundaries are absent from both the public SDK headers and the pinned symbol manifests.

This draft proposes a minimal, upstream-compatible extension to the design in PR #527 so plugins can distinguish:

1. **Scoped request & ownership** (load-existing vs. generate-missing with explicit cancellation and budget),
2. **Generation completion** (distinct from `ChunkState::Loaded` or block readability),
3. **Terrain-origin witness** (loaded from stored terrain vs. newly generated vs. metadata-only),
4. **Durable-save completion fence** (distinct from `saveLiveChunk` / `ILevel::save` call return), and
5. **Non-ticking residency lease** (distinct from ticking areas / force-loading).

## 2. Exact Symbol & API Gaps Verified in `v0.11.18`

Direct inspection of `src/bedrock/symbols/windows.h` and `src/bedrock/symbols/linux.h` at `d90d27a2add4991c5fd24c6440bf80f3bedc92e5` shows the following chunk-related symbols:

| Category | Present in `v0.11.18` | Exact Symbol Names |
| --- | :---: | --- |
| Generation scheduling | Yes | `ChunkSource::checkAndLaunchChunkGenerationTasks`, `LevelChunkBuilderData::enqueueChunkForProcessing`, `Dimension::_createChunkBuildOrderPolicy` |
| Ticking / autosave cursor | Yes | `LevelChunk::tickImpl`, `MainChunkSource::getRandomChunk` |
| Network transmission | Yes | `NetworkChunkPublisher::sendQueuedChunks`, `NetworkChunkPublisher::_sendQueuedChunk`, `ServerPlayer::_updateChunkPublisherView` |
| Storage load origin (`DBChunkStorage` / `loadChunk` / `createNewChunk`) | **No** | Zero matching entries in `windows.h` or `linux.h` |
| Chunk serialization (`LevelChunk::serialize`) | **No** | Zero matching entries in `windows.h` or `linux.h` |
| Save completion (`saveLiveChunk` completion callback / pending-save fence) | **No** | Zero matching entries in `windows.h` or `linux.h` |

### Why PR #527 Alone Is Insufficient for Pre-generation Verification

PR #527 (`2572cd304b5ca2d094e02a1b2f969f7632ea44f6`) targets an older BDS `1.26.45` layout and proposes asynchronous lookup, load-with-optional-generation, force-loading, and plugin tickets. That addresses scheduling, **not** the three verification gaps reproduced on BDS `1.26.71.1`:

- Calling `saveLiveChunk` on a loaded, ticking target column produced a `0x36` `FinalizedState=2` metadata record in **95 of 100** columns with **zero** terrain subchunk payloads (`docs/chunk-persistence.md`).
- Calling `ILevel::save` returned synchronously on the server thread while producing **zero** records for the unmodified target column and exposing no pending-save count or completion fence.
- Separate-process block readback matched four fixed heights even when the stopped LevelDB contained **zero** records for that coordinate, proving readback alone cannot distinguish loaded terrain from transparent regeneration.

## 3. Minimal Proposed C++20 SDK Extension

```cpp
namespace endstone {

enum class ChunkLoadOrigin : std::uint8_t {
    Unknown,
    LoadedFromStorage,      // Deserialized from existing terrain payload in world DB
    GeneratedFresh,         // Newly generated during this process lifetime
    MetadataOnlyRegenerated // FinalizedState existed without terrain payload; terrain regenerated
};

enum class ChunkTaskStatus : std::uint8_t {
    Queued,
    Running,
    Completed,
    Cancelled,
    FailedUnsupported,
    FailedDimensionUnavailable,
    FailedQuotaExceeded,
    FailedStorageError,
};

struct ChunkRequestResult {
    std::uint64_t request_id = 0;
    int chunk_x = 0;
    int chunk_z = 0;
    ChunkTaskStatus status = ChunkTaskStatus::Queued;
    ChunkLoadOrigin origin = ChunkLoadOrigin::Unknown;
    std::string detail;
};

struct ChunkSaveReceipt {
    std::uint64_t fence_id = 0;
    ChunkTaskStatus status = ChunkTaskStatus::Queued;
    std::size_t chunks_committed = 0;
    std::size_t terrain_payloads_written = 0;
    std::size_t metadata_only_records = 0;
};

// Move-only non-ticking residency handle.
// Must NOT enable actor ticking, random ticks, or neighbor simulation.
class ChunkResidencyLease {
public:
    virtual ~ChunkResidencyLease() = default;
    virtual int getX() const = 0;
    virtual int getZ() const = 0;
    virtual bool isValid() const = 0;
    virtual std::size_t estimatedExclusiveBytes() const = 0;
    virtual void release() = 0; // Idempotent
};

// Optional capability surface on Dimension / Level (fail-closed if unsupported).
class IChunkLifecycleApi {
public:
    virtual ~IChunkLifecycleApi() = default;
    virtual bool supportsOriginWitness() const = 0;
    virtual bool supportsDurableSaveFence() const = 0;
    virtual bool supportsNonTickingLease() const = 0;

    // 1. Scoped generation / load request (no hidden ticking area side effect).
    virtual std::uint64_t requestChunk(
        int chunk_x, int chunk_z, bool allow_generate,
        std::function<void(const ChunkRequestResult &)> on_complete) = 0;
    virtual bool cancelRequest(std::uint64_t request_id) = 0;

    // 2. Durable-save fence distinct from save submission.
    virtual std::uint64_t flushChunkSaveFence(
        std::span<const std::pair<int, int>> coords,
        std::function<void(const ChunkSaveReceipt &)> on_durable) = 0;

    // 3. Optional non-ticking residency lease for already-generated chunks.
    virtual std::unique_ptr<ChunkResidencyLease> acquireResidencyLease(
        int chunk_x, int chunk_z) = 0;
};

} // namespace endstone
```

## 4. Threading, Ownership & Cancellation Semantics

- All callbacks execute on the owning server thread unless explicitly documented otherwise.
- Request IDs and leases belong to the requesting plugin; plugin disable or world unload automatically cancels queued work and releases held leases before callback target destruction.
- Player-driven chunk requests take priority over plugin background requests via bounded per-plugin quotas.
- `ChunkSaveReceipt::terrain_payloads_written` must count actual serialized terrain payloads acknowledged by the world storage layer, never just `FinalizedState` markers.
- No existing BDS symbols are invented or assumed here; upstream Endstone maintainers would bind these surfaces to verified, version-specific storage/source hooks on supported builds (and return `false` / `FailedUnsupported` elsewhere).

## 5. Single-Chunk Acceptance Contract (Before Scaling Any Batch)

Before any batch pregeneration ladder runs above `N = 1`, a single unmodified target column must pass all seven gates:

1. **Request accepted** with deterministic world/dimension identity and no artificial block edits.
2. **Generation completion** reports `ChunkTaskStatus::Completed` and `ChunkLoadOrigin::GeneratedFresh`.
3. **Normal persistence** via `flushChunkSaveFence(...)` reports `chunks_committed == 1` and `terrain_payloads_written == 1`.
4. **Storage oracle verification** on a stopped copy of LevelDB confirms non-empty terrain payload records (not metadata-only `0x36`).
5. **Graceful shutdown** completes with zero errors or dangling leases.
6. **Separate-process reopen** requests the same coordinate with `allow_generate = false`.
7. **No-regeneration witness** reports `ChunkLoadOrigin::LoadedFromStorage` and matching stored payload hashes.

Until upstream exposes these contracts (or a verified supported source build implements them), Endstone Optimizer keeps Gate B strictly **OPEN** and reports `reopening_origin_unverified` for unmodified terrain.
