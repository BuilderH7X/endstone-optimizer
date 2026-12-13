# Endstone Optimizer

Endstone Optimizer is an independent C++20 plugin for Minecraft Bedrock Dedicated Server and Endstone. Version 0.9.0 targets Endstone 0.11.17 and Bedrock 26.70 with the performance advisor, reviewed settings, native pack inspection, official Windows pack optimization, and experimental Overworld preparation. See [Phase 9](docs/phase9.md). The prerelease provides monitoring and native optimization research with zero active engine optimization modules and zero engine workers. Local profiling, flame graphs and opt-in entity observations remain available.

## Install

1. Use Endstone **0.11.17** with Bedrock **26.70** on Windows x64. See the [compatibility record](docs/compatibility.md).
2. Copy `endstone_optimizer.dll` into your Endstone server's `plugins/` directory and restart the server.
3. Run `eo status` in the server console. Edit `plugins/optimizer/config.json` and use `eo reload` to apply valid changes.

Linux x86-64 has a hosted build and an optional runtime smoke job. See the compatibility record for measured runtime coverage. The plugin runs without Endstone Manager or client modifications.

## Build and test

Use CMake 3.29+, Ninja and LLVM 18+. On Windows use an x64 Visual Studio developer shell with clang-cl, lld-link and the Windows SDK. Linux needs Clang 18, LLD and libc++/libc++abi development archives. The build fetches a checksum-pinned Endstone SDK and commit-pinned header dependencies.

```sh
cmake --preset windows-clang
cmake --build build/windows
ctest --test-dir build/windows --output-on-failure
```

On Linux use the `linux-clang` preset and `build/linux`. Python 3.11+ enables the pack generator test. Endstone's SDK selects the platform filename.

## Commands

| Access | Commands |
| --- | --- |
| `endstoneoptimizer.read` (default everyone) | `/eo help`, `status`, `version`, `tps`, `stats`, `modules`, `compatibility`, `ticks [histogram]`, `memory`, `threads` |
| `endstoneoptimizer.admin` (default operator) | `/eo benchmark start`, `stop`, `status`, `/eo report [html]`, `/eo profile status`, `/eo spikes`, `/eo hotspots`, `/eo addons`, `/eo optimize status`, `/eo entities stats`, `/eo report optimization`, `/eo debug on\|off`, `/eo reload` |

Commands shown after the first entry on each row use the `/eo` prefix. The console omits the leading slash. To opt into recording, set `benchmark.enabled` to `true` and reload. Reports appear under `plugins/optimizer/reports/` as CSV, JSON, and Markdown. History is bounded and exports omit player names and addresses. The report identifies individual tick statistics as unavailable.

## Phase 8 tools

Use `eo advisor analyze` for observed performance findings and `eo tune recommend` for reviewed configuration proposals. The release includes `optimizer-tools` for offline settings and pack inspection. [Phase 8 guide](docs/phase8.md)

## Benchmark

See the [Phase 8 results](docs/benchmarks/phase8-results.md), [Phase 7 results](docs/benchmarks/phase7-results.md), [Phase 6 results](docs/benchmarks/phase6-results.md), [Phase 5 results](docs/benchmarks/phase5-results.md), [Phase 4 results](docs/benchmarks/phase4-results.md), [Phase 3 results](docs/benchmarks/phase3-results.md), [Phase 1 baseline](docs/benchmarks/phase1-baseline.md) and [original workload packs](benchmarks/packs/README.md). Keep benchmark packs and their test worlds isolated. Monitoring overhead is reported in microseconds per sampled callback. Server CPU is reported as a percentage of one logical core.

## Development

[Phase 7 research](docs/phase7.md) · [Phase 6 research](docs/phase6.md) · [Phase 5 research](docs/phase5.md) · [Phase 4 research](docs/phase4.md) · [Phase 3 architecture](docs/phase3.md) · [Module status](docs/optimization-modules.md) · [Phase 2 architecture](docs/phase2.md) · [Profiling](docs/profiling.md) · [Reports](docs/reports.md) · [Phase 1 design and verification](docs/phase1.md)

Future phases cover entity and AI processing, scripting, chunks, scheduling, memory and networking, compatibility, large workloads, and release engineering. See [contributing](CONTRIBUTING.md) for acceptance criteria and [security](SECURITY.md) for reporting.

Original source uses the [Apache License 2.0](LICENSE). [Third-party notices](THIRD-PARTY-NOTICES.txt) cover SDK and build dependencies.
