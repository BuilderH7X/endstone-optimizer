# Native optimization gating

The runtime support status refers to public telemetry. Verification of Windows build 53624742 and Linux build 53624744 is external and uses exact executable SHA-256 plus upstream banners. The plugin exports the reported public version and null native binary identity because the SDK does not supply the executable fingerprint. Neither digest is sufficient without a verified target, calling convention, object lifetime, allocator, exception behavior, owner thread, and conflict and cleanup contract.

The module record reports zero owned hook targets and null third-party hook detection. The admission check rejects absent implementations, unverified binaries, missing dependencies, unverified targets and targets declared by a different owner. Unit tests exercise the check with fixture claims. The release registers no real hook targets. A separately named loader provides no evidence of compatible targets. Phase 3 uses no native interception and avoids exposing stub activation settings.

If observation throws or ordered validation differs, the entity observer pauses until configuration reload. Live objects stay on the synchronous server thread. The report worker receives copied numeric data and metadata. [Runtime identities](../compatibility.md) · [Module status](../optimization-modules.md)
