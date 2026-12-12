# Native BDS profiling

Runtime under test was Windows x64 BDS 1.26.65.1 build 53624742 and Endstone 0.11.16. Spark **0.6.3** was tested as a separately installed GPL-3.0 plugin. Endstone Optimizer imports its saved sampler protobuf format with an independent bounded wire parser. It contains no Spark implementation code. [Spark 0.6.3 commands and units](https://github.com/EndstoneMC/spark/blob/v0.6.3/docs/using-spark.md) · [Sampler schema](https://github.com/EndstoneMC/spark/blob/v0.6.3/proto/spark/spark_sampler.proto)

- Rank self and inclusive sample weight separately per selected thread. Inclusive weights across ancestors overlap, so do not add them as independent cost.
- In native CPU captures, the exported weight is milliseconds in the tested SamplerData encoding. Sample count and native invocation count are unavailable from that encoding. Allocation weight represents sampled requested bytes. It cannot be interpreted as retained memory or a complete allocation census.
- Resolved labels are identified as profiler-provided. Module-relative addresses and heuristic text are preserved. An address paired with a tentative Spark description remains tentative. No proprietary symbol material is shipped.
- Named worker threads identify capture groups. Their names alone cannot prove responsibilities. Match captures to scenario telemetry and source-backed frames before inferring entity work, scheduler waits, I/O, network work or storage activity.

Windows Performance Recorder is installed on the test host. ETW/WPA could supply scheduler transitions and CPU attribution in a separate controlled investigation. The plugin requires neither ETW privileges nor a driver. On Linux, `perf` and process counters are useful if host permission and unwinding allow them. A Linux CI build does not establish profiler behavior. Actual execution, worker and allocation observations are recorded in [Phase 2 results](../benchmarks/phase2-results.md).
