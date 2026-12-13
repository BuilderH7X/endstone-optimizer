# Endstone Optimizer launch copy

Publish the following copy when v1.0.0 and its verified downloads are public.

## GitHub release

Endstone Optimizer v1.0.0 brings native C++20 server monitoring and performance diagnostics to Endstone 0.11.17 and Bedrock Dedicated Server 1.26.70.3. Verified builds are 53798458 on Windows x64 and 53798479 on Linux x86-64 with Ubuntu 24.04.

Sample TPS and MSPT, inspect hardware and add-on workloads, and export diagnostics. Review Safe, Balanced and Extreme tuning recommendations before applying them. The Windows toolkit also stages authorized packs for Mojang's converter. The release includes BuilderH7X's project artwork and platform packages containing the native plugin, standalone tool, example configuration, install guide and license notices.

In the earlier Phase 9 Windows fixtures, stock BDS automatic workers reached 1,400 loaded chunks in 4.05 seconds versus 17.03 seconds with one worker. In the Phase 10 reruns, reviewed dimension reference reuse and immutable JSON reuse reduced sampled MSPT by approximately 33% and 21% in separate modified-source fixtures. In the Phase 10 native report test, streaming CSV reduced standalone peak export RSS by about 4% compared with Phase 9. Production engine modules and Optimizer engine workers both report zero. [Benchmarks and limits](https://github.com/BuilderH7X/endstone-optimizer/blob/main/docs/phase10.md)

The candidate kept 20 sampled TPS through a four-hour hosted Linux fixture, completed 11.52 million operations without a measured workload failure, and reopened its saved world. An authenticated Windows client verified movement, reconnect, a Nether round trip and inventory persistence.

[Website](https://builderh7x.github.io/endstone-optimizer/) · [Install and rollback](https://github.com/BuilderH7X/endstone-optimizer/blob/main/docs/installation.md) · [Development history](https://github.com/BuilderH7X/endstone-optimizer/blob/main/docs/development-history.md)

## Discord

Endstone Optimizer v1.0.0 is out for Windows x64 and Linux x86-64. It gives Bedrock admins native TPS/MSPT monitoring, lag reports, hardware-aware tuning and add-on diagnostics. Runs on Endstone 0.11.17 with BDS 1.26.70.3. [Downloads and SHA-256](https://github.com/BuilderH7X/endstone-optimizer/releases) · [Benchmarks and install guide](https://builderh7x.github.io/endstone-optimizer/)

## Social

Endstone Optimizer v1.0.0 is available for Windows and Linux. Native Bedrock server monitoring, add-on diagnostics and reviewed hardware tuning for Endstone 0.11.17 and BDS 1.26.70.3. [Downloads and benchmarks](https://builderh7x.github.io/endstone-optimizer/)

## Detailed development summary

The first phases established bounded telemetry, sampled lag windows, profiling and safe entity observations. Script API fixtures added fixed-work correctness and persisted properties. Owner-thread chunk and entity experiments clarified the limits of supported SDK execution. Export allocation improvements, adaptive diagnostic budgeting and the native add-on toolkit delivered effects within their measured scopes. The 0.11.17 migration added wider stress evidence and real client validation. Phase 10 finished native package verification, deployment, documentation and public branding. [Ten-phase development record](development-history.md)
