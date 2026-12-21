# Hardware tuning

```sh
optimizer-tools tune balanced server.properties > plan.json
optimizer-tools review server.properties plan.json fresh-review-directory
```

The review command writes a new `server.properties.reviewed` copy. It verifies original property values and preserves unrelated lines, comments and line endings. Review the diff, back up the original, stop the server, and apply the approved copy manually. Roll back by restoring the original and restarting.

Use `eo hardware` to inspect the startup OS topology and affinity snapshot. Logical processors include SMT siblings when enabled. The startup affinity may differ from machine-wide processor counts or later process restrictions. The Windows reference tests covered allocations up to six physical or twelve logical processors. Larger allocations require workload-specific tests.

The Balanced profile may suggest comparing a tight explicit `max-threads` cap against BDS automatic (`0`). Consider concurrent services and compare completed work with sampled latency. The Acceleration preview adds Performance, which may suggest a shorter view distance. Extreme can also suggest a shorter simulation distance. Both affect gameplay range and require separate review. Authentication, watchdog and unrelated settings are outside the review tool. OS scheduling remains in control. [Official server properties](https://learn.microsoft.com/en-us/minecraft/creator/documents/bedrockserver/server-properties) · [Phase 9 worker and affinity results](benchmarks/phase9-core-scaling.md)
