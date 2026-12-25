# Endstone Optimizer development history

Earlier claims apply to the runtime described by each benchmark.

| Phase | Delivered | Research decisions and evidence |
| --- | --- | --- |
| 1. Native foundation | Independent C++20 plugin, sampled telemetry, bounded history and exports. | Measured observation overhead first. [Design](phase1.md) · [Baseline](benchmarks/phase1-baseline.md) |
| 2. Performance analysis | Incident detection, HTML dashboards, profile import and flame graphs. | SDK readings support sampled lag patterns. [Design](phase2.md) · [Results](benchmarks/phase2-results.md) |
| 3. Entity and AI | Opt-in entity observations and ordered parity fixtures. | Collision, AI and pathfinding internals lacked supported hooks. [Design](phase3.md) · [Results](benchmarks/phase3-results.md) |
| 4. Script API and add-ons | Original stable Script API workloads and same-world property checks. | Source-level reference reuse could be measured. Native substitution remained constrained by result ownership. [Design](phase4.md) · [Results](benchmarks/phase4-results.md) |
| 5. Engine and multicore | CPU topology, stock worker and affinity comparisons, chunk observation. | Live engine operations require supported ownership contracts. [Design](phase5.md) · [Scaling](benchmarks/phase5-core-scaling.md) |
| 6. Runtime integration | Chunk lifecycle parity on the owner thread and a development patch for temporary event storage. | The local patch remained a separate verification build. [Design](phase6.md) · [Results](benchmarks/phase6-results.md) |
| 7. Memory and networking | Reserved report capacity, moved buffers and streamed JSON. | Codec and actor allocation probes remained outside the shipped engine path. [Design](phase7.md) · [Memory](benchmarks/phase7-memory.md) |
| 8. Adaptive diagnostics | Hardware advisor, profiles, bounded scan deferral, pack inspection and experimental Overworld preparation. | Configuration changes require human review. Loaded targets give partial preparation evidence. [Design](phase8.md) · [Results](benchmarks/phase8-results.md) |
| 9. Migration and stress | Endstone 0.11.17, BDS 1.26.70.3, verified archive conversion, stress ladders and an authenticated Windows client session. | Guarded cases establish fixture limits. Manager remained independent. [Design](phase9.md) · [Results](benchmarks/phase9-results.md) · [Client](multiplayer-verification.md) |
| 10. Release engineering | Branding and site, native packaging, bounded configuration reads, streamed CSV and release validation. | Engine activation stays gated by supported SDK contracts. [Validation](phase10.md) |
| 11. v1.1.0 — More Optimization And Fixes! | Streamed zero-DOM report export, direct HTML series rendering, O(log N) rolling windows, packed entity cell maps, symlink/RateLimit/Pregeneration hardening, opt-in Endstone 0.11.18 SDK option, and 8-module API dependency roadmap. | Measured 22.3× faster and 84.6% lower peak RSS on 36,000-row exports. Engine modules remain API-blocked (active count 0). [Release report](releases/v1.1.0-report.md) · [API roadmap](api-dependency-roadmap.md) |

Future research can explore supported upstream native boundaries, Script API and chunk preparation, safe gameplay parallelism, compression, entity operations, multiplayer coverage, and stronger add-on and Manager tooling. Production claims require workload and correctness evidence.
