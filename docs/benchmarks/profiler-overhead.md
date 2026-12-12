# Profiler overhead measurement

Use the same authenticated world, workload, provider settings, time window and host for every condition. Alternate order and repeat controlled comparisons. Baseline D uses ordinary Phase 2 monitoring, and `--extended` adds normalized CPU and Windows process counters. `--monitoring-off` gives a plugin-loaded external-measurement control. E uses Spark, F uses Microsoft Script Profiler, and G uses both. Optional allocation sampling and post-trigger captures are distinct configurations.

Spark's supported execution intervals include 1, 2, 4 and 10 ms. Smaller intervals can trade overhead for detail. Allocation intervals are bytes, not milliseconds. Document actual capture duration, file sizes, diagnostic drops where exported and whether waiting frames or slow ticks were filtered. If a capture has no reliable dropped-sample count, report unavailable.

See [actual measurements](phase2-results.md). Short runs, competing trial processes, threshold-trigger delays and process working-set variation limit causal claims. Callback timing is a direct instrumented plugin measurement. External status and resource polling add independent observation cost.
