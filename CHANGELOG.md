# Changelog

## 1.1.0 — More Optimization And Fixes!

- **Streamed Report Exporter:** Replaced per-row `nlohmann::json` DOM materialization with a zero-allocation buffered JSON & CSV streaming writer using `std::to_chars` while keeping exact byte-for-byte `dump(2)` output parity. On the 36,000-row Windows `ReportExport` benchmark (5 trials), median wall time dropped from **813.24 ms** to **36.40 ms** (**22.3× faster**), `operator new` calls dropped from **4,068,865** to **876** (**99.98% fewer**), heap requested bytes dropped from **159.03 MiB** to **2.20 MiB**, and peak RSS dropped from **100.18 MiB** to **15.41 MiB**.
- **Direct Telemetry HTML Export:** Added a `telemetry_html(summary, samples)` overload that renders offline HTML charts directly from `Sample` structs without materializing a JSON array of all samples.
- **Faster Rolling Windows:** `sampled_windows()` now takes an O(log N) binary-search fast path on monotonically ordered histories and reuses a single scratch vector across all five windows (10/30/60/300/900 s).
- **Entity Analysis & Observation Efficiency:** Switched `research_radius_query()` and `observe_entities()` cell maps to packed `std::unordered_map` keys (eliminating repeated `std::string` dimension-name copies in cell keys), replaced `std::multiset` diffing in `EntityValidation::compare()` with sorted vectors, and moved `dimensions`/`types` maps into JSON records.
- **Security & Reliability Fixes:**
  - Rejected symlinks/reparse points explicitly in `BoundedFile.hpp` and `PackTools.cpp`.
  - Fixed `Config::load()` crashing on relative filenames with an empty parent path.
  - Added bounded active-entry eviction (cap: 128) in `RateLimit::allow()` to prevent unbounded memory growth under arbitrary diagnostic codes.
  - Added null-guard for `pregeneration_task_` during tick cleanup in `Plugin.cpp`.
  - Hardened `Pregeneration::finish()` cleanup to use non-throwing `std::error_code` marker removal and reset cached state cleanly.
  - Added pre-reservation in `PackTools.cpp` tokenizer and file discovery.
- **Endstone 0.11.18 Candidate Support:** Added opt-in `-DENDSTONE_RUNTIME_SDK=0.11.18` (commit `d90d27a2add4991c5fd24c6440bf80f3bedc92e5`, Bedrock `1.26.71.1`) while preserving the verified `0.11.17` / `BDS 1.26.70.3` baseline as the default.
- **API Dependency Roadmap:** Added comprehensive 10-point specifications for all 8 API-blocked engine optimization modules (`entity-query`, `chunk-work`, `chunk-publishing`, `script-dimension`, `script-result-conversion`, `collision`, `ai`, `pathfinding`) in `docs/api-dependency-roadmap.md`.
- **Honest Status:** Production `active_engine_modules` and `optimizer_workers` remain **0**, and `engine_worker_budget` remains **`null`**.

## 1.0.0

- Ships a native monitoring and diagnostics toolkit for the pinned Windows and Linux runtimes, with reviewed tuning and optional add-on analysis.
- Streams CSV on the report worker and rejects oversized or incomplete configuration inputs.
- Adds the supplied project branding, a benchmark showcase, and reproducible ZIP verification with clean install, upgrade and rollback checks.
- Production engine module and Optimizer engine worker counts remain zero.

## 0.9.0

- Pins Endstone 0.11.17, Bedrock 1.26.70.3 and stable Script API 2.11.0 for Windows and hosted Linux verification.
- Explicitly selects the validated archive mode in Mojang's pack converter and reopens an isolated world with the resulting pack.
- Extends the read-only add-on advisor and adds guarded stress and paired runtime fixtures.
- Preserves versioned local exports for optional Manager integration.
- The supported runtime reports zero active engine optimization modules and zero Optimizer engine workers.

## 0.8.0

- Added a native performance advisor with baseline export, reviewable hardware settings, three profiles, and opt-in throttling of optional entity scans.
- Added the native offline toolkit, with authorized pack inspection and official pack optimization on pinned Windows BDS.
- Added bounded, experimental Overworld preparation with load guards, pause, cancellation, and temporary ticking-area cleanup.
- Added chunk-readiness and phase-specific failure evidence to isolated benchmarks.

## 0.7.0

- Reduced temporary report export memory by moving owned buffers, reserving row capacity and streaming complete JSON. The output schema and commands are unchanged.
- Compared raw DEFLATE codecs offline and reviewed the pinned Endstone packet, batching and compression boundaries.
- Added a separate bounded actor-vector reserve patch for isolated Endstone SDK testing.
- No active Minecraft engine optimizations or Optimizer engine workers.

## 0.6.0

- Verified native owner-thread chunk load and unload notifications on the pinned Windows and Linux runtimes.
- Added a reviewable Endstone development patch for temporary chunk event storage and a separate runtime experiment.
- Added fixed-work comparison support for multiple original Script API entity-query packs and repeated the 100-chicken workloads.
- Production engine optimization and worker counts remain zero.

## 0.5.0

- Verified the public native chunk and block boundary on stock Windows and Linux BDS, including a controlled block mutation and same-world save/restart.
- Added native startup CPU topology to the versioned local optimization report. Production creates zero engine workers.
- Added stock thread-setting and Windows process-affinity controls, fresh and pregenerated chunk workloads, and sustained region cycling in the existing benchmark driver.
- Documented candidate scheduler and ownership gates. Chunk preparation and publishing remain unavailable for engine replacement.

## 0.4.0

- Original Script API contract, fixed-work and multi-pack workloads for stock Bedrock 1.26.65.1.
- Verified dimension identity and invalid-ID behavior and pack-scoped persistence across same-world restart.
- Added the published v0.3 binary as a benchmark control and explicit capability reasons for unavailable Script API dimension lookup and result conversion.
- Documented the native boundary and a proposed upstream resolver contract. Zero active engine optimization modules.

## 0.3.0

- Opt-in loaded actor diagnostics, one-pass grouping and ordered comparisons against per-dimension SDK enumeration.
- Local module capability reports, additional entity query scenarios, and a bounded immutable spatial-query research fixture.
- Engine entity, collision, AI and pathfinding optimizations are unavailable.

## 0.2.0

- Sampled MSPT windows, bounded incidents, opt-in process metrics and offline HTML telemetry exports.
- Local Spark and Microsoft Script Profiler capture orchestration, defensive profile import, interactive flame graphs, hotspot comparison, and add-on inventory.
- Paired dimension lookup workloads and profiler measurements. Stock Endstone supplies sampled MSPT. Engine optimizations stay disabled.

## 0.1.0

- Native Endstone plugin with versioned configuration, sampled telemetry, read/admin commands, and bounded reporting.
- Six original benchmark workloads, isolated orchestration, compatibility research and build workflows.
- Future optimization capabilities are registered as unavailable.
