# Install, upgrade or roll back

Use Endstone 0.11.17 and Minecraft Bedrock Dedicated Server 1.26.70.3. Choose Windows x64 build 53798458 or Linux x86-64 build 53798479. Linux fixtures use Ubuntu 24.04. [Compatibility and executable hashes](compatibility.md)

## Clean install

1. Download the package and matching `SHA256SUMS`. On Windows use `Get-FileHash -Algorithm SHA256 -LiteralPath <archive>`. On Linux use `sha256sum <archive>`. Compare the digest with the line for that ZIP. [Published packages](https://github.com/BuilderH7X/endstone-optimizer/releases)
2. Stop the server through its console. Extract the ZIP and copy the platform's native plugin to `plugins/` under the Endstone server folder. The optional `optimizer-tools` executable runs separately.
3. Start and wait for `Server started.` Run `eo version` and `eo status` without a slash in the console. Begin with the Safe profile. [Commands and configuration](configuration.md)

## Upgrade or roll back

Stop the server and back up the world, the existing native plugin, and `plugins/optimizer/`. Replace the old binary, preserving its filename and the existing data folder. Start and confirm version, world identity and telemetry. Optimizer reads configuration schemas 1, 2 and 3.

For rollback, stop before restoring the previous binary. Restore the backed-up Optimizer configuration if it changed. Start and verify world state and normal operation. Changing the loader or BDS calls for a matching offline backup. Experimental world preparation can persist terrain changes. [World preparation recovery](world-pregeneration.md)

## Troubleshooting

| Symptom | Check |
| --- | --- |
| `eo` is missing | Look for native plugin load errors in the startup log. Confirm the platform filename, supported Endstone runtime and a single installed copy. |
| Reload rejected | Compare with the package's `config.example.json` and read the console error. Failed reloads preserve the current in-memory configuration. |
| TPS appears healthy during lag | Review sampled MSPT and local profiler captures. Short spikes can occur between samples. |
| No memory or hot-path data | Check that extended resources are enabled and the platform exposes the requested fields. |
| Report queued | Wait for the finished report identifier. One export can be pending at a time. |
| Manager offers a different version | Check Manager's version-specific release coverage. [Manager integration](manager-integration.md) |
