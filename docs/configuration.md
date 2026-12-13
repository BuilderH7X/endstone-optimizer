# Commands and configuration

In game use `/eo`. The server console omits the slash. The command uses `endstoneoptimizer.read` (everyone by default). Operator actions also require `endstoneoptimizer.admin`.

| Access | Actions after `eo` |
| --- | --- |
| Read | `help`, `status`, `version`, `tps`, `stats`, `modules`, `compatibility`, `ticks [histogram]`, `memory`, `threads`, `hardware` |
| Operator | `benchmark start\|stop\|status`, `report [html\|optimization]`, `reload`, `debug on\|off` |
| Operator | `advisor status\|analyze\|export`, `tune recommend`, `spikes`, `addons`, `hotspots [native\|scripts]`, `profile status` |
| Operator | `entities stats\|types\|dimensions\|density\|queries\|hotspots`, `optimize status\|modules\|conflicts\|validation\|diagnostics`, `optimize info <module>` |
| Operator | Experimental `pregenerate start confirm`, `pregenerate status\|pause\|resume\|cancel` |

Legacy `optimize enable` and `disable` explain the disabled engine activation gate. The `ai`, `collision`, `pathfinding` and `cache` diagnostics report available capabilities.

Edit `plugins/optimizer/config.json` and run `eo reload` with recording stopped. Use schema 3 for new configurations. Schemas 1 and 2 still load with their applicable defaults. [Complete example](../config/config.json)

| Section | What it controls |
| --- | --- |
| `general` | Enable state, profile and verbose diagnostics. |
| `telemetry` | Sampling cadence in ticks and bounded history capacity. |
| `diagnostics` | Logging severity and thresholds for slow samples and callback overhead. |
| `benchmark` | On-demand recording for benchmark exports. |
| `analysis` | Optional process resources and sampled lag incident settings. |
| `entity_analysis` | Optional loaded-actor observations, sampling cadence, retained count and shadow comparison. |
| `adaptive` | Defers optional actor scans under sustained pressure. |

[Profiles](advisor.md) · [Report interpretation](reports.md) · [World preparation](world-pregeneration.md)
