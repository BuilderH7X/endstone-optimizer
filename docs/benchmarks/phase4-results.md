# Phase 4 results

Benchmarks used Windows 11, Ryzen 5 7600X, 6 cores and 12 threads, 31.1 GiB RAM, Script API 2.11.0 and BDS 1.26.65.1 build 53624742. A is vanilla, B is stock Endstone 0.11.16, C uses the published v0.3 DLL and D uses v0.4 with optional features off. All four ran identical source bytes per scenario in fresh worlds generated with the same seed and with zero players.

| Scenario | Completed cases per variant | Failures and pending | Matching checksum | Pack SHA-256 |
| --- | ---: | --- | ---: | --- |
| Dimension | 360 | 0 and 0 | 129960 | `71a0dadd941f2a56aafd108ac352d969bb88584b5d8665fc10fae4dadde15e7a` |
| Mixed | 720 | 0 and 0 | 69816534 | `32e211353c3ebc507954f34c5a5259a57bebebb10c758bd53a48d69a858230e1` |

The local v0.4 DLL for these pairs had SHA-256 `757737439d97dd539f1c88f003c1758a9ef1ac40bb4b3fb20fabb30c4ca257f5`. The published v0.3 control DLL was `307001c7dcf84b9cd479c93932f3b289bec3623afda8d0b5cb5ac184ef8e0017`. The runner validates the upstream executable and records the staged plug-in digest before launch. A regression check relocated the source DLL after staging and verified that the resulting record still carried the correct digest. The controls test stock behavior. There was no eligible native optimization to compare on and off.

## Allocation and conversion probes

A 35-second exploratory capture of the repeated dimension workload completed 11,232 cases, checksum 4,088,711,680, with no failures. Mean sampled MSPT was 0.778, CPU 3.04% of one logical core and mean RSS 551.0 MiB. The Spark server-thread capture contained 8,912,879 bytes of sampled allocation weight at interval 524,287. The Microsoft profile contained 11,750 samples and attributed 31.2% of exported delta weight to the dimension binding. The native allocation capture does not isolate dimension wrapper allocations.

The entity probe completed 2,400 queries per condition and checked returned IDs, validity and types. Both runs reported zero failures and used pack SHA-256 `ceaf8ee37d5ee925a2246fb3ae31a898dc86929ce8a1eb2a4e04d1822e651f46`.

| Loaded chickens | Returned | Checksum | Mean sampled MSPT | CPU % of one core | Server-thread allocation weight | Script getEntities delta weight |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 25 | 60,000 | 74,911,200 | 3.679 | 5.30 | 69,730,171 sampled bytes | 174,679 µs |
| 100 | 240,000 | 291,001,200 | 4.157 | 9.74 | 214,433,383 sampled bytes | 260,212 µs |

These observations include ordinary actor updates, validation and array handling. They cannot isolate wrapper allocation, exact time per native call, or a performance change from optimization.

## Reproduce

```powershell
python benchmarks/tools/run.py --runtime runs/provision-verified --plugin build/windows/endstone_optimizer.dll --phase3-plugin path/to/v0.3.0/endstone_optimizer.dll --scenario script-dimension --variants A B C D --repeats 1 --warmup 5 --duration 16 --work-ticks 60 --interval 2 --out runs/phase4-dimension-contract
```

Replace the scenario with `script-mixed` for the second control. For a local profile, use `--variants G --spark-plugin <spark-path> --allocations` on the repeated dimension or script entity scenario. Import exports with `python benchmarks/tools/analyze.py --profile <cpu-profile> --profile <spark-profile> --trial <trial.json> --out <report-dir>`. Use `--server`, `--world` and `--static` to include local inventory and source-level hints. [Profiler detail](../profiling.md) · [Pack workloads](../../benchmarks/packs/README.md)
