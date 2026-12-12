# Phase 7 correctness

- The component fixture runs the v0.6 and v0.7 report implementations in fresh processes, alternating the order across five pairs. For 0, 1, 3,600 and 36,000 samples it compares CSV, Markdown and pretty JSON bytes. The comparison replaces the two elapsed timings with fixed tokens after validating their values.
- Native CTest verifies report schema and exact pretty-JSON encoding, null readings, history order and UTF-8 rejection. Invalid UTF-8 leaves neither a published JSON file nor its temporary file. The existing report worker reports the error, and CSV and Markdown can already have been written.
- Real-server smoke runs on the Windows 53624742 and hosted Linux 53624744 builds. The standard fixture exercises a same-world restart, native chunk lifecycle, shadow validation, add-on persistence, bounded reports, Script Profiler and local Spark imports.
- The loader patch and its timing probe are separate from the ordinary plugin package. The bounded reserve leaves the scan filters, adapter creation, pointer lifetime and actor order under Endstone's existing contract. The Linux comparison exercised both freshly built wheels against the exact same BDS hash and verified 20,000 ordered actor visits per timed batch.

## Authenticated client checklist

The Windows test host has Minecraft UWP 1.26.7003.0, from the 26.70 client line. Mojang documents protocol 2259 for 26.70 and 2225 for the pinned server line 26.65. A matching authorized client was unavailable. Headless witnesses cover chunk generation and server lifecycle. Client packet order, encryption, negotiation, RTT and transmitted bytes remain unmeasured. [26.70 protocol](https://github.com/Mojang/bedrock-protocol-docs/releases/tag/v1.26.70) · [26.65 protocol](https://github.com/Mojang/bedrock-protocol-docs/releases/tag/v1.26.65)

1. Start a disposable isolated BDS instance with its verified 26.65 executable, stock Endstone, `online-mode=true`, an explicit allowlist of authorized test accounts and a separate test world and port.
2. Use a matching Bedrock client on another permitted LAN device. Connect while authenticated. Record server and client versions, transport settings, spawn, chunks received, and whether the required test resource pack applied.
3. Repeat movement, long-distance teleport, Overworld/Nether transitions, original custom mob interaction, inventory changes and disconnect/reconnect. Verify visible state and inventory on both sides. If another matching authorized player is available, compare observations while both clients move through one area with different visibility and network state.
4. Repeat the sequence on stock and candidate only if a future integration affects networking. Capture timings, packet counts and sizes with supported diagnostics. Record client delay and network RTT separately from processing time. Keep account details, worlds, raw payloads and profiler files private.
