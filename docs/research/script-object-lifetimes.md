# Script object lifetimes and isolation

| Kind | Required contract before reuse |
| --- | --- |
| Dimension | Scope associations to world and realm generation. Preserve the existing wrapper factory and reference identity. Invalidate before realm reset, world teardown or dimension changes. |
| Entity | Account for despawn, invalid handles, ID reuse, filters, ordered snapshots and fresh result arrays. |
| Block/component | Bind to chunk and underlying component lifetime. Verify unloaded states, mutation visibility, and exceptions. |
| Dynamic property | Preserve pack ownership, immediate reads, persistence and deletion. The same string key can hold distinct values in different packs. |
| Callbacks/items | Preserve cancellation, delivery order, exception behavior and item clone ownership. Do not carry handles or callbacks beyond realm lifetime. |

Phase 4 measured same-callback dimension identity, loaded block access, stand-alone item cloning, pack storage and same-world restart. Held references across dimension unload and script reload remain unverified. [Correctness record](../benchmarks/phase4-correctness.md)
