# Native Engine Extension Architecture (v1.1.0 Research)

This document defines the maintainable 3-tier architecture introduced on `codex/v1.1.0-acceleration` to support future verified native engine acceleration and chunk lifecycle capabilities **without** coupling standard Endstone Optimizer monitoring to undocumented binary hooks or proprietary server redistribution.

## 1. Three-Tier Architecture

| Tier | Component | Status | Responsibility |
| --- | --- | --- | --- |
| **1. Core** | `endstone_optimizer` (`src/Plugin.cpp`, `optimizer_core`) | **Supported (shipping)** | Telemetry sampling, incident detection, bounded history rings, offline dependency audits, offline chunk coordinate planning, advisor reports, and reviewed config tuning. Works identically with **zero** extensions loaded. |
| **2. Native Capability Layer** | `include/optimizer/CapabilityLayer.hpp`, `src/CapabilityLayer.cpp` | **Supported (shipping)** | Pure C++20 FIPS 180-4 SHA-256 host executable + `endstone_runtime` module fingerprinting (`GetModuleFileNameW`/`GetModuleHandleW` on Win64, `/proc/self/exe`/`dl_iterate_phdr` on Linux), run **asynchronously** in `onEnable()` via `std::async`, pinned runtime verification, explicit capability matrix (`supported` / `experimental` / `unavailable`), report metadata export, and mutex-guarded fail-closed `ExtensionRegistry`. |
| **3. Experimental Engine Extension** | `include/optimizer/NativeObserverExtension.hpp`, `src/NativeObserverExtension.cpp` (`ABI v1`) | **Opt-in (`EO_EXPERIMENTAL_EXTENSION=1`)** | First functional native extension registered through `CapabilityLayer`: server-thread boundary instrumentation using `QueryThreadCycleTime` (Win64) / `clock_gettime(CLOCK_THREAD_CPUTIME_ID)` (Linux) + live dimension/chunk/actor snapshots. Sets **only** `StartupInstrumentation` (`capabilities_mask: 32`) — **never** `EngineAcceleration` (`engine_acceleration: false`). |

## 2. Fail-Closed Safety Contract

Live verified on Windows BDS `1.26.71.1` build `54583804` / Endstone `0.11.18`:
```text
# Default mode (EO_EXPERIMENTAL_EXTENSION unset):
[EndstoneOptimizer] [HOOKS-001] Experimental native hooks disabled
[EndstoneOptimizer] [CAPABILITY-001] Host binary fingerprint scheduled asynchronously
[EndstoneOptimizer] [CAPABILITY-001] Host binary fingerprint: pinned_match (b291c6ad67f8...) runtime=endstone_runtime.dll (9ee294d6a703...)

# Opt-in mode (EO_EXPERIMENTAL_EXTENSION=1):
[EndstoneOptimizer] [EXTENSION-001] Registered opt-in native boundary observer (eo_native_boundary_observer)
```

### Startup Fingerprinting Overhead Audit & Async Fix (`onEnable()`)

Running the pure C++20 SHA-256 over the 244 MiB `bedrock_server.exe` synchronously inside `onEnable()` dominated plugin enable time (`runs/engine-research/fingerprint-bench/baseline-sync.json` vs. `after-async.json`, 3 runs each on BDS `1.26.71.1` / Endstone `0.11.18`):

| Mode | `plugin_enable_end` median | Range | Background fingerprint median |
| --- | ---: | --- | ---: |
| Baseline sync (`cbc70da`) | **`2,464,600 µs` (`2.46 s`)** | `2.29–7.66 s` | — (blocked main thread) |
| Async fix (`/O2` Release) | **`596 µs` (`0.596 ms`)** | `476–813 µs` | `2,498,735 µs` (`2.50 s`, off main thread) |

Moving fingerprinting to `std::async` cut main-thread `onEnable()` blocking by **99.98% (`4,135×`)** while additionally hashing the loaded `endstone_runtime` module (`runtime_module_sha256`, optional `required_runtime_sha256` check yielding `runtime_module_mismatch` if wrong or missing). `ExtensionRegistry` protects all state transitions and `status()` reads with `std::mutex`, invoking `ext->shutdown()` outside the lock for deadlock-free teardown. `onDisable()` joins `pending_fingerprint_` before calling `extensions_.shutdown_all()`.

`ExtensionRegistry::try_register()` rejects an extension before invoking `init()` if **any** check fails:
- `null_descriptor`: missing metadata or lifecycle function pointers.
- `abi_mismatch`: `abi_version != kExtensionAbiVersion` (`1`).
- `opt_in_required`: explicit user opt-in is `false`.
- `unverified_host_binary`: host executable SHA-256 could not be read or does not match a pinned verified BDS build (`0.11.18 / 1.26.71.1` Win64 `b291c6ad...` / Linux `e8acca93...`, `0.11.17 / 1.26.70.3` Win64 `d3a63550...` / Linux `99974bcda...`).
- `endstone_version_mismatch`: running Endstone version differs from `required_endstone`.
- `bds_digest_mismatch`: host SHA-256 differs from `required_bds_sha256`.
- `runtime_module_mismatch`: when `required_runtime_sha256` is specified, the loaded `endstone_runtime` module digest is missing or differs.
- `already_registered`: prevents conflicting native extensions from claiming the same host simultaneously.
- `init_failed`: safe refusal if adapter initialization returns `false`.

Teardown via `shutdown_all()` is idempotent and runs automatically in `Optimizer::onDisable()` and `~ExtensionRegistry()`. No proprietary BDS executables are redistributed, and no user installation is modified silently.

## 3. Supported vs. Unsupported Engine Capabilities (`Endstone 0.11.18 / BDS 1.26.71.1`)

The audited gate checks the exact executable digest, a known Endstone version, the matching Bedrock version family or full version, the plugin API version, and the x86-64 platform. The registry independently rechecks the cached fingerprint metadata. Linux opens the running image through `/proc/self/exe`. The hash is cached for the lifetime of the loaded Optimizer module, and the opt-in startup trace records the fingerprint and verification cost. This identifies a supported host combination. It does not authenticate the loaded Endstone module or prove a custom adapter's concrete ABI. A functional extension still needs verified bindings and a matching trusted runtime build.

The registry is non-copyable. Registration, status and teardown are server-thread owned, and descriptors and callback code must remain alive until shutdown completes. A future adapter must demonstrate balanced subscriptions, rollback after failed initialization, and safe callback cancellation. The current preview contains no adapter. SDK dimension, block and entity lookups remain useful read-only measurement surfaces. The pinned binding inventory supplies no verified terrain-origin or durable-save completion hook. The [upstream API proposal](chunk-api-proposal.md) remains the implementation prerequisite for a generation extension.

| Capability ID | State | Requires Extension | Exact Technical Reason |
| --- | --- | :---: | --- |
| `runtime_fingerprint` | `supported` | No | Host executable SHA-256 verified against pinned BDS table (basename + hash only; full path omitted from reports). |
| `telemetry_sampling` | `supported` | No | Public Endstone SDK TPS/MSPT/player/resource sampling. |
| `offline_chunk_planner` | `supported` | No | Deterministic exact-count and square/circular coordinate planning without live world writes. |
| `offline_dependency_audit` | `supported` | No | Read-only manifest dependency and cycle checker. |
| `startup_lifecycle_trace` | `supported` | No | Plugin `onLoad`/`onEnable` tracing via `EO_STARTUP_TRACE=1`. Deeper BDS subspans require source instrumentation. |
| `engine_acceleration_hooks` | `unavailable` | Yes | Stock `0.11.18` already ships key `#blameMojang` hooks (`CircuitSceneGraph`, `MainChunkSource` autosave cursor, `LevelChunk` random-tick prefetch, `NetworkChunkPublisher`, `Streaming Pool` wake fix). Remaining hot RVAs are stripped proprietary BDS code. Gate A open. |
| `chunk_generation_lifecycle` | `unavailable` | Yes | Upstream [PR #527](https://github.com/EndstoneMC/endstone/pull/527) remains open (`2572cd30`, targeting `1.26.45`). Gate B open. |
| `chunk_storage_completion` | `unavailable` | Yes | Neither `saveLiveChunk` nor `ILevel::save` exposes a durable-save completion fence. Gate B open. |
| `terrain_origin_witness` | `unavailable` | Yes | `0.11.18` `windows.h` and `linux.h` lack `DBChunkStorage` / `loadChunk` / `createNewChunk` / `serialize` bindings. Gate B open. |
| `non_ticking_chunk_residency` | `unavailable` | Yes | No supported non-ticking residency lease, eviction signal, or retained-byte accounting contract exists in `0.11.18`. |

## 4. Upstream API Requirements (Chunk Lifecycle & Pregeneration)

To unblock Gate B cleanly via upstream Endstone (or a future owner-approved optional source adapter) without editing LevelDB directly or placing artificial marker blocks:
1. **Scoped generation request API**: accept `(dimension, chunk_x, chunk_z, generate_if_missing)` on the server thread with bounded per-plugin queue depth, explicit cancellation, and weak world/dimension lifetime checks.
2. **Origin witness enum**: distinguish `LoadedFromStorage`, `GeneratedNew`, and `RegeneratedAfterMissingPayload` per chunk coordinate.
3. **Durable-save fence**: asynchronous completion callback fired only after the normal BDS storage path commits the chunk's terrain payload (not merely `FinalizedState` metadata).
4. **Non-ticking residency lease** (separate opt-in capability for RAM retention): move-only handle keeping an already-generated chunk resident without enabling ticking/simulation, with explicit revocation under memory pressure and exclusive vs. shared byte accounting.

See [chunk-api-proposal.md](chunk-api-proposal.md) for the full contract.

## 5. Alternative World-Preparation Evaluation

| Mechanism | Generation | Verified Persistence | Gameplay Side Effects | Operational Status |
| --- | :---: | :---: | --- | --- |
| Temporary `tickingarea` + remove | Yes | **No** (2–18.4% stored terrain payload on unmodified chunks) | Temporarily ticks chunks/entities | Measurement fixture only; **not** native pregeneration |
| Deliberate block edits | Yes | Yes (100% in control runs) | **Mutates terrain** | Test oracle control only; **unacceptable** for production |
| Authorized real client travel | Yes | Engine-normal (unverified for distant unmodified columns) | Normal player presence & lighting/entity activity | Legitimate manual option, **not** automated native pregeneration |
| Fake player identities / auth bypass | Rejected | — | Violates authentication & security boundaries | **Prohibited** |

## 6. FastBoot & Non-Ticking RAM Retention Feasibility

- **FastBoot**: Generic executable prewarming was rejected after an independent runner reversed direction (`1.947 → 2.083 s` stock, `2.251 → 2.313 s` 50 packs). A dedicated 10-run subspan benchmark (`idle-fresh` and `packs25-fresh`, `n=5` each) separating plugin startup from BDS startup measured:
  - Plugin `onLoad`: `5.02 ms` median (idle) / `2.05 ms` (25 packs)
  - Plugin `onEnable`: **`1.28 ms` median (idle) / `0.46 ms` (25 packs)** (Optimizer's own async fix — **not** BDS FastBoot)
  - BDS `launch → version`: `5,696 ms` (idle) / `2,589 ms` (25 packs)
  - BDS `version → pack_load`: `6,702 ms` (idle) / `4,791 ms` (25 packs)
  - BDS `network_ready → Server started.`: `7,496 ms` (idle) / `8,112 ms` (25 packs)
  - BDS `launch → Server started.`: `18,629 ms` (idle) / `18,132 ms` (25 packs)
  - No safely removable BDS startup cost was identified inside the public runtime surface.
- **RAM Retention**: Blocked on pinned `0.11.18`. Permanent `tickingarea` zones tick entities/redstone and cannot substitute for a non-ticking read-only cache lease.

See [`upstream/endstone-chunk-lifecycle/DESIGN.md`](../upstream/endstone-chunk-lifecycle/DESIGN.md) and [upstream-chunk-api-draft.md](upstream-chunk-api-draft.md) for the complete unsubmitted upstream Endstone API package addressing Gate B.

## 7. Official Extension Feasibility Matrix (`Endstone 0.11.18 / BDS 1.26.71.1`)

| Mechanism | Access to BDS Internals | ABI / Upgrade Safety | Gate A / B Suitability | Status |
| --- | --- | --- | --- | --- |
| Official Endstone C++/Python plugin SDK | Public wrappers only (`Dimension`, `Level`, `Chunk`, `Actor`) | High | Read-only monitoring & collection fixes only; lacks origin/save-fence/non-ticking lease | Shipping (Core + `NativeObserverExtension`) |
| Upstream Endstone source changes (PR #527 + `IChunkLifecycleApi`) | Yes (upstream-maintained hooks) | High once merged | Proper path to unblock Gate B (`DBChunkStorage` / `serialize` / save fence) & safe chunk APIs | Draft ready under [`upstream/endstone-chunk-lifecycle/`](../upstream/endstone-chunk-lifecycle/DESIGN.md) |
| Runtime-version-specific source adapter (optional external build) | Yes (pinned build only) | Medium (re-verify per BDS build) | Viable research path; cannot be redistributed as proprietary BDS binaries | Architecture ready (`CapabilityLayer` + `ExtensionRegistry`) |
| Publicly supported Bedrock Script API (`@minecraft/server`) | Scripting VM only | High | No terrain-origin witness or durable-save fence; cannot remove BDS-internal overhead | Benchmark fixtures only |
| Unverified proprietary BDS RVA hooking | Fragile/opaque | Low | Rejected per fail-closed rules; never assume RVAs are stable | Prohibited |

## 8. `NativeObserverExtension` Overhead & Endstone C++ SDK Collection Comparison

Optimized `Plugin.cpp::sample()` to use a **single** `level->getActors()` grouped pass (eliminating `N × EndstoneDimension::getActors()` full world scans) and gated `dim->getLoadedChunks()` heap allocations to refresh every 10th observation (`chunk_count_refreshes: 3` across `24` observations — **87.5%** fewer O(N) chunk enumerations).

Alternating `ABBAAB` benchmark (`n=3` pairs, 30 samples each, 10 `realistic-gameplay` packs + 25 chickens + ticking area, BDS `1.26.71.1` / Endstone `0.11.18`, `runs/engine-research/observer-overhead/summary.json`):

| Variant | Median MSPT | Median CPU (1 core) | Median RSS | Observer Self-Overhead |
| --- | ---: | ---: | ---: | --- |
| Observer OFF (default) | `4.75 ms` | `9.13%` | `541.38 MiB` | — |
| Observer ON (`EO_EXPERIMENTAL_EXTENSION=1`) | `4.71 ms` | `9.88%` | `541.41 MiB` | **`30.6 – 37.2 µs` / obs** (`+0.03 MiB` RSS) |

Live alternating Endstone C++ SDK shadow-validation scan (`interval_seconds: 5`, `n=5` observations, `runs/engine-research/observer-overhead/shadow-scan.json`):
- **Single-pass `level->getActors()` grouping:** **`4.8 µs` median** (`0.1, 3.5, 5.9, 4.8, 6.8`)
- **Repeated 3× `dim->getActors()`:** **`9.9 µs` median** (`2.8, 9.6, 9.9, 13.5, 10.7`) — **`2.06×` faster Endstone C++ SDK collection** (note: improves Endstone plugin calls only; does **not** accelerate BDS Script API execution or close Gate A).

## 9. Remaining Upstream C++ SDK Candidates (Independent of Gate A)

Documented in [`upstream/endstone-chunk-lifecycle/DESIGN.md`](../upstream/endstone-chunk-lifecycle/DESIGN.md):
1. `EndstoneDimension::getActors()` (`dimension.cpp:123–136`): filter directly over `getUsers()` / `getEntities()` instead of calling `level_.getActors()`.
2. `EndstoneLevel::getActors()` (`level.cpp:56–75`): `result.reserve(users.size() + entities.size())`.
3. `Dimension::getLoadedChunkCount()`: avoid O(N) `EndstoneChunk` heap allocations when only the count is needed.
