# Chunk persistence research

The pinned runtime is Bedrock Dedicated Server 1.26.71.1, build 54583804 on Windows and 54583820 on Linux, with official Endstone 0.11.18 at `d90d27a2add4991c5fd24c6440bf80f3bedc92e5`. Endstone still lists 0.11.18 as the latest official release. PR 527 remains open at `2572cd304b5ca2d094e02a1b2f969f7632ea44f6` and targets the older BDS 1.26.45 layout. [Official release](https://github.com/EndstoneMC/endstone/releases/tag/v0.11.18) · [Proposed chunk API](https://github.com/EndstoneMC/endstone/pull/527)

## What the engine exposes

| Step | Evidence on the pinned runtime |
| --- | --- |
| Request and ownership | The main-thread console can request a temporary area. The independent Script API fixture awaits its own bounded area and removes it before shutdown. A prior one-shot native deferred call, which released its returned handle immediately, observed no load. |
| Scheduling | The pinned Endstone hooks enqueue coordinate and state jobs through `LevelChunkBuilderData`. `Level::tick` publishes priority hints and wakes queues. The generation hook also accepts calls from engine tasks. Polling checks worker budget, re-evaluates priority and feeds original BDS processing. The actual terrain and lighting worker bodies are outside the public source. |
| Visibility and load | A server block read establishes visibility of that sample. The Script API area promise establishes that the area is loaded and ticking. The native state accessor observes `ChunkState::Loaded` (11) after the generation, postprocessing and lighting states. Neither signal encodes serialization or commit status. |
| Save eligibility | The source declares chunk lookup, `isChunkSaved`, `saveLiveChunk`, unload and flush methods. Current SDK headers supply no public guarantee that a read-only terrain column becomes save-eligible. The precise dirty-state and serialization decisions are still opaque. |
| Persistence and reopening | A save submission, backup-ready notification, finalized-state record and matching post-restart blocks answer different questions. Only the latter two have independent readback in this fixture, and identical blocks can follow regeneration. The probe reports graceful restart evidence. A save-complete callback and a no-regeneration witness are still missing. |

[Pinned worker feed](https://github.com/EndstoneMC/endstone/blob/d90d27a2add4991c5fd24c6440bf80f3bedc92e5/src/endstone/runtime/bedrock_hooks/chunk_source.cpp) · [Chunk state enumeration](https://github.com/EndstoneMC/endstone/blob/d90d27a2add4991c5fd24c6440bf80f3bedc92e5/src/bedrock/world/level/chunk/chunk_state.h) · [Script API ticking-area completion](https://learn.microsoft.com/en-us/minecraft/creator/scriptapi/minecraft/server/tickingareamanager?view=minecraft-bedrock-stable)

## Storage oracle

The probe copies the stopped world's LevelDB. It scans recognized chunk-key layouts and validates each selected record by direct lookup. The report includes signed coordinates and section indices, record tags, sizes and hashes, finalized-state values, and shared-record hashes for keys such as `LevelChunkMetaDataDictionary`. The shared records belong to the world and provide no per-coordinate coverage by themselves. The scanner recognizes legacy terrain and modern subchunk payloads, and separates metadata and auxiliary records. A terrain payload is evidence of stored block data. Full generation, coverage and reopening without regeneration require additional evidence. [Mojang's chunk record tags](https://learn.microsoft.com/en-us/minecraft/creator/documents/actorstorage?view=minecraft-bedrock-stable) · [FinalizedState format](https://rdrr.io/cran/rbedrock/man/FinalizedState.html)

The independent BDS readback samples the natural bedrock floor and three other fixed heights. It runs on a later process after the probe has already inspected a stopped, reopened copy. Readback temporarily requests the target again, so the block samples are compatible with regeneration. Even vanilla BDS returned all four matching samples with no selected record in the database between processes. The result field for confirmed no-regeneration reopening remains null.

### Historical evidence reclassified

| Test | Requested | Terrain payload | Metadata alone | Auxiliary alone | No selected records | FinalizedState 2 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Stock command area | 100 | 2 | 0 | 0 | 98 | 2 |
| Stock command areas | 1,000 | 184 | 3 | 1 | 812 | 185 |
| Loaded native `saveLiveChunk` calls | 100 | 5 | 95 | 0 | 0 | 100 |
| Deliberate block-edit recovery control | 500 | 500 | 0 | 0 | 0 | 500 |

For the native-save trial, the 95 metadata-only targets contained exactly one `0x36` finalized-state record each. They had no selected biome or generation-seed record or subchunk payload. The original subchunk count was accurate as a payload count. It omitted the finalized-state evidence. This case also shows why a finalized-state marker alone is insufficient for accepting persisted terrain. The exact engine decision underlying omission of natural block payloads remains unverified.

### Single-target and control runs

- The original target `(-128,-128)` had zero selected records after each matched one-chunk stock trial. The trials varied a two-chunk halo and the client-side visual-generation toggle.
- A Script API ticket explicitly reported one loaded and ticking target. Its samples matched after restart, while the stopped database contained zero selected records. Adding a halo and running standalone BDS reproduced that result in separate trials.
- Native `saveLiveChunk` returned success after the scripted area reported fully ticking and the native chunk reported state 11. Two individual sites, `(-128,-128)` and `(-129,-123)`, reproduced the same outcome. Each stored a finalized-state record, zero terrain payloads, and matching block samples after the readback request.
- A separate existing-world fixture wrote a protected block in another column before generation. Its stored terrain hashes survived the target run and restart. Holding the target's scripted area for 18 seconds still produced zero selected terrain payloads.
- The four-chunk deliberate-edit control preserved its first checkpoint column and finished with all four columns and finalized records after reopening. The larger deliberate-edit trial remains a reader control. The generation ladder for unmodified terrain stops at one until the path passes.

[Per-coordinate Windows fixture records](research/evidence/chunk-persistence-windows-fixtures.json)

The visual-generation toggle influences the client's ability to generate distant visual chunks according to the official property definition. The empty-server comparison establishes that changing this property alone did not solve this fixture's storage failure. Established Endstone autosave uses a cursor over live chunk buckets, but the standalone result shows that its source patch is unnecessary to reproduce the problem. [BDS server properties](https://learn.microsoft.com/en-us/minecraft/creator/documents/bedrockserver/server-properties?view=minecraft-bedrock-stable) · [Pinned autosave candidate picker](https://github.com/EndstoneMC/endstone/blob/d90d27a2add4991c5fd24c6440bf80f3bedc92e5/src/endstone/runtime/bedrock_hooks/main_chunk_source.cpp)

## FastBoot boundary check

Eighteen Windows starts alternated stock, one original resource pack and one inert script pack over fresh and reopened worlds with the same seed. The script reported its module entry and its first world-load callback. All intervals are medians in milliseconds. Each row contains three runs.

| World | Fixture | Pack-stack log to ready | Pack-stack log to module entry | Module entry to ready | Ready to world-load callback |
| --- | --- | ---: | ---: | ---: | ---: |
| Fresh | Stock | 2,107 | — | — | — |
| Fresh | Resource | 2,057 | — | — | — |
| Fresh | Script | 2,048 | 93 | 1,955 | 318 |
| Reopened | Stock | 1,470 | — | — | — |
| Reopened | Resource | 1,468 | — | — | — |
| Reopened | Script | 1,364 | 69 | 1,295 | 302 |

The module began early in the pack-stack-to-ready span, and its world-load callback arrived after the readiness log. These are observable boundaries. Registry preparation, chunk work and the rest of BDS startup still overlap inside the intervals. The fixture supplies no evidence of a removable operation or an earlier authenticated readiness point. [Raw startup markers](research/evidence/chunk-persistence-startup-markers.json)

## Compatibility and release gates

The source-level world-save probe calls the ordinary `ILevel::save` virtual method once from the existing server-thread console command and keeps no native chunk reference across calls. It uses an isolated Windows wheel and the same readback oracle. The companion acceleration experiment checks for an empty queue before touching engine-budget locks. It keeps the original checks when work is present, and the benchmark enables it only in the isolated wheel's candidate runs.

The hosted research run uses Optimizer commit `09766c254b3982636ee3581785c45e8ca76a54ec` and isolated Endstone source patch equivalent to local commit `1cca809e7d3bebc9dae048a105f78b73225fd7fc`. Its benchmark compares the idle-budget flag within the same wheel and uses copies of a single disposable world template. [Hosted world-save and runtime screening](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50877053016)

### Recovered hosted results

The workflow completed successfully as a research job. The native `ILevel::save` call returned on the server thread while the scripted area was ticking and the target was in state 11. The target had zero records before saving, after graceful shutdown and after separate reopening. The pre-existing protected column was preserved, and the later block samples matched. That readback can trigger regeneration. The probe observed no save-completion fence or pending-save count. Queue counters measure generation scheduling and cannot supply either save signal. The wheel SHA-256 was `d92a150573ec05c00021a868894bd54743d16ee591767a1b5a0080f9ef1092be`. [Raw Windows fixtures, samples and wheel digest](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50877053016/artifacts/17471963178)

The ten Windows pairs alternated control-first and candidate-first. Both used the same wheel and world template. The idle-budget environment flag was the tested difference. Every trial stopped gracefully and peaked at 231 loaded columns. This peak measures residency. A completed-chunk throughput count and authenticated gameplay parity remain unverified.

| Metric | Control median | Candidate median | Median paired change |
| --- | ---: | ---: | ---: |
| Trial mean MSPT | 1.324 | 1.416 | +4.73% |
| Trial sampled P95 MSPT | 5.330 | 5.525 | +1.17% |
| Trial sampled P99 MSPT | 5.570 | 5.750 | +3.78% |
| CPU, percent of one core | 98.587 | 100.479 | +0.63% |
| Startup seconds | 3.798 | 3.730 | −3.10% |

P95 and P99 describe one-second status samples. Trial mean MSPT standard deviation increased from 0.261 to 0.620 ms, and six of ten pairs had higher candidate mean MSPT. The separate traced world-save run observed 1,028 polls, two empty polls, 618 unavailable budgets and 464 dequeued tasks. The empty fast path takes the queue mutex and bypasses budget sampling before any task pop. A producer can enqueue after an empty observation, so later callbacks and the tick-driven feed remain responsible for wakeups. This experiment did not verify wakeup latency, fairness under concurrent live traffic, or teardown parity. Reject the candidate for production in this pass.

The checkpoint `167b29178e387f73e2c6f0b3e55b22e9b9b89487` passed Windows and Linux preview package tests. Independent download checks matched the ZIP SHA-256 and all 15 payload checksums in each package. [Exact-checkpoint CI](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50878561109) · [Preview downloads](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/50879856117)

The next experiment needs a coordinate-scoped witness at the original BDS terrain generation and stored terrain load paths, with vanilla, metadata-only and edited-positive controls. Task enqueue alone cannot identify terrain origin. Keep the ladder at a single target until normal persistence and reopening without regeneration are both observed.

The pinned Windows and Linux symbol manifests expose chunk scheduling, enqueue, ticking and the autosave candidate picker. They lack a verified terrain generation or storage-load boundary. The mirrored `ChunkSource` declarations for loading and creation do not supply concrete implementation bindings or an origin contract. Upstream main at `7b49e46d85e39fcd3a1d0ac4a6c47399209fff1b` did not add such a boundary relative to the pinned release. Until one is available, the probe exits unsuccessfully for unmodified terrain even when the stored-payload and readback checks pass. Its JSON reports `reopening_origin_unverified` in that case. Edited reader controls retain a separate verdict. [Pinned Windows bindings](https://github.com/EndstoneMC/endstone/blob/d90d27a2add4991c5fd24c6440bf80f3bedc92e5/src/bedrock/symbols/windows.h) · [Pinned Linux bindings](https://github.com/EndstoneMC/endstone/blob/d90d27a2add4991c5fd24c6440bf80f3bedc92e5/src/bedrock/symbols/linux.h) · [Upstream comparison](https://github.com/EndstoneMC/endstone/compare/d90d27a2add4991c5fd24c6440bf80f3bedc92e5...7b49e46d85e39fcd3a1d0ac4a6c47399209fff1b)

| Gate | Status |
| --- | --- |
| A. Reproducible BDS engine acceleration | **BLOCKED**. Neither node reuse nor the idle-budget check demonstrated a reproducible live gain. |
| B. Configurable spawn-centered generation with verified persistence | **BLOCKED**. A reliable unmodified single target and a supported commit and recovery contract are still required. |
| Official-runtime compatibility, regression and package tests | The monitoring preview has separate exact-commit CI. Experimental source wheels remain isolated. |
| FastBoot and non-ticking RAM lease | **BLOCKED**. The current startup spans do not establish removable work, and the SDK has no supported non-ticking residency or accounting contract. |

## 2026-12-22 Upstream & Symbol Manifest Re-verification

- Latest official Endstone release remains **`v0.11.18`** (`2026-12-16T22:48:32Z`).
- Upstream [PR #527](https://github.com/EndstoneMC/endstone/pull/527) remains **`open`** (`merged=False`) at `2572cd304b5ca2d094e02a1b2f969f7632ea44f6`.
- Direct audit of pinned `d90d27a2add4991c5fd24c6440bf80f3bedc92e5` `src/bedrock/symbols/windows.h` and `src/bedrock/symbols/linux.h` confirms **zero** bindings for `DBChunkStorage`, `ChunkSource::loadChunk`, `ChunkSource::createNewChunk`, or `LevelChunk::serialize`. Only scheduling (`checkAndLaunchChunkGenerationTasks`, `enqueueChunkForProcessing`), ticking (`tickImpl`), autosave cursor (`getRandomChunk`), and chunk-publisher symbols are bound.
- **Result**: No supported disk-load vs. generation origin witness exists in stock Endstone `0.11.18`. Gate B stays **OPEN** until upstream or a dedicated supported source adapter exposes generation-completion, durable-save, and load-origin boundaries. An unsubmitted upstream API extension package building on PR #527 is prepared in [`upstream/endstone-chunk-lifecycle/`](../upstream/endstone-chunk-lifecycle/DESIGN.md) (summarized in [upstream-chunk-api-draft.md](upstream-chunk-api-draft.md)).

## Five-concept separation (chunk preparation)

To prevent conflating scheduling, memory presence, metadata markers, and durable terrain storage, Optimizer tracks five strictly separate concepts:

| Concept | Question Answered | Observable on Stock `0.11.18`? | Legitimate Mechanism |
| --- | --- | :---: | --- |
| **1. Terrain generation** | Did the engine generate terrain for `(x, z)`? | Partial (via player travel or temporary `tickingarea`) | Authorized real player travel; temporary `tickingarea` is a measurement fixture only |
| **2. Loading existing terrain** | Did `(x, z)` come from stored terrain vs. fresh/regenerated generation? | **No** (no `DBChunkStorage` / `loadChunk` origin witness) | Requires upstream `ChunkLoadOrigin` contract |
| **3. Saving terrain** | Did the engine submit a save for `(x, z)`? | Partial (`saveLiveChunk` / `ILevel::save` submit only) | Normal BDS autosave / graceful shutdown (metadata-only risk on unmodified chunks) |
| **4. Persistence verification** | Did non-empty terrain subchunk payloads commit durably and reopen without regeneration? | **No** (LevelDB oracle sees offline bytes only; readback can regenerate) | Requires upstream `ChunkSaveReceipt` durable-save fence + separate-process `LoadedFromStorage` witness |
| **5. Non-ticking residency** | Can an already-generated chunk stay in RAM without ticking/simulating? | **No** (`tickingarea` forces ticking) | Requires upstream move-only `ChunkResidencyLease` |

No fabricated players, authentication bypasses, artificial block edits, or direct LevelDB writes are permitted. Legitimate real-client exploration remains usable for manual world preparation, but is **not** automated native pregeneration.

**CONTINUE DEVELOPMENT — ACCELERATION GATES OPEN.**
