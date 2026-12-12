# Local profiling

Install Spark separately only if needed. Phase 2 was verified with Spark 0.6.3. On an isolated test server, keep Spark background and allocation-rate collection disabled when measuring a foreground profiler's overhead. For manual native captures, `spark profiler start --interval 4 --save-to-file` and `spark profiler stop --save-to-file` use local export. For Microsoft captures, run `script profiler start` and `script profiler stop` in the server console. BDS reports the local `.cpuprofile` path. The Windows build may write below the Bedrock Server application-data directory. [Spark use](https://github.com/EndstoneMC/spark/blob/v0.6.3/docs/using-spark.md) · [Microsoft Script Profiler](https://learn.microsoft.com/en-us/minecraft/creator/documents/scripting/script-performance?view=minecraft-bedrock-stable)

The benchmark harness waits for a documented start response, stops owned captures and copies checked exports to the trial directory. Use variants D for Phase 2 monitoring, E for Spark, F for Script Profiler, G for both, and B/C as baseline configurations. `--workers` requests all Spark threads, `--allocations` requests sampled allocation weights, and `--slow-tick-ms` selects Spark stacks associated with slow completed ticks. A slow-tick filter can produce an empty capture. `--trigger-mspt` permits one opt-in post-trigger capture per already-owned trial. It cannot retrieve stacks from the earlier spike. The default configurations do not start profilers automatically.

```sh
python benchmarks/tools/run.py --runtime runs/provision --plugin build/windows/endstone_optimizer.dll --spark-plugin path/to/endstone_spark.dll --scenario script-heavy --variants D E F G --out runs/profile-comparison
python benchmarks/tools/analyze.py --profile path/to/capture.sparkprofile --profile path/to/capture.cpuprofile --telemetry path/to/optimizer/report.json --trial path/to/trial.json --out runs/analysis
```

Commands remain admin-guarded where they reveal incident, profile or inventory information. `/eo profile status` checks Spark availability. `/eo hotspots native`, `/eo hotspots scripts`, `/eo addons`, and `/eo threads` direct administrators to offline analysis. Provider orchestration uses the owned benchmark console because the stock native SDK does not expose reliable provider acknowledgements or session ownership. For deployment integration, complete the provider steps directly on your private console.

For matched fixed-work experiments, pass `--work-ticks 240` with one synchronous pack and a sufficient deadline. The runner stops on the workload completion marker, checks completed operations, and retains the checksum. `--fixed-work` continues to divide per-tick load across packs in throughput experiments.

For connected-player verification, use a matching legitimate Bedrock client, provision a private test world and explicitly allowlist the account. Test a regular player and an operator separately, then repeat movement across generated and pregenerated terrain. Keep online authentication enabled.
