# Hardware tuning

```sh
optimizer-tools tune balanced server.properties > plan.json
optimizer-tools review server.properties plan.json fresh-review-directory
```

The review command writes a new `server.properties.reviewed` copy. It verifies original property values and preserves unrelated lines, comments and line endings. Review the diff, back up the original, stop the server, and apply the approved copy manually. Roll back by restoring the original and restarting.

The Balanced profile may suggest comparing a tight explicit `max-threads` cap against BDS automatic (`0`). Consider concurrent services and compare completed work with sampled latency. Extreme suggestions for view or simulation distance change gameplay range and require separate review. Authentication, watchdog and unrelated settings are outside the review tool. OS scheduling remains in control. [Official server properties](https://learn.microsoft.com/en-us/minecraft/creator/documents/bedrockserver/server-properties) · [Phase 5 affinity results](benchmarks/phase5-core-scaling.md)
