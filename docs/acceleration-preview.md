# Acceleration Update owner-review preview

The C++20 plugin identifies itself as `1.1.0-dev`. The preview targets Endstone 0.11.18 with BDS 1.26.71.1. See [installation and compatibility](acceleration-install.md) and [benchmark evidence](v1.1.0-development-progress.md). In the ZIP, these guides are INSTALL.md and BENCHMARKS.md.

## Included

- Native sampled TPS, MSPT, resource and incident telemetry.
- Offline auditing of selected version 2 add-on manifests for missing or ambiguous UUID requirements, duplicates, numeric version differences and cycles.
- Offline exact-count and radius chunk plans with negative-coordinate support. The tool performs no generation.
- Contiguous snapshots of wrapped report history and measurement of explicit report preparation on the server thread.
- Safe, Balanced, Performance and Extreme profiles. Performance can suggest view distance and eligible worker-cap changes for manual review. Extreme can additionally suggest simulation distance. The versioned `optimization.acceleration` field exposes profile and module state.

## Research and release gates

Executable prewarming regressed in the independent Linux repeat. Report parallelism benefited large immutable calculations and regressed at 256 rows. Both remain research. Native engine and network hooks remain disabled.

Engine generation and recovery are open. The pinned SDK exposes chunk observations without a supported non-ticking retention lease. The RAM chunk cache is unavailable. The [chunk API proposal](chunk-api-proposal.md) describes the remaining SDK contracts. Immediate mimalloc purging reduced Linux RSS but raised sampled p95 MSPT in both comparisons, so the preview uses the existing allocator policy.

The pinned Windows preview passed an authenticated RakNet client check covering join, reconnect, movement, chunk exploration, teleportation, a Nether round trip, inventory and block persistence, and add-on activity across a graceful restart. The Linux package and NetherNet have headless evidence. Two-hour controls reproduced late RSS growth with Optimizer absent, including standalone BDS with add-ons. The Linux pressure fixture saved and reopened the world after a chunk operation timed out and recovered when the soft limit was lifted. The recommendation is conditional owner approval for monitoring and offline tools. See BENCHMARKS.md for the measured scope and release gates. The public stable release remains v1.0.0.
