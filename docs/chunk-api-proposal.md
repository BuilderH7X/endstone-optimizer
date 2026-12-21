# Chunk generation and retention API proposal

The coordinate planner covers exact counts and circular or square radii. The Acceleration preview on Endstone 0.11.18 leaves runtime generation and RAM retention unavailable. The pinned SDK's chunk objects expose coordinates, level and dimension. Dimension can enumerate loaded chunks and query blocks. These observations provide neither a completion and persistence guarantee nor a retention lease. [Pinned Chunk header](https://raw.githubusercontent.com/EndstoneMC/endstone/d90d27a2add4991c5fd24c6440bf80f3bedc92e5/include/endstone/level/chunk.h) · [Pinned Dimension header](https://raw.githubusercontent.com/EndstoneMC/endstone/d90d27a2add4991c5fd24c6440bf80f3bedc92e5/include/endstone/level/dimension.h)

The open upstream change proposes asynchronous lookup, load with optional generation, force-loading and plugin tickets. It is outside the 0.11.18 SDK. The proposed public headers expose no durable-save fence or explicit non-ticking lease. Verify the released API's cancellation and lifetime semantics before adopting it. Force-loaded or ticking chunks do not meet the proposed non-ticking residency contract. [Endstone roadmap](https://github.com/EndstoneMC/endstone/blob/main/ROADMAP.md) · [Chunk API proposal](https://github.com/EndstoneMC/endstone/pull/527)

## Proposed generation and save contract

- Submit stable world and dimension identifiers, chunk coordinates and an explicit request to load existing terrain or generate missing terrain. Return an opaque request ID and reject unavailable dimensions, unsupported runtimes and exhausted quotas before scheduling.
- Report queued, complete, cancelled and failed outcomes. Distinguish readable terrain from generation completion. Use the existing engine scheduler and keep live world handles on their documented owning thread.
- Expose a separate durable-save fence. Complete it after the standard world storage path acknowledges the requested chunks and the relevant dependencies. Document the exact crash guarantee and the errors it can report.
- Distinguish stored terrain, metadata-only finalization and deferred regeneration. On BDS 1.26.71.1, native save submission can leave a finalized-state record with no terrain payload. Repeated block samples after restart can also match with no stored per-chunk records. [Persistence control results](https://github.com/BuilderH7X/endstone-optimizer/blob/codex/v1.1.0-acceleration/docs/chunk-persistence.md)
- Bound each caller's queued requests and in-flight work. Let normal player work take priority. Define cancellation, plugin-disable and world-close behavior, including when callbacks can still arrive.
- Check deterministic coordinate bounds, saved marker reopening, cancellation while queued or in flight, and matching world identity before any job resumes.

## Proposed non-ticking residency contract

- Return a move-only lease for an already generated chunk. Specify that holding the lease grants residency and keeps default simulation, actor ticking, neighbor activation and client delivery rules intact.
- Keep the lease separate from generation. Report a missing or unloaded chunk, memory pressure, unavailable dimension or unsupported behavior explicitly.
- Specify idempotent release, automatic release on plugin disable or world close, revocation on pressure, and notification before cached observation becomes invalid.
- Expose retained chunk counts and bytes with accounting scope. Distinguish exclusively retained bytes from storage shared with gameplay. Expose pressure evictions separately from normal lease expiry.
- Test repeated access near and far from active players, watchdog and tick behavior, world and dimension teardown, and pressure recovery. Use committed-world readback and actor tick counters to validate the guarantee.

Optimizer can adopt these capabilities through a future supported SDK upgrade. Its persisted planner output and native ABI remain independent of these proposed interfaces.
