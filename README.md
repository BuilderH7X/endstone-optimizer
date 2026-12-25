![Endstone Optimizer project banner](branding/project-banner.png)

# Endstone Optimizer

Native C++20 monitoring, performance diagnostics and reviewed tuning for Minecraft Bedrock Dedicated Server. BuilderH7X maintains this independent community plugin for Endstone.

[Project website](https://builderh7x.github.io/endstone-optimizer/) · [Published downloads and SHA-256 checksums](https://github.com/BuilderH7X/endstone-optimizer/releases) · [Documentation](docs/README.md) · [Apache-2.0](LICENSE)

| Runtime | Verified target |
| --- | --- |
| Endstone | 0.11.17 |
| Windows x64 | BDS 1.26.70.3, build 53798458 |
| Linux x86-64 | BDS 1.26.70.3, build 53798479 on Ubuntu 24.04 |
| Script API fixtures | Stable 2.11.0 |

[![Windows x64 build](https://github.com/BuilderH7X/endstone-optimizer/actions/workflows/windows.yml/badge.svg?branch=main)](https://github.com/BuilderH7X/endstone-optimizer/actions/workflows/windows.yml) [![Linux x86-64 build](https://github.com/BuilderH7X/endstone-optimizer/actions/workflows/linux.yml/badge.svg?branch=main)](https://github.com/BuilderH7X/endstone-optimizer/actions/workflows/linux.yml)

## Install

1. Download your platform ZIP and verify its SHA-256 using the manifest from the same release.
2. Stop Endstone and copy `endstone_optimizer.dll` or `endstone_optimizer.so` into the server's `plugins/` directory.
3. Start the server and run `eo version` and `eo status` in the console.

The server runtime is installed separately. Optimizer works independently of Endstone Manager and needs no client mod. [Install, upgrade, rollback and troubleshooting](docs/installation.md)

## Features

- Sample TPS and MSPT, inspect hardware and process metrics, and export CSV, JSON, Markdown and optional HTML. [Reports](docs/reports.md)
- Keep Safe by default. Balanced proposes reviewed stock BDS settings. Extreme can suggest view or simulation changes that affect gameplay. [Profiles and tuning](docs/advisor.md)
- Use native `optimizer-tools` to inspect authorized add-ons and check source suggestions against profile evidence. [Add-on advisor](docs/addon-performance-advisor.md)
- Convert copies of authorized packs using Mojang's converter on verified Windows BDS. Linux supports native inspection and tuning. [Pack conversion](docs/pack-optimization.md)
- Prepare Overworld chunks during maintenance with the experimental command. [World preparation](docs/world-pregeneration.md)

Try `eo hardware`, `eo advisor analyze`, `eo tune recommend` and `eo report html`. [Commands and configuration](docs/configuration.md)

## Measured results

| Scope | Result in the tested fixture |
| --- | --- |
| v1.1.0 streamed report export | On 36,000-row Windows `ReportExport` (5 trials): median wall time dropped **813.24 ms → 36.40 ms** (**22.3× faster**), heap allocations dropped **4,068,865 → 876** (**99.98% fewer**), and peak RSS dropped **100.18 MiB → 15.41 MiB**. [v1.1.0 release report](docs/releases/v1.1.0-report.md) |
| Stock BDS worker settings | Automatic reached 1,400 loaded chunks in 4.05 s versus 17.03 s with one worker. [Phase 9 core scaling](docs/benchmarks/phase9-core-scaling.md) |
| Modified add-on source | Dimension reference and immutable JSON reuse reduced sampled MSPT by about 11.5% and 19.6%, respectively, in separate equal-work fixtures. [Phase 9 paired comparisons](docs/benchmarks/phase9-runtime-migration.md) |
| Optimizer export (historical) | The Phase 7 exporter reduced standalone 36,000-row peak RSS by 22.9%. Phase 10 measured further reductions with equivalent report output. [Phase 7](docs/benchmarks/phase7-memory.md) · [Phase 10](docs/phase10.md) |
| Headless stability | Phase 9 two- and four-hour Ubuntu runs maintained a minimum sampled 20 TPS and reopened their saved worlds. [Endurance](docs/benchmarks/phase9-stability.md) |

Active engine modules and Optimizer engine workers are both **zero**. Individual tick distributions and unsupported engine counters remain unavailable. [Known limits and experimental features](docs/optimization-modules.md)

## Build and contribute

Use CMake 3.29+, Ninja and LLVM 18+. Windows uses an x64 Visual Studio developer shell with clang-cl, lld-link and the Windows SDK. Linux uses the `linux-clang` preset with Clang, LLD, libc++ and libc++abi. Python 3.11+ runs the offline tests.

```sh
cmake --preset windows-clang
cmake --build build/windows
ctest --test-dir build/windows --output-on-failure
```

[Development history](docs/development-history.md) · [Contributing](CONTRIBUTING.md) · [Security reporting](SECURITY.md) · [Third-party notices](THIRD-PARTY-NOTICES.txt)

Artwork supplied by BuilderH7X. Minecraft belongs to Mojang/Microsoft. Endstone is maintained by EndstoneMC.
