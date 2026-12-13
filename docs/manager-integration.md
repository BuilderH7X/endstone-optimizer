# Optional Endstone Manager integration

Endstone Optimizer is a standalone native plugin. Endstone Manager is a separate C++20 and Qt desktop application, with independent installation and releases.

Manager 1.0.1 can offer the official Optimizer 0.9.0 archive during Quick Setup for the matching Endstone 0.11.17 and Bedrock 26.70 pairing. This is opt-in. Manager verifies the SHA-256 published alongside the platform archive, checks archive contents during extraction, validates the native plugin, and installs the plugin while the server is stopped.

To view an advisor report, generate it with `eo advisor export` in the server console and open **Performance → Optimizer status** in Manager. The view reads a bounded versioned export underneath the selected server's `plugins/optimizer/reports/` directory. Where available, the authenticated Windows companion identifies the loaded plugin. The integration requires no additional listener.

Use exports to compare measured TPS/MSPT and review hardware recommendations. Both the report and Manager's own telemetry remain observational. Standard exports show zero active engine modules and zero Optimizer engine workers.

[Endstone Manager](https://github.com/BuilderH7X/endstone-manager)
