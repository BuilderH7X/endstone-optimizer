# Endstone Optimizer

**More add-ons. Less lag.**

Endstone Optimizer is an independent C++20 plugin for Minecraft Bedrock Dedicated Server and Endstone. Version 0.1.0 establishes server telemetry, diagnostics, and reproducible measurements for future engine optimization. Optimization modules are unavailable in Phase 1.

## Install

1. Use Endstone **0.11.16** with Bedrock **26.65** on Windows x64. See the [compatibility record](docs/compatibility.md).
2. Copy `endstone_optimizer.dll` into your Endstone server's `plugins/` directory and restart the server.
3. Run `eo status` in the server console. Edit `plugins/optimizer/config.json` and use `eo reload` to apply valid changes.

Linux x86-64 has a build preset and CI job. Runtime support requires separate validation. The plugin runs without Endstone Manager or client modifications.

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
| `endstoneoptimizer.read` (default everyone) | `/eo help`, `status`, `version`, `tps`, `stats`, `modules`, `compatibility` |
| `endstoneoptimizer.admin` (default operator) | `/eo benchmark start`, `stop`, `status`, `/eo report`, `/eo debug on\|off`, `/eo reload` |

Commands shown after the first entry on each row use the `/eo` prefix. The console omits the leading slash. To opt into recording, set `benchmark.enabled` to `true` and reload. Reports appear under `plugins/optimizer/reports/` as CSV, JSON, and Markdown. History is bounded and exports omit player names and addresses. The report identifies individual tick statistics as unavailable.

## Benchmark

See the [measurement protocol](docs/benchmarks/methodology.md), [baseline results](docs/benchmarks/phase1-baseline.md), and [six original workload packs](benchmarks/packs/README.md). Keep benchmark packs and their test worlds isolated. Monitoring overhead is reported in microseconds per sampled callback. Server CPU is reported as a percentage of one logical core.

## Development

[Phase 1 design and verification](docs/phase1.md) · [BDS architecture](docs/research/bds-architecture.md) · [Optimization feasibility](docs/research/optimization-feasibility.md)

Future phases cover advanced profiling, entity and AI processing, scripting, chunks, scheduling, memory and networking, compatibility, large workloads, and release engineering. See [contributing](CONTRIBUTING.md) for acceptance criteria and [security](SECURITY.md) for reporting.

Original source uses the [Apache License 2.0](LICENSE). [Third-party notices](THIRD-PARTY-NOTICES.txt) cover SDK and build dependencies.
