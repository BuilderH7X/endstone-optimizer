# Phase 2 advanced performance analyzer

Version 0.2.0 keeps the Phase 1 Endstone SDK, plugin ID, sampled telemetry, benchmark commands and export fields. The native plugin adds sampled-MSPT incident detection, optional extended process measurements, rolling windows and a local HTML telemetry report. `benchmarks/tools/run.py` manages isolated BDS trials and documented profiler commands. `benchmarks/tools/analyze.py` validates and combines local native and script captures, inventories packs, ranks hotspots and builds an interactive offline flame graph.

| Layer | Responsibility |
| --- | --- |
| Server scheduler | Read public Endstone state and cheap process counters. Record bounded samples and observations. |
| Report worker | Sort immutable sample windows, calculate statistics, write CSV, JSON, Markdown and optional HTML. |
| Isolated trial runner | Start authenticated test servers, control supported profilers, collect local exports and verify workload counters. |
| Offline analyzer | Parse untrusted profile files, retain attribution uncertainty and render escaped local HTML. |

The production plugin has no engine interception or allocator replacement. Spark is optional and remains separate. Continuous completed ticks remain unavailable in stock Endstone. The existing Phase 1 evidence is retained.

- [Profiler setup and commands](profiling.md) · [Report formats](reports.md) · [Compatibility](compatibility.md)
- [Phase 2 measurements](benchmarks/phase2-results.md) · [Overhead and limits](benchmarks/profiler-overhead.md)
- [Upstream tick observation](research/tick-observation.md) · [Native profile evidence](research/native-profiling.md)
- [Script API cost](research/script-api-costs.md) · [Add-on attribution](research/addon-attribution.md)
- [Ranked candidates and proposed Phase 3 acceptance tests](research/optimization-candidates.md)
