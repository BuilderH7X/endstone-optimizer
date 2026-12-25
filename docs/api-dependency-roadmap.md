# Endstone API Dependency Roadmap

Endstone Optimizer v1.1.0 runs strictly on supported public Endstone SDK APIs. Eight engine-level optimization capabilities remain **API-blocked** and intentionally disabled. Zero undocumented ABI hooks, memory offsets, function detours, or unsafe engine pointers are used or planned.

This roadmap documents the exact API contracts required before each capability can move from research/blocked into production implementation.

## API Availability Legend

| Tag | Meaning |
| --- | --- |
| **API confirmed** | Exists in the verified Endstone `0.11.17` public SDK and is tested in production. |
| **API partially available** | A read/observation or partial boundary exists, but ownership, ordering, or mutation contracts required for optimization are missing. |
| **API absent** | No public Endstone SDK interface exists. |
| **API experimentally simulated** | Tested only in an isolated in-memory fixture or standalone microbenchmark; does **not** run against live BDS internals. |
| **API proposed upstream** | Documented as a draft upstream design (not implemented or merged in `EndstoneMC/endstone`). |

---

## 1. Native Entity-Query Replacement (`entity-query`)

1. **Intended purpose:** Replace repeated full-world actor traversals with indexed spatial/filter queries while preserving identical result membership and ordering.
2. **Current research & experimental status:** `snapshot-grid` is **research only** (`API experimentally simulated` in `tests/CoreTest.cpp` over immutable `EntityPoint` fixtures). Production `entity-query` is **unavailable**.
3. **Exact missing API:** Supported native query interception or indexed query execution API (`API absent`).
4. **Why existing public APIs are insufficient:** `Level::getActors()` and `Dimension::getActors()` return copied actor vectors (`API partially available` for observation only). They expose no query identity, spatial index invalidation events, or interceptor hook.
5. **Required ownership & lifetime guarantees:** Explicit actor validity handles/tokens, deterministic output container ownership, and clear invalidation on actor despawn or dimension transfer.
6. **Required threading guarantees:** Main/owner-thread execution unless immutable position snapshots are explicitly guaranteed by the host.
7. **Required correctness guarantees:** Byte-for-byte identical result ordering, exact radius/AABB boundary semantics, and consistent dimension filtering across all dimensions.
8. **Proposed public Endstone API contract:** A read-only `Dimension::queryActors(const ActorQueryFilter &filter)` API returning ordered actor references or stable handles backed by engine-maintained spatial buckets, with an explicit capability check.
9. **Required tests before integration:** Randomized ordered equivalence tests against `Dimension::getActors()`, spawn/despawn/dimension-transfer churn, boundary coordinate tests, and Script API parity checks.
10. **Acceptance criteria:** Zero ordering or membership mismatches across shadow validation on both Windows x64 and Linux x86-64, plus statistically significant paired median MSPT reduction under identical workload.

---

## 2. Parallel Chunk Processing (`chunk-work`)

1. **Intended purpose:** Offload read-only terrain analysis, light/height preparation, and chunk pre-processing onto bounded worker threads without touching live engine-owned chunks.
2. **Current research & experimental status:** **Unavailable** in production. An upstream contract draft (`IChunkLifecycleApi`) exists on the separate research branch `codex/v1.1.0-acceleration` (`API proposed upstream`, 20 in-memory contract tests only; **not** merged into Endstone).
3. **Exact missing API:** Immutable chunk snapshot acquisition, explicit non-ticking residency leases, and ordered result commitment (`API absent`).
4. **Why existing public APIs are insufficient:** Public `Dimension::getLoadedChunks()` (`API partially available`) only enumerates currently resident chunks on the owner thread. It provides no async generation request, no immutable snapshot clone, no save durability barrier, and no unload race protection.
5. **Required ownership & lifetime guarantees:** Ref-counted or move-only immutable snapshots detached from live chunk storage, plus RAII `ChunkResidencyLease` scoped to a `Dimension`.
6. **Required threading guarantees:** Owner-thread acquisition and commit; worker threads may read **only** immutable snapshots. All terminal callbacks must dispatch deferred, exactly-once, on the server thread (zero callbacks after plugin disable).
7. **Required correctness guarantees:** Unloaded or modified chunk revisions must be detected and rejected at commit time without corrupting live terrain. Durability levels must honestly distinguish `Queued`, `StorageWriteAcknowledged`, `CleanShutdownVerified`, and `PowerLossDurable`.
8. **Proposed public Endstone API contract:** `Dimension::getChunkLifecycleApi()` returning `IChunkLifecycleApi*` (nullable when unsupported), keeping internal host hooks (`onPluginDisabled`, `onWorldClosing`) strictly inside `endstone::core` (`API proposed upstream`).
9. **Required tests before integration:** In-memory contract tests, upstream loader lifecycle integration tests, and real BDS storage tests confirming offline LevelDB terrain persistence across separate-process restart.
10. **Acceptance criteria:** Real BDS persistence verification, zero data races under TSan, zero callbacks to disabled plugins, and measured wall-time/MSPT improvement over stock single-thread baselines.

---

## 3. Safe Chunk Publishing (`chunk-publishing`)

1. **Intended purpose:** Prepare and deduplicate outbound chunk network payloads without stalling the tick thread.
2. **Current research & experimental status:** **Unavailable** in production. Standalone codec microbenchmarks exist only as research (`API absent`).
3. **Exact missing API:** Per-recipient chunk representation key, packet preparation hook, and ordered publication commit interface (`API absent`).
4. **Why existing public APIs are insufficient:** Endstone exposes no public packet-batching or chunk-broadcast stage hooks. Manipulating raw BDS packet structs via guessed offsets would break immediately across patches and risk crashes/corruption.
5. **Required ownership & lifetime guarantees:** Immutable serialized buffer ownership per chunk revision, invalidated immediately on block mutation, subchunk edit, or recipient disconnect.
6. **Required threading guarantees:** Worker threads may compress/encode immutable byte buffers only; final enqueue to Bedrock networking must execute on the network/server owner thread in strict sequence order.
7. **Required correctness guarantees:** Exact client terrain parity, correct block-entity and lighting delivery, and proper handling of players changing dimensions or disconnecting mid-publish.
8. **Proposed public Endstone API contract:** A versioned chunk-publish callback/pipeline interface providing immutable payload views, recipient capability key, revision ID, and explicit commit/cancel semantics.
9. **Required tests before integration:** Connected Bedrock client visual/terrain verification, rapid dimension-switching stress tests, packet-drop/reconnect tests, and byte-level payload parity checks.
10. **Acceptance criteria:** Zero desyncs or client disconnects across sustained multiplayer tests on Windows and Linux, with measured CPU/bandwidth reduction.

---

## 4. Script API Dimension Resolver (`script-dimension`)

1. **Intended purpose:** Eliminate repeated native overhead from hot Script API calls such as `world.getDimension("overworld")`.
2. **Current research & experimental status:** **Unavailable** as a native runtime replacement (`API absent`). Source-level reuse inside an add-on fixture was demonstrated separately in Phase 9 (`~11.5%` median sampled MSPT drop in that specific fixture).
3. **Exact missing API:** Supported Script API dimension resolver extension point or caching contract (`API absent`).
4. **Why existing public APIs are insufficient:** The native plugin SDK cannot hook or intercept `@minecraft/server` QuickJS/Script API bindings directly (`API absent`).
5. **Required ownership & lifetime guarantees:** Canonical dimension identity tokens valid for the world lifetime, plus deterministic invalidation on world unload or dimension teardown.
6. **Required threading guarantees:** Strictly confined to the Script API/main server thread matching Bedrock's scripting execution model.
7. **Required correctness guarantees:** Exact error semantics for invalid dimension IDs, identical object identity (`===`) expected by JavaScript callers, and Script API version parity.
8. **Proposed public Endstone API contract:** An official resolver or memoization hook exposed by Endstone/BDS Script API integration that preserves exact JS object identity and error behavior.
9. **Required tests before integration:** Fixed-work multi-pack Script API benchmarks, invalid-ID exception parity tests, and world reload lifetime tests.
10. **Acceptance criteria:** Passing Script API contract tests and measurable median MSPT gain across unchanged third-party benchmark packs.

---

## 5. Script API Result Conversion (`script-result-conversion`)

1. **Intended purpose:** Reduce allocation and marshaling overhead when returning native collections (actors, blocks, entities) into Script API JavaScript contexts.
2. **Current research & experimental status:** **Unavailable** (`API absent`).
3. **Exact missing API:** Official Script API wrapper lifetime, pooling, and type-conversion contract (`API absent`).
4. **Why existing public APIs are insufficient:** Script wrapper creation and garbage-collection handles live behind proprietary Bedrock scripting boundaries unavailable to Endstone plugins.
5. **Required ownership & lifetime guarantees:** Safe JS wrapper invalidation when underlying native objects despawn or unload, with zero dangling pointers or use-after-free.
6. **Required threading guarantees:** Single-threaded execution bound to the Script API runtime context.
7. **Required correctness guarantees:** Exact type checking, prototype identity, property visibility, and exception propagation across Script API versions.
8. **Proposed public Endstone API contract:** Opt-in host-managed conversion API with documented wrapper reuse rules, version negotiation, and explicit invalidation signals.
9. **Required tests before integration:** Multi-version Script API regression suite, GC stress tests under high actor churn, and invalid-handle access checks.
10. **Acceptance criteria:** Zero crashes or stale-reference reads under ASan/stress tests and verified end-to-end marshaling speedup.

---

## 6. Collision Optimization (`collision`)

1. **Intended purpose:** Accelerate broad-phase and narrow-phase entity/block collision evaluation during dense entity scenes.
2. **Current research & experimental status:** **Unavailable** (`API absent`).
3. **Exact missing API:** Supported broad-phase and narrow-phase collision boundaries with deterministic replacement semantics (`API absent`).
4. **Why existing public APIs are insufficient:** Endstone exposes no collision solver hooks, bounding-box query callbacks, or physics tick interception (`API absent`).
5. **Required ownership & lifetime guarantees:** Immutable read-only collider snapshots for any candidate spatial index, plus explicit entity lifecycle tracking for dynamic AABBs.
6. **Required threading guarantees:** Deterministic owner-thread physics application; any parallel candidate gathering must use immutable snapshots and deterministic merge ordering.
7. **Required correctness guarantees:** Bit-identical movement resolution, push order, block collision response, and redstone/farm behavior relative to stock BDS.
8. **Proposed public Endstone API contract:** Read-only collision observation telemetry first, followed by a versioned broad-phase query provider interface with strict fallback to vanilla collision on any mismatch.
9. **Required tests before integration:** Dense mob/player collision parity fixtures, entity pushing/boat/minecart tests, piston/redstone contraption tests, and deterministic replay checks.
10. **Acceptance criteria:** Zero physics divergence on verified test worlds and significant MSPT reduction in dense-entity scenarios.

---

## 7. AI Optimization (`ai`)

1. **Intended purpose:** Reduce tick-thread cost from mob goal selection, target scanning, and sensing without altering observable mob behavior.
2. **Current research & experimental status:** **Unavailable** (`API absent`).
3. **Exact missing API:** Public AI goal/target scheduling and inspection APIs (`API absent`).
4. **Why existing public APIs are insufficient:** Endstone provides no public access to Bedrock's internal goal selector, target sensor queues, or AI tick budgets (`API absent`).
5. **Required ownership & lifetime guarantees:** Stable mob/target handle ownership across despawn, death, chunk unload, and dimension change.
6. **Required threading guarantees:** Decision application must remain on the owner thread; any off-thread scoring must operate on immutable observation snapshots and validate state freshness before applying.
7. **Required correctness guarantees:** Unchanged mob reaction timing, aggro transfer, breeding, path target selection, and despawn rules.
8. **Proposed public Endstone API contract:** Per-goal timing observation API first, then a scoped opt-in AI scheduling policy contract honoring mob-state invalidation.
9. **Required tests before integration:** Hostile/passive mob farm parity, villager trading/workstation tests, aggro reaction timing checks, and long-duration soak runs.
10. **Acceptance criteria:** Verified gameplay parity plus measured MSPT savings on high-mob-count worlds.

---

## 8. Pathfinding Optimization (`pathfinding`)

1. **Intended purpose:** Cache or offload bounded navigation path queries for mobs during heavy terrain or farm activity.
2. **Current research & experimental status:** **Unavailable** (`API absent`).
3. **Exact missing API:** Navigation request submission, immutable terrain snapshot validity, capability invalidation, and cancellation contracts (`API absent`).
4. **Why existing public APIs are insufficient:** Endstone exposes no pathfinder request queue, block-navigability snapshot, or movement-capability descriptor (`API absent`).
5. **Required ownership & lifetime guarantees:** Move-only navigation request/result tokens tied to entity validity and terrain revision numbers; safe cancellation when mobs die or targets move.
6. **Required threading guarantees:** Worker-thread path search only against immutable terrain/capability snapshots; final path application strictly on the owner thread after validating terrain and entity revision.
7. **Required correctness guarantees:** Identical path reachability, door/ladder/water/hazard rules, and invalidation whenever blocks, doors, or entity capabilities change.
8. **Proposed public Endstone API contract:** An asynchronous pathfinding provider interface supplying immutable navigation-grid snapshots, request deadlines, cancellation tokens, and stale-result rejection.
9. **Required tests before integration:** Dynamic obstacle tests (doors, pistons, lava, water), mob navigation parity fixtures, cancellation churn under rapid despawns, and ASan/TSan verification.
10. **Acceptance criteria:** Zero stuck/illegal mob paths, zero stale-terrain commits, and measurable tick-thread savings on pathfinding-heavy scenes.

---

## Honest Runtime Reporting Invariants

Until the required upstream APIs exist and pass their acceptance gates:

- `active_engine_modules` MUST remain **`0`**.
- `optimizer_workers` (engine worker count) MUST remain **`0`**.
- `engine_worker_budget` MUST remain **`null`**.
- `entity-observation` MUST remain classified strictly as **`diagnostics`**.
- `snapshot-grid` MUST remain classified strictly as **`research_only`**.
- Stock BDS `max-threads` behavior MUST NEVER be presented as Optimizer-owned engine multithreading.
