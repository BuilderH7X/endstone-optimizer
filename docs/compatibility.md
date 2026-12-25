# Compatibility

| Environment | Status |
| --- | --- |
| Windows x64, Endstone 0.11.17, Bedrock 26.70 | Build 53798458. Native plugin, pack conversion, stable Script API and profiling exercised. |
| Linux x86-64, Endstone 0.11.17, Bedrock 26.70 | Build 53798479 on hosted Ubuntu 24.04. Scope covers isolated native plugin and headless runtime fixtures. |
| Endstone 0.11.18, Bedrock 1.26.71.1 (26.71) | Separate compatibility candidate (opt-in via `-DENDSTONE_RUNTIME_SDK=0.11.18`). Outside the pinned v1.0.0/v1.1.0 runtime verification baseline until full BDS runtime smoke is completed. |
| Other reported versions | Outside the validated scope. Public telemetry may remain available if the SDK loader accepts the plugin. |

## Compatibility candidate: Endstone 0.11.18 / Bedrock 1.26.71.1

Endstone tag `v0.11.18` (published `2026-12-16`) resolves to commit `d90d27a2add4991c5fd24c6440bf80f3bedc92e5`. Builds can optionally target this SDK via `-DENDSTONE_RUNTIME_SDK=0.11.18` while preserving `0.11.17` as the default verified production baseline. Official upstream archive metadata from `EndstoneMC/bedrock-server-data` (`v2/release/1.26.71/metadata.json`):

| Bedrock 1.26.71.1 | Official archive SHA-256 |
| --- | --- |
| Windows x64 | `eb4e3845b3d4bb31b4bbb520fa0c102e4106e2f94df3dd9b17dc57273d2d29ed` |
| Linux x86-64 | `dfc2a3ff333d486442b774afac16ea1ef45bdb6f52bdd894add89573fbba2bb6` |

`runtime_support()` continues to report `Support::Supported` / `Support::Partial` exclusively for the verified `0.11.17` / `26.70` baseline until `1.26.71.1` completes isolated runtime validation.

## Runtime pins introduced in Phase 9

Endstone tag `v0.11.17` resolves to commit `8504e04d2660d616a33fbe0730419e357f27d840`. Builds fetch that exact Git commit and its source tree `4b6ff95161e69c149d85c1fcf4ce84425d5e9908`. Phase 9 recorded the tag archive SHA-256 `b02ca7f1016875d80c517353617607bcd0a79d9a97639ce0ad88311a18790ec5`. During final CI the archive bytes changed while the tag still resolved to the same commit. The Git revision pin keeps the build tied to the verified SDK source. SDK API and plugin ABI line remain **0.11**. Windows uses the clang-cl MSVC ABI and hosted Linux uses Clang with libc++. [Endstone release](https://github.com/EndstoneMC/endstone/releases/tag/v0.11.17)

| Bedrock 1.26.70.3 | Build | Official archive SHA-256 | Executable SHA-256 |
| --- | ---: | --- | --- |
| Windows x64 | 53798458 | `f6ab4f35d22a74bfe2cb578fe071d58a99ff37bda49baff455319dfd6a9cc82c` | `d3a63550e2a8c414941cfed0db71460ecf02b5abb62ce63d65eb9a44b6f684dd` |
| Linux x86-64 | 53798479 | `495b0440c31fe2eb721fe9a3c57144456dda202e70c464fac96dc501670560fb` | `99974bcda94f033a3b715e159a2b6b55da684a9fbe2eb9dfec1d4506f5ed46d7` |

The installed loader reports Minecraft `26.70`. The Windows executable reported branch `r/26_u7` and commit `35c6d72d7d56c0a74fe8c0b884e18194c54d87f7`. Stable Script API 2.11.0 ran in the isolated fixtures. Bedrock packages are provisioned from upstream and are outside the Optimizer artifacts. [Bedrock archive metadata](https://raw.githubusercontent.com/EndstoneMC/bedrock-server-data/ef2a55e45b2a7b2dd2f4a44b822d656f3f22985c/release/1.26.70/metadata.json) · [Script API changelog](https://learn.microsoft.com/en-us/minecraft/creator/scriptapi/minecraft/server/changelog?view=minecraft-bedrock-stable)

## Historical coverage through Phase 8

- Endstone tag `v0.11.16` resolves to commit `23cb5758bdc070888cb89ecd1541ef25c4305b5c`. SDK archive SHA-256 is `8441b2aafd289111a4002b50f49472adbc67250785f374bf3903eaa980295b3c`. SDK API/ABI line is **0.11**. [Endstone release](https://github.com/EndstoneMC/endstone/releases/tag/v0.11.16)
- The actual Windows BDS startup banner identified **1.26.65.1**, build **53624742**, branch **r/26_u6**, commit **cdafb75c90a160d7dd40adc9769f2485a4a76a05**. Its executable SHA-256 was `1dd638ca380b1f30156a814e7bf568932f04f977b504601817961f782609dc4e`. Endstone's API reports **26.65**. Binary identity comes from the isolated benchmark runner, since the public API supplies product versions.
- Endstone validates native metadata and loads the SDK-exported entry point. Native metadata uses the ID `optimizer` because Endstone reserves names beginning with `endstone` and requires lowercase identifiers. The console prefix is `EndstoneOptimizer` and the SDK produces `endstone_optimizer.dll` or `endstone_optimizer.so`. [Loader source at the SDK pin](https://github.com/EndstoneMC/endstone/blob/23cb5758bdc070888cb89ecd1541ef25c4305b5c/src/endstone/core/plugin/cpp_plugin_loader.cpp)
- Local build used clang-cl and lld-link **21.1.8**, CMake **3.31.8**, Ninja, MSVC STL **14.44.17.14**, and Windows SDK **10.0.22621** from the existing Manager toolchain. The available GCC/MinGW environment is outside the Windows SDK ABI. WSL was unavailable. Windows Performance Recorder is installed. Spark and Microsoft Script Profiler were evaluated as separate research tools.
- Hosted Linux used BDS **1.26.65.1** build **53624744**, SHA-256 `ae606d06f9803b4e56b6af7ae15fdc149736fb27096221a0ec082881e897b067`. Two same-world startups verified loading, commands, TPS/MSPT, recording, sampled incidents, HTML and clean shutdown. [Linux runtime smoke](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/48956732242)
- Phase 3 adds opt-in entity observations through the public SDK. The [hosted Linux Phase 3 runtime smoke](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/48961048679) verified commands, reports, ordered shadow validation, and local Spark execution and Script Profiler imports on build 53624744. The verified runtime does not activate any engine replacement. See the [module compatibility matrix](optimization-modules.md).
- Phase 4 exercises Script API **2.11.0** on the same pinned Windows and Linux executables. The released plugin uses stock Endstone. Connected-player coverage remains outstanding. [Phase 4 correctness](benchmarks/phase4-correctness.md)
- Phase 5 exercises the public chunk boundary on the same verified Windows and hosted Ubuntu executables. CPU topology uses native OS data, with unavailable fields encoded as null. Stock runtime support covers the observations and the local fixture. Connected-player behavior remains unverified. [Phase 5 runtime coverage](benchmarks/phase5-correctness.md)
- Phase 6 smoke verifies the pinned Windows and Linux lifecycle events and profiler exports with stock Endstone. The optional source patch is a separate development experiment. It is outside the standard support tier. [Phase 6 correctness](benchmarks/phase6-correctness.md)
- Phase 7 tested the stock plugin on Windows build 53624742 and hosted Ubuntu build 53624744. The new exporter uses the existing C++20 runtime and report commands on both. The optional actor-reserve patch has a distinct loader identity. [Phase 7 correctness](benchmarks/phase7-correctness.md)
- Phase 8 adds advice and a native offline toolkit for Windows and hosted Linux x86-64. Official pack optimization requires the exact supported Windows BDS executable. World preparation uses loaded-chunk observability and is experimental. [Phase 8 guide](phase8.md)
- Runtime version matches only establish this plugin's public telemetry support tier. The plugin has no mechanism to activate an engine hook. No binary identities are allowlisted for hooks.
