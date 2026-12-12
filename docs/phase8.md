# Phase 8 — Practical performance tools

Phase 8 adds a performance advisor, reviewed settings, native add-on inspection, a Windows integration for Microsoft's official pack optimizer, and experimental Overworld preparation. Standard monitoring runs on stock Endstone 0.11.16. The release reports zero active Minecraft engine optimizations and zero Optimizer engine workers.

- [Advisor and profiles](advisor.md)
- [Hardware tuning](hardware-tuning.md)
- [Add-on inspection](addon-performance-advisor.md)
- [Official pack optimization](pack-optimization.md)
- [Overworld preparation](world-pregeneration.md)
- [Benchmarks and verification](benchmarks/phase8-results.md)

Endstone Manager stays a separate project. Advisor exports provide versioned local `advisor`, `tuning`, and `optimization` data. The earlier development patches remain reviewable. An authenticated 26.65 client and a supported interface for stage timing, owned work, and ordered completion are still needed for connected engine experiments. [Draft upstream interface request](research/network-native-boundaries.md#draft-upstream-interface-request)
