# Phase 1 design

`Plugin.cpp` owns the Endstone lifecycle, command dispatch, configuration, synchronous scheduler, and diagnostic emission. The API version is embedded by the SDK registration macro. `Core.hpp` and `Core.cpp` implement runtime checks, bounded histories, recording, rate limiting, summary statistics, and report export independently of Endstone. The Python harness uses the official Endstone launcher and collects a separate process baseline.

## Execution and ownership

- The game thread owns live Endstone API calls and the history/recording rings. Config controls sampling frequency and capacity. Invalid startup configuration logs a warning and leaves compiled safe defaults active. Reload reads and validates off the game thread, applies valid settings on the scheduler, and retains the last valid settings after a rejected edit. Unknown fields stay on disk. Module and hook activation is unavailable in this release.
- A report snapshots numeric values and starts one bounded export job with `std::async`. Server objects never cross that boundary. A second report request gets a busy response. The JSON file is written last, and the ready event is emitted after all files close.
- Disable cancels the sampling task, cancels an in-progress recording, and joins an export in progress. Full restart is the supported replacement procedure.
- Telemetry uses two clocks. UTC timestamps provide alignment, and monotonic time measures elapsed duration and overhead. Failed readings are null in JSON and empty in CSV.
- The process sampler records CPU time and current working set on Windows. Linux native samples report CPU time and leave process RSS unavailable. The benchmark runner captures RSS from the BDS process on either platform.
- Sampling duration, ring update, diagnostic activity, and total callback timing are recorded separately. The callback metric ends before the final optional recording copy. Ring storage is reported as a capacity estimate. Export queue depth is bounded to one. A statistical percentile in a report refers to sampled points.


The real-server fixture is optional and requires the officially provisioned Bedrock executable and completed Windows plugin build. It exercises two starts of the same test world, config validation, native command registration, export and shutdown. For local profiling, add `--script-profile` or pass a verified Spark DLL with `--spark`.

```sh
python tests/integration_smoke.py --runtime runs/provision --plugin build/windows/endstone_optimizer.dll --out runs/integration-test
```
## Evidence and release criteria

The [compatibility record](compatibility.md) lists the validated runtime. The [benchmark record](benchmarks/phase1-baseline.md) lists measured evidence and verification gaps. Profiler stacks are required before attributing costs to internal paths. Future modules need independent switches, equivalent completed work, stable gameplay, measured resource use, and a tested rollback procedure.

Priorities for Phase 2 are completed-tick timing through an upstream API, correlation with local Spark and script profiles, and an authenticated client workload with explicit work counters. Those priorities are research outcomes for the next phase.

## File map

| Area | Source |
| --- | --- |
| Native plugin and core | [Plugin.cpp](../src/Plugin.cpp), [Core.cpp](../src/Core.cpp), [Core.hpp](../include/optimizer/Core.hpp), [JSON defaults](../config/config.json) |
| Benchmark suite | [Harness](../benchmarks/tools/run.py), [scenario settings](../benchmarks/scenarios/phase1.json), [pack generator](../benchmarks/tools/packs.py), [workloads](../benchmarks/pack/main.js) |
| Verification | [C++ tests](../tests/CoreTest.cpp), [pack tests](../tests/test_benchmarks.py), [server fixture](../tests/integration_smoke.py) |
| Build and CI | [CMake](../CMakeLists.txt), [presets](../CMakePresets.json), [Windows workflow](../.github/workflows/windows.yml), [Linux workflow](../.github/workflows/linux.yml) |
| Release material | [README](../README.md), [changelog](../CHANGELOG.md), [contributing](../CONTRIBUTING.md), [security](../SECURITY.md), [license](../LICENSE), [third-party notices](../THIRD-PARTY-NOTICES.txt) |
