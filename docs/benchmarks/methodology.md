# Benchmark methodology

A is official vanilla BDS. B is Endstone alone. C is Endstone with monitoring. D will be reserved for a verified optimization configuration. Compare B and C to estimate monitoring cost, and eventually B and D for engine performance. Keep versions, world state, pack identities, simulation distance, view distance, authentication and hardware constant.

1. Provision the pinned server through the official launcher. After readiness, send `stop` in its console.
2. Build the native plugin and use a dedicated destination for each series. The runner creates fresh directories and world copies with distinct ports and an empty allowlist. Use `--world-template` with a known pregenerated world for the cached-chunk scenario.
3. Warm up for 60 seconds and record for 120 seconds by default. Use at least three independent trials per condition and five for primary results. The harness alternates order on each repeat.
4. Verify completion counters before attributing differences. Export raw samples, scenario and executable identity, per-trial metrics, variability, and pairwise differences. Retain the console logs locally.

```sh
python -m pip install -r benchmarks/requirements.txt
python -m endstone --server-folder runs/provision --no-interactive
python benchmarks/tools/run.py --runtime runs/provision --out runs/idle --plugin build/windows/endstone_optimizer.dll --scenario idle --variants A B C
python benchmarks/tools/run.py --runtime runs/provision --out runs/script --plugin build/windows/endstone_optimizer.dll --scenario script-heavy --packs 5 --fixed-work
```

Stage seed-controlled scenarios for idle, vanilla-world, entities, AI, script, cached/generated chunks and mixed load. Increase pack count through 0, 1, 5, 10, 20 and 50 with `--packs`. With `--fixed-work --weight 50`, packs share 50 requested calls per tick. With the same options without `--fixed-work`, every pack requests 50. If the fixed budget is smaller than the pack count, additional packs load and stay inactive. AI weight caps population rather than defining script calls per tick.

The comparative Endstone metric is sampled `status` output, collected at the same cadence in B and C. The command itself enumerates actors and chunks, so report cadence matters on large worlds. The optimizer's own history uses public getters and avoids world traversal. Vanilla has no equivalent sampler in this harness and should be compared on external measures only. CPU is user plus kernel time from the BDS process, normalized to one logical core, and RSS is the observed working set. A C callback cost includes timestamp acquisition, SDK/OS readings, ring write and diagnostics plus export polling. It excludes scheduler dispatch, the optional recording copy, and disk work performed by the report worker.

[BedPerf](https://github.com/LiteLDev/bedperf/tree/7dbb7d0f490c9a8e0d0d9b830953ce3f01b831a3) offers a useful future comparison with client-driven travel, world workloads, topology controls and instrumentation across loaders. Validate a pinned BedPerf environment and client protocol against the exact BDS build before relying on it. The Phase 1 runner covers headless monitoring and script workloads without BedPerf as a dependency.
