# Native engine research checkpoint

The owner requires genuine BDS acceleration and actual configurable spawn-centered pregeneration for v1.1.0. The previously verified monitoring preview remains a reference. Stable publication is on hold.

## Phase A findings

- As checked on 2026-12-21, Endstone's latest official release is 0.11.18 and PR 527 is open. The head is `2572cd304b5ca2d094e02a1b2f969f7632ea44f6` on the contributor branch. Its upstream implementation uses the BDS 1.26.45 adapters and differs from the 1.26.71 production ABI. Keep its binary separate. [Pull request](https://github.com/EndstoneMC/endstone/pull/527) · [Official release](https://github.com/EndstoneMC/endstone/releases/tag/v0.11.18)
- The asynchronous path validates server thread, plugin and dimension, submits through the plugin scheduler, and polls for a loaded chunk on the server tick. A weak dimension reference and plugin-disable cancellation constrain callback lifetime. Completion or timeout releases the transient area. Force-load and plugin tickets use the same engine scoped-area mechanism with ownership accounting. The source supplies no durable-save fence or proven non-ticking lease. [Upstream dimension implementation](https://github.com/coolestandie/endstone/blob/2572cd304b5ca2d094e02a1b2f969f7632ea44f6/src/endstone/core/level/dimension.cpp) · [Request lifecycle](https://github.com/coolestandie/endstone/blob/2572cd304b5ca2d094e02a1b2f969f7632ea44f6/src/endstone/core/level/chunk_load_queue.h)
- Windows and Linux symbol tables from the official 0.11.18 tag lack the two transient scoped-area functions used by the proposal. The pinned source still exposes existing chunk-state and save operations internally. A supported extension needs matching engine adapters and an explicitly bounded ownership contract. The upstream priority queue change is already present in 0.11.18 and belongs to stock Endstone. [Upstream queue change](https://github.com/EndstoneMC/endstone/pull/613)
- The isolated Windows build of official source `d90d27a2add4991c5fd24c6440bf80f3bedc92e5` completed. The local CPython 3.13 x64 wheel SHA-256 is `419b4231c7a619ef7ddff47f6aa4c418c8d8650493fdd5dbea79e6c983552498`. The build log is `runs/engine-research-wheel-retry.log`. The PR 527 checkout and official source checkout remain separate.
- The single outstanding Optimizer main change was incorporated as `22b6606`. It records independent stock worker and pack-format results.

## Phase B experiment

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

Each pre-generation database contained zero target columns. The original 100-chunk trial saved **2 of 100**. The stored target subchunk bytes were unchanged after reopening. All unmodified-terrain trials in the table failed the full-coverage requirement. The backup snapshot reached the documented ready state in 0.62 s and resumed normally. That response did not establish complete generation or storage coverage. [BDS save command](https://learn.microsoft.com/en-us/minecraft/creator/commands/commands/save?view=minecraft-bedrock-stable)

The unmodified 500-chunk restart trial recovered all 29 checkpoint columns byte-for-byte but reached only 78 of 500 by the end. Its host also ran compilation before the CPU load was reduced, so its elapsed time is a fixture observation rather than a comparison against the uninterrupted trial.

The [console-only research patch](research/patches/endstone-0.11.18-chunk-save-probe.patch) uses the pinned source's `getExistingChunk`, `isChunkSaved` and `saveLiveChunk` operations for one fully loaded Overworld coordinate at a time on the server thread. It requires an explicit environment flag and zero connected players. The local Windows wheel `0.11.18+chunkprobe.1` has SHA-256 `3756611f177daf038e23b6af9a7357f26d27563271fc9d1618b68033e855d184`. The source reported 97 save submissions and already reported three columns saved. The disk contained five selected columns after shutdown, which rules out those returns as proof of durable coverage. The source declarations do not define a released generation or save contract for this path.

As a positive control, the stock server placed one gold block at Y=311 in each target column in its own disposable world. The first two areas stored ten columns before a graceful stop. After a restart, the last area brought coverage to 100 columns with all ten checkpoint hashes intact. All 100 columns retained their subchunk bytes after a final reopening. This validates the storage probe and checkpoint against deliberate world edits. That operation changes terrain and is reserved for the test fixture. [Stock block placement command](https://learn.microsoft.com/en-us/minecraft/creator/commands/commands/setblock?view=minecraft-bedrock-stable)

The [deferred request probe](research/patches/endstone-0.11.18-chunk-deferred-probe.patch) layers on the save probe and observes one `getOrLoadChunk(Deferred, false)` call without a temporary ticking area. It uses the same console, empty-server and primary-thread checks and drops the returned reference when the command returns. Reopening the database remains the durability check.

The production exact-count planner is unchanged. A verified path still needs deterministic coverage on fresh and existing worlds, documented save and cancellation semantics, and recovery before live integration. Temporary ticking areas do not establish non-ticking retention. Proposed public contracts are in the [chunk API proposal](chunk-api-proposal.md).

## Phase E queue component

The [isolated source patch](research/patches/endstone-0.11.18-chunk-queue-node-reuse.patch) reuses the existing tree node when a queued chunk task's priority changes. The mutex, ordering key and task lifetime are unchanged. The sequence value is unique within the real queue for each task lifetime. The test compiles the original and patched queue sources directly, measures reprioritization under a deterministic workload, and checks cancellations, priority ordering and equal-priority FIFO against an independent expected sequence.

Linux GCC 14 measured 24.55 ms stock and 21.33 ms with node reuse across 31 alternating pairs. The median paired change was −13.01%. The allocation-count pass dropped from 8,192 allocations to zero and the candidate passed AddressSanitizer and UndefinedBehaviorSanitizer. This component work has yet to demonstrate an end-to-end gain in BDS. [Exact-source Linux result and raw samples](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50855400036)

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
