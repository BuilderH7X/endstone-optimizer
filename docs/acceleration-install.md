# Install the Acceleration Update preview

| Platform | Endstone | Bedrock Dedicated Server | BDS build |
| --- | --- | --- | --- |
| Windows x64 | 0.11.18 | 1.26.71.1 | 54583804 |
| Linux x86-64 (Ubuntu 24.04 validation) | 0.11.18 | 1.26.71.1 | 54583820 |

1. Verify the downloaded ZIP against the accompanying SHA256SUMS. Extract it and verify every file listed in its internal SHA256SUMS. Run `sha256sum -c SHA256SUMS` on Linux or compare each file with `Get-FileHash -Algorithm SHA256 <file>` in PowerShell.
2. Back up the stopped server's world, plugin and `plugins/optimizer/` data. Use a disposable server and a copy of the world when testing an upgrade.
3. Copy the matching binary into `plugins/`. Use `endstone_optimizer.dll` on Windows or `endstone_optimizer.so` on Linux. Keep the standalone tool outside the server directory.
4. Start the pinned runtime and check `eo version`, `eo status` and `eo report` in the console. The preview identifies itself as `1.1.0-dev`. The plugin creates a configuration on a fresh install and reads existing supported schema versions.
5. Keep Safe for initial validation. Preview tuning offline and apply reviewed properties manually.

The Windows pairing passed an authenticated RakNet client test. Linux validation covers headless runtime and package behavior on Ubuntu 24.04. Both packages identify the exact build in BUILD.json.

## Upgrade and rollback

Keep v1.0.0 paired with Endstone 0.11.17 and BDS 1.26.70.3. Back up the world before changing BDS versions. To roll back, stop the preview and restore the previous runtime, plugin, configuration and pre-upgrade world together.

## Troubleshooting

If the plugin fails to load, check the OS and CPU architecture in BUILD.json, the exact runtime pairing and the binary digest. Confirm the disposable server's plugin directory contains only the intended Optimizer binary. Run the CLI with no arguments for usage. Keep the runtime versions, failing command and sanitized metrics with a report.
