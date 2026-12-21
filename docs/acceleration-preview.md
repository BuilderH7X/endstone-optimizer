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

Engine generation and recovery are open. The pinned SDK exposes chunk observations without a supported non-ticking retention lease. The RAM chunk cache is unavailable.

Stable promotion requires exact-commit package verification, long-duration evidence where feasible, and authenticated-client checks for joining, movement, exploration, teleportation, dimension changes and inventory persistence. The public stable release remains v1.0.0.
