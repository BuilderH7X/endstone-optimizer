# Native Engine Extension Architecture (v1.1.0 Research)

This document defines the maintainable 3-tier architecture introduced on `codex/v1.1.0-acceleration` to support future verified native engine acceleration and chunk lifecycle capabilities **without** coupling standard Endstone Optimizer monitoring to undocumented binary hooks or proprietary server redistribution.

## 1. Three-Tier Architecture

| Tier | Component | Status | Responsibility |
| --- | --- | --- | --- |
| **1. Core** | `endstone_optimizer` (`src/Plugin.cpp`, `optimizer_core`) | **Supported (shipping)** | Telemetry sampling, incident detection, bounded history rings, offline dependency audits, offline chunk coordinate planning, advisor reports, and reviewed config tuning. Works identically with **zero** extensions loaded. |
| **2. Native Capability Layer** | `include/optimizer/CapabilityLayer.hpp`, `src/CapabilityLayer.cpp` | **Supported (shipping)** | Pure C++20 FIPS 180-4 SHA-256 host executable fingerprinting (`GetModuleFileNameW` / `/proc/self/exe`), pinned runtime verification, explicit capability matrix (`supported` / `experimental` / `unavailable`), report metadata export, and fail-closed `ExtensionRegistry`. |
| **3. Experimental Engine Extension** | `EngineExtensionInterface` (`ABI v1`) | **Fail-closed / None active** | Opt-in version-specific native adapter interface for future verified engine hooks, generation completion, durable-save fences, terrain-origin witnesses, startup subspans, and non-ticking chunk residency. |

## 2. Fail-Closed Safety Contract

Live verified on Windows BDS `1.26.71.1` build `54583804` / Endstone `0.11.18`:
```text
[EndstoneOptimizer] [HOOKS-001] Experimental native hooks disabled
[EndstoneOptimizer] [CAPABILITY-001] Host binary fingerprint: pinned_match (b291c6ad67f8...)
```

`ExtensionRegistry::try_register()` rejects an extension before invoking `init()` if **any** check fails:
- `null_descriptor`: missing metadata or lifecycle function pointers.
- `abi_mismatch`: `abi_version != kExtensionAbiVersion` (`1`).
- `opt_in_required`: explicit user opt-in is `false`.
- `unverified_host_binary`: host executable SHA-256 could not be read or does not match a pinned verified BDS build (`0.11.18 / 1.26.71.1` Win64 `b291c6ad...` / Linux `e8acca93...`, `0.11.17 / 1.26.70.3` Win64 `d3a63550...` / Linux `99974bcda...`).
- `endstone_version_mismatch`: running Endstone version differs from `required_endstone`.
- `bds_digest_mismatch`: host SHA-256 differs from `required_bds_sha256`.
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

- **FastBoot**: Generic executable prewarming was rejected after an independent runner reversed direction (`1.947 → 2.083 s` stock, `2.251 → 2.313 s` 50 packs). Deeper startup optimization requires source-level subspan timing inside BDS's pack-stack-to-ready interval (`1.3–2.1 s` Windows) separating registry building, world DB open, scripting init, and spawn chunk work.
- **RAM Retention**: Blocked on pinned `0.11.18`. Permanent `tickingarea` zones tick entities/redstone and cannot substitute for a non-ticking read-only cache lease.
