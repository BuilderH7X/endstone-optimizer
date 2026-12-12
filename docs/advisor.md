# Performance advisor and profiles

Use `eo advisor status`, `eo advisor analyze`, or `eo advisor export`. Exports are local under `plugins/optimizer/reports/`. These commands require `endstoneoptimizer.admin`. `eo hardware` shows the OS topology snapshot and startup CPU mask.

The advisor needs at least four valid samples spanning 60 seconds within the last 120 seconds. It marks old telemetry stale based on the sampling cadence. Sustained tick-budget pressure leads to a scoped profiling recommendation. It cannot identify a Script API, AI, storage or network cause from sampled TPS and MSPT. Expensive Optimizer callbacks and low OS memory headroom can support narrower observations. CPU and I/O totals are process-wide and the OS memory view may differ from container limits. With at least 90 seconds of readings and stable sampled player counts, the advisor can flag a recent MSPT increase between two populated windows. Equivalent work still requires operator verification.

| `general.profile` | Behavior |
| --- | --- |
| `safe` | Default. Uses the current server settings. |
| `balanced` | Can suggest comparing a low explicit worker cap with BDS automatic on dedicated hardware. |
| `extreme` | Can propose lower view or simulation distances. This can affect farms, mobs, and exploration. |

`eo tune recommend` shows the applicable preview. All profiles require offline review and a restart for settings changes. [Settings workflow](hardware-tuning.md)

Enable `adaptive.enabled` to defer optional actor scans after 15 seconds of sustained pressure and resume them after 30 seconds of recovery. Telemetry and benchmark cadence remain fixed. The advisor exposes the skipped scan count and age of the last actor sample. Reload clears the controller state. Configurations using schemas 1–3 still load. To downgrade to v0.7, set the profile to `safe`.

Use `optimizer-tools compare BASELINE_REPORT CURRENT_REPORT` for advisor exports from a repeatable workload. The command checks common metadata, settings, observed player count and topology before reporting metric changes. Confirm equivalent work, exact binary identities, pack versions and world snapshots before interpreting a change.
