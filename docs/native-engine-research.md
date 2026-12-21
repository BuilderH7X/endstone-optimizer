# Native engine research checkpoint

The owner requires genuine BDS acceleration and actual configurable spawn-centered pregeneration for v1.1.0. The previously verified monitoring preview remains a reference. Stable publication is on hold.

## Phase A findings

- As checked on 2026-12-21, Endstone's latest official release is 0.11.18 and PR 527 is open. The head is `2572cd304b5ca2d094e02a1b2f969f7632ea44f6` on the contributor branch. Its upstream implementation uses the BDS 1.26.45 adapters and differs from the 1.26.71 production ABI. Keep its binary separate. [Pull request](https://github.com/EndstoneMC/endstone/pull/527) · [Official release](https://github.com/EndstoneMC/endstone/releases/tag/v0.11.18)
- The asynchronous path validates server thread, plugin and dimension, submits through the plugin scheduler, and polls for a loaded chunk on the server tick. A weak dimension reference and plugin-disable cancellation constrain callback lifetime. Completion or timeout releases the transient area. Force-load and plugin tickets use the same engine scoped-area mechanism with ownership accounting. The source supplies no durable-save fence or proven non-ticking lease. [Upstream dimension implementation](https://github.com/coolestandie/endstone/blob/2572cd304b5ca2d094e02a1b2f969f7632ea44f6/src/endstone/core/level/dimension.cpp) · [Request lifecycle](https://github.com/coolestandie/endstone/blob/2572cd304b5ca2d094e02a1b2f969f7632ea44f6/src/endstone/core/level/chunk_load_queue.h)
- Windows and Linux symbol tables from the official 0.11.18 tag lack the two transient scoped-area functions used by the proposal. The pinned source still exposes existing chunk-state and save operations internally. A supported extension needs matching engine adapters and an explicitly bounded ownership contract. The upstream priority queue change is already present in 0.11.18 and belongs to stock Endstone. [Upstream queue change](https://github.com/EndstoneMC/endstone/pull/613)
- The isolated Windows build of official source `d90d27a2add4991c5fd24c6440bf80f3bedc92e5` completed. The local CPython 3.13 x64 wheel SHA-256 is `419b4231c7a619ef7ddff47f6aa4c418c8d8650493fdd5dbea79e6c983552498`. The build log is `runs/engine-research-wheel-retry.log`. The PR 527 checkout and official source checkout remain separate.
- The single outstanding Optimizer main change was incorporated as `22b6606`. It records independent stock worker and pack-format results.

## Phase B experiment

The follow-up storage oracle separates terrain payloads from persisted generation markers. It found finalized-state records for all 100 targets in the native-save trial, including 95 with no terrain payload. A one-chunk loaded-and-ticking test reproduced the missing payload independently on vanilla BDS. [Chunk lifecycle and persistence follow-up](chunk-persistence.md)

`tests/pregeneration_disk_probe.py` uses the native exact-count planner, places a fresh disposable world's spawn at block `(-2048, 110, -2048)` and requests terrain via stock temporary ticking areas. It checks whether the block at the center of each target chunk is readable, then hashes Overworld subchunk records in throwaway copies of the stopped database. The probe checks those hashes again after a separate server start, removal of any remaining fixture areas and a second graceful stop. A stored column here means the database contained at least one nonempty subchunk record. The reader never opens the active world database. [Stock ticking-area command](https://learn.microsoft.com/en-us/minecraft/creator/commands/commands/tickingarea?view=minecraft-bedrock-stable) · [Offline database reader](https://github.com/Amulet-Team/Amulet-LevelDB)

| Windows BDS 1.26.71.1 build 54583804, Endstone 0.11.18 | Readable | Readability time | Stored after shutdown and reopen |
| --- | ---: | ---: | ---: |
| 100, remove each area after checks | 100 | 14.28 s | 2 |
| 100, hold three areas through shutdown | 100 | 8.13 s | 6 |
| 100, hold through shutdown and request a backup snapshot | 100 | 8.20 s | 4 |
| 100, hold through shutdown and wait an additional 320 s | 100 | 8.20 s | 19 |
| 500, remove each area after checks | 500 | 48.47 s | 78 |
| 1,000, remove each area after checks | 1,000 | 96.88 s | 184 |
| 500, remove each area and restart after the fourth | 500 | 68.45 s | 78 |
| 100, explicit native save submissions and hold through shutdown | 100 | 21.02 s | 5 |
| 100, deliberate block edits and a split across a graceful restart | 100 | 17.58 s | 100 |
| 500, deliberate block edits and a split across a graceful restart | 500 | 106.07 s | 500 |

Each pre-generation database contained zero target columns. The original 100-chunk trial saved **2 of 100**. The stored target subchunk bytes were unchanged after reopening. All unmodified-terrain trials in the table failed the full-coverage requirement. The backup snapshot reached the documented ready state in 0.62 s and resumed normally. That response did not establish complete generation or storage coverage. [BDS save command](https://learn.microsoft.com/en-us/minecraft/creator/commands/commands/save?view=minecraft-bedrock-stable)

The unmodified 500-chunk restart trial recovered all 29 checkpoint columns byte-for-byte but reached only 78 of 500 by the end. Its host also ran compilation before the CPU load was reduced, so its elapsed time is a fixture observation rather than a comparison against the uninterrupted trial.

The [console-only research patch](research/patches/endstone-0.11.18-chunk-save-probe.patch) uses the pinned source's `getExistingChunk`, `isChunkSaved` and `saveLiveChunk` operations for one fully loaded Overworld coordinate at a time on the server thread. It requires an explicit environment flag and zero connected players. The local Windows wheel `0.11.18+chunkprobe.1` has SHA-256 `3756611f177daf038e23b6af9a7357f26d27563271fc9d1618b68033e855d184`. The source reported 97 save submissions and already reported three columns saved. The disk contained five selected columns after shutdown, which rules out those returns as proof of durable coverage. The source declarations do not define a released generation or save contract for this path.

As a positive control, the stock server placed one gold block at Y=311 in each target column in its own disposable world. The 100- and 500-chunk trials stored 10 and 214 planned columns at their respective checkpoints. Each reached full planned coverage after a graceful restart, with every checkpoint hash preserved. All 100 and 500 columns retained their subchunk bytes after a final reopening. This validates the storage probe and checkpoint against deliberate world edits. That operation changes terrain and is reserved for the test fixture. [Stock block placement command](https://learn.microsoft.com/en-us/minecraft/creator/commands/commands/setblock?view=minecraft-bedrock-stable)

The [deferred request probe](research/patches/endstone-0.11.18-chunk-deferred-probe.patch) layered on the save probe for one `getOrLoadChunk(Deferred, false)` call without a temporary ticking area. It used the same console, empty-server and primary-thread checks and dropped the returned reference when the command returned. On hosted Windows BDS 1.26.71.1 build 54583804, the target remained in state 0 before and after the call and throughout 30.23 seconds of observation. The database contained zero target columns after shutdown and reopening. This result leaves ownership and scheduling requirements unresolved for the deferred path. The source wheel `0.11.18+chunkprobe.3` has SHA-256 `1a2e004c013cc9eb85e7d61b642497d17778591985d59dff37e1cd69eebf25c9`. [Hosted results and hashes](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50857954951/artifacts/17463926336)

The production exact-count planner is unchanged. A verified path still needs deterministic coverage on fresh and existing worlds, documented save and cancellation semantics, and recovery before live integration. Temporary ticking areas do not establish non-ticking retention. Proposed public contracts are in the [chunk API proposal](chunk-api-proposal.md).

## Phase E queue component

The [isolated source patch](research/patches/endstone-0.11.18-chunk-queue-node-reuse.patch) reuses the existing tree node when a queued chunk task's priority changes. The mutex, ordering key and task lifetime are unchanged. The sequence value is unique within the real queue for each task lifetime. The test compiles the original and patched queue sources directly, measures reprioritization under a deterministic workload, and checks cancellations, priority ordering and equal-priority FIFO against an independent expected sequence.

Linux GCC 14 measured 24.55 ms stock and 21.33 ms with node reuse across 31 alternating pairs. The median paired change was −13.01%. Independent runners measured 28.02/24.90 ms and 28.10/24.80 ms, with paired changes of −11.16% and −11.67%. The allocation-count pass dropped from 8,192 allocations to zero and the candidate passed AddressSanitizer and UndefinedBehaviorSanitizer. [First Linux result](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50855400036) · [Second Linux result](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50857746296) · [Third Linux result](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50857954951/artifacts/17461279249)

| Linux runner | Variant | Minimum ms | Median ms | P95 ms | P99 / maximum ms | Std. dev. ms |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 1 | Original | 24.34 | 24.55 | 25.19 | 26.85 | 0.45 |
| 1 | Node reuse | 21.17 | 21.33 | 21.55 | 21.63 | 0.13 |
| 2 | Original | 27.74 | 28.02 | 28.35 | 28.42 | 0.17 |
| 2 | Node reuse | 24.17 | 24.90 | 25.37 | 25.78 | 0.30 |
| 3 | Original | 27.77 | 28.10 | 29.21 | 29.68 | 0.38 |
| 3 | Node reuse | 24.15 | 24.80 | 25.41 | 25.52 | 0.27 |

Percentiles use the nearest rank across 31 trials per variant. These timings cover the queue component's operation loop.

The Windows live benchmark at `6e35a49` used five alternating pairs, the same BDS 1.26.71.1 build 54583804, and Endstone wheels built from the same pinned base. The control wheel was `0.11.18+chunkprobe.1`, and the candidate was `0.11.18+chunkprobe.2` with the queue patch. Both had the save probe disabled, used no Optimizer plugin, and ran three identical region waves per trial over 65 sampled seconds. Each trial observed a peak of 231 loaded Overworld chunks and shut down cleanly.

| Windows live measurement | Control median (min–max) | Node reuse median (min–max) | Median paired change |
| --- | ---: | ---: | ---: |
| Startup, s | 3.625 (3.463–3.674) | 3.568 (3.156–3.706) | +0.07% |
| Sampled mean MSPT | 0.915 (0.912–0.997) | 1.009 (0.934–1.090) | +4.08% |
| CPU, percent of one core | 30.87 (30.00–31.18) | 30.26 (29.59–33.41) | +0.72% |
| Peak sampled RSS, MiB | 479.88 (477.06–482.77) | 479.79 (477.02–481.68) | −0.28% |

Sampled mean MSPT increased in all five pairs. The median of the paired percentage differences accounts for trial order. These samples give neither per-tick P95/P99 nor authenticated gameplay equivalence. Keep node reuse experimental because this live workload failed to show acceleration. [Windows runtime measurements and wheel hashes](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50857954951/artifacts/17464517922)

## Phase D startup attribution

The existing 320-trial matrix contains five light-mode repetitions per platform, world state and add-on count. Local reanalysis of observed timestamps isolated the following median intervals. All numbers are milliseconds.

| Host and world | Add-ons | Process launch to readiness | Optimizer load callback | Pack-stack log to readiness |
| --- | ---: | ---: | ---: | ---: |
| Linux, fresh | 0 | 1,228 | 0.03 | 529 |
| Linux, fresh | 50 | 1,416 | 0.08 | 744 |
| Linux, reopened | 0 | 1,190 | 0.03 | 524 |
| Linux, reopened | 50 | 1,360 | 0.04 | 694 |
| Windows, fresh | 0 | 3,344 | 0.27 | 1,505 |
| Windows, fresh | 50 | 4,073 | 0.33 | 2,096 |
| Windows, reopened | 0 | 3,167 | 0.34 | 1,562 |
| Windows, reopened | 50 | 3,434 | 0.27 | 1,913 |

The later interval expanded with 50 add-ons on both hosts. It includes multiple BDS operations. The log markers do not independently time manifest parsing, registries, world opening, scripting or chunk work. A faster Optimizer load callback would address less than one millisecond of these medians. No startup work was removed or cached based on the aggregate syscall counts. [Startup matrix](acceleration-stage-1.md#repeated-startup-results)

## Owner review

The recovered native profiling matrix shows rising tick cost in the mixed pack workload. Its wall-time captures expose wait and module weights without establishing named on-CPU hotspots. [Profiling evidence and limits](native-profiling-ledger.md#recovered-hosted-results)

| Requirement | Status | Evidence still needed |
| --- | --- | --- |
| Genuine BDS acceleration | Open. Queue patch rejected for production in this pass | Five live Windows pairs saw higher sampled MSPT despite the Linux component improvement |
| Configurable exact-count or radius pregeneration | Awaiting supported generation and save semantics | Full unmodified terrain coverage, a documented durability fence and a safe recovery contract |
| World integrity, compatibility and recovery | Official preview verified within its documented scope | Authenticated gameplay and representative existing-world recovery with any new engine module or adapter enabled |
| Non-ticking RAM retention | Unsupported on the pinned public SDK | A native lease with proven residency, unchanged simulation and bounded teardown |
| FastBoot | Executable prewarming rejected | A removable or cacheable operation with measured startup impact and equivalent initialization |
| Additional multicore and add-on acceleration | Experimental queue change and offline pack diagnostics | Sustained live gains from a supported engine change and add-on parity |

The [development progress report](v1.1.0-development-progress.md) records the authenticated Windows RakNet preview test, Linux memory-pressure recovery and the earlier allocator controls. They predate the source experiments in this checkpoint. The four-hour memory observations still have incomplete allocation provenance. The [public v1.0.0 release](https://github.com/BuilderH7X/endstone-optimizer/releases/tag/v1.0.0) remains stable.

## 2026-12-22 True On-CPU Profiling & Hook Audit Update

- Built native C++20 hardware-TSC-gated sampler [`benchmarks/tools/oncpu_sampler.cpp`](../benchmarks/tools/oncpu_sampler.cpp) and large-profile parser [`benchmarks/tools/parse_cpuprofile.py`](../benchmarks/tools/parse_cpuprofile.py).
- Matched `mixed25`, `mixed50`, and `world-chunk-cycle` runs skipped **99.0%–99.5%** of idle polls with `0` suspend failures and `0` zero-frame walks, separating `MC_SERVER` (`99.5%–99.8%` CPU on script-mixed) from BDS worker threads (`97.8%` non-wait CPU on chunk cycling). See [native profiling ledger](native-profiling-ledger.md#true-on-cpu-windows-profiling-2026-12-22-matched-controls).
- Stock `0.11.18` already ships `CircuitSceneGraph::update`, `MainChunkSource::getRandomChunk`, `LevelChunk::tickImpl`, `NetworkChunkPublisher::sendQueuedChunks`, and `Streaming Pool` wake threshold `0.0F`. `endstone_runtime.dll` is `< 0.20%` of active leaf samples.
- **No production optimization patch was selected**: top repeating native frames sit in stripped proprietary `bedrock_server.exe` RVAs (`62.6%–88.3%` leaf unresolved), and neither `windows.h` nor `linux.h` binds chunk load-origin or save-completion symbols.
- **Native Engine Extension Architecture**: Added 3-tier `CapabilityLayer` + pure C++20 SHA-256 host fingerprinting + fail-closed `ExtensionRegistry` (`ABI v1`), live-verified on BDS `1.26.71.1` (`pinned_match (b291c6ad67f8...)`). Also cut Windows profiling overhead from `+23.2%` to noise floor (`−1.7%` / `−0.3%`) via `100 Hz` deferred-symbol sampling while explicitly reporting `54.5%–63.6%` wait-capture bias, and added the exception-free `realistic-gameplay` workload. See [native-engine-extension.md](native-engine-extension.md).

**CONTINUE DEVELOPMENT — ACCELERATION GATES OPEN.**
