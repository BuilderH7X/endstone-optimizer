# Phase 4 correctness

- Matched vanilla BDS, Endstone, v0.3 and v0.4 produced equal fixed-work counts, checksums and pack hashes. [Windows results](phase4-results.md)
- Both Windows and hosted Ubuntu smoke runs exercised same-ID and different-ID wrapper behavior, all three identifiers and unknown-ID exceptions on each of two same-world starts. Each produced 180 cases with checksum 32,580. A separate public SDK fixture matched 12,000 C++ name lookups with zero mismatches on each startup. [Dimension research](../research/script-dimension-optimization.md)
- Two packs stored different values under the same key in the same world and recovered their own values after restart. The mixed pack also tests immediate property read and delete, callback delivery, loaded block access, item clone independence and a durability component.
- Smoke coverage rejects a malformed schema 1 configuration, reloads valid schemas 1 and 2, restores schema 3, rejects activation for the unavailable dimension module, and exports benchmarks and local Spark and Script Profiler captures. The runner rejected an invalid executable fixture before staging.
- Earlier lifecycle tests cover entity spawn, teleport, damage, property and removal. Exhaustive wrapper invalidation, block mutation and unload behavior remain unverified. [Phase 3 tests](phase3-correctness.md)

A matching authorized connected client was unavailable. For manual coverage, use a protocol-compatible 26.65 client, join an isolated allowlisted test world through normal authentication and repeat join/leave, death/respawn, travel, item transfer, block place/break and save/restart in the stock and plugin conditions. Keep pack hashes identical while recording visible outcomes, callback ordering and handles after despawn and chunk unload.
