# Compatibility

| Environment | Status |
| --- | --- |
| Windows x64, Endstone 0.11.16, Bedrock 26.65 | Native plugin runtime tested |
| Linux x86-64, Endstone 0.11.16, Bedrock 26.65 | Hosted Ubuntu 24.04 smoke has verified native plugin loading and local Spark and Script Profiler imports. |
| Other reported versions | Outside the validated scope. Public telemetry may remain available if the SDK loader accepts the plugin. |

- Endstone tag `v0.11.16` resolves to commit `23cb5758bdc070888cb89ecd1541ef25c4305b5c`. SDK archive SHA-256 is `8441b2aafd289111a4002b50f49472adbc67250785f374bf3903eaa980295b3c`. SDK API/ABI line is **0.11**. [Endstone release](https://github.com/EndstoneMC/endstone/releases/tag/v0.11.16)
- The actual Windows BDS startup banner identified **1.26.65.1**, build **53624742**, branch **r/26_u6**, commit **cdafb75c90a160d7dd40adc9769f2485a4a76a05**. Its executable SHA-256 was `1dd638ca380b1f30156a814e7bf568932f04f977b504601817961f782609dc4e`. Endstone's API reports **26.65**. Binary identity comes from the isolated benchmark runner, since the public API supplies product versions.
- Endstone validates native metadata and loads the SDK-exported entry point. Native metadata uses the ID `optimizer` because Endstone reserves names beginning with `endstone` and requires lowercase identifiers. The console prefix is `EndstoneOptimizer` and the SDK produces `endstone_optimizer.dll` or `endstone_optimizer.so`. [Loader source at the SDK pin](https://github.com/EndstoneMC/endstone/blob/23cb5758bdc070888cb89ecd1541ef25c4305b5c/src/endstone/core/plugin/cpp_plugin_loader.cpp)
- Local build used clang-cl and lld-link **21.1.8**, CMake **3.31.8**, Ninja, MSVC STL **14.44.17.14**, and Windows SDK **10.0.22621** from the existing Manager toolchain. The available GCC/MinGW environment is outside the Windows SDK ABI. WSL was unavailable. Windows Performance Recorder is installed. Spark and Microsoft Script Profiler were evaluated as separate research tools.
- Hosted Linux used BDS **1.26.65.1** build **53624744**, SHA-256 `ae606d06f9803b4e56b6af7ae15fdc149736fb27096221a0ec082881e897b067`. Two same-world startups verified loading, commands, TPS/MSPT, recording, sampled incidents, HTML and clean shutdown. [Linux runtime smoke](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/48956732242)
- Phase 3 adds opt-in entity observations through the public SDK. The [hosted Linux Phase 3 runtime smoke](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/48961048679) verified commands, reports, ordered shadow validation, and local Spark execution and Script Profiler imports on build 53624744. The verified runtime does not activate any engine replacement. See the [module compatibility matrix](optimization-modules.md).
- Phase 4 exercises Script API **2.11.0** on the same pinned Windows and Linux executables. The released plugin uses stock Endstone. Connected-player coverage remains outstanding. [Phase 4 correctness](benchmarks/phase4-correctness.md)
- Runtime version matches only establish this plugin's public telemetry support tier. The plugin has no mechanism to activate an engine hook. No binary identities are allowlisted for hooks.
