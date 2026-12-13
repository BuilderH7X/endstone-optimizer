# Install Endstone Optimizer

Use Endstone **0.11.17** with Minecraft Bedrock Dedicated Server **1.26.70.3**. The verified BDS builds are **53798458** on Windows x64 and **53798479** on Linux x86-64, exercised on Ubuntu 24.04.

1. Verify the downloaded ZIP against the release's SHA256SUMS. The SHA256SUMS inside the ZIP covers the plugin and the standalone tool.
2. Stop Endstone. Extract the download and copy **endstone_optimizer.dll** on Windows or **endstone_optimizer.so** on Linux into the server's **plugins/** directory.
3. Start Endstone. Run **eo version** and **eo status** in the server console. The plugin creates **plugins/optimizer/config.json** if the file is absent.
4. Optionally run the standalone **optimizer-tools** executable from the extracted directory. Keep it outside the server's plugin directory.

When upgrading, back up the stopped server's world, existing plugin, and **plugins/optimizer/**. Replace only the plugin binary. To roll back, stop the server and restore the previous binary and configuration if it was changed. Back up and restore the server separately when changing the Endstone or Bedrock version.

[Detailed installation, upgrade and rollback](https://github.com/BuilderH7X/endstone-optimizer/blob/main/docs/installation.md) · [Release downloads](https://github.com/BuilderH7X/endstone-optimizer/releases)
