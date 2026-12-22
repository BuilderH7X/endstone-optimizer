# Upstream Endstone Chunk API Draft (Not Submitted)

> **Status:** Final reviewed local draft — an Endstone GitHub Discussion is already open. **Do NOT open another Discussion, issue, or PR without owner approval.**
>
> **Full package:** [`upstream/endstone-chunk-lifecycle/`](../upstream/endstone-chunk-lifecycle/DESIGN.md)
> - Public SDK header: [`include/endstone/level/chunk_lifecycle.h`](../upstream/endstone-chunk-lifecycle/include/endstone/level/chunk_lifecycle.h)
> - Internal host header: [`src/endstone/core/level/chunk_lifecycle_host.h`](../upstream/endstone-chunk-lifecycle/src/endstone/core/level/chunk_lifecycle_host.h)
> - Tier 1 in-memory contract tests (20 tests, CTest `optimizer-upstream-chunk-api`): [`chunk_lifecycle_contract_test.cpp`](../upstream/endstone-chunk-lifecycle/tests/chunk_lifecycle_contract_test.cpp)
>
> **Live upstream status (`2026-12-22`):** Latest official release `v0.11.18` (`2026-12-16`); [PR #527](https://github.com/EndstoneMC/endstone/pull/527) remains `open` (`merged=False`, HEAD `2572cd304b5ca2d094e02a1b2f969f7632ea44f6`, 1 `codecov[bot]` comment only).

## Summary of Final Hardened Guarantees

- **Strict public/internal split:** `IChunkLifecycleHost` moved out of the public header into `endstone::core` under `src/endstone/core/level/chunk_lifecycle_host.h`.
- **Ownership identity & safe string returns:** `Dimension &getDimension() const` provides exact in-process identity; `getWorldName()`, `getDimensionName()`, and `ChunkResidencyLease::getDimensionName()` return `std::string` by value matching Endstone conventions.
- **Honest durability semantics:** `ChunkDurabilityLevel` separates `Accepted`, `Queued`, `StorageWriteAcknowledged`, `CleanShutdownVerified`, and `PowerLossDurable`. `allTerrainVerified(min_durability = CleanShutdownVerified)` rejects floors weaker than `StorageWriteAcknowledged`.
- **Unified save-fence callback safety:** Added `cancelSaveFence()`; running storage writes never abort mid-write, callbacks are deferred/reentrancy-safe/exactly-once, and disabled plugins receive zero callbacks.
- **Private storage details kept out of public API:** `0x36` metadata-record research remains strictly in [chunk-persistence.md](chunk-persistence.md).
- **Mandatory release gates:** **Gate A** and **Gate B** both remain **OPEN**.
