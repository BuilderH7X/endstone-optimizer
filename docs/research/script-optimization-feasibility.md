# Script optimization feasibility

| Candidate | Stock access | Required instrumentation and platform work | Main correctness risk |
| --- | --- | --- | --- |
| Dimension lookup | C++ adapter and public Script API | Bounded timing of argument decoding, resolution and wrapper return. A versioned runtime-owned resolver for each executable and ABI. | Wrapper identity, realm lifetime, bad identifier behavior |
| Entity conversion | C++ enumeration and public Script API | Ordered runtime descriptors, paired conversion and allocator observations | Despawn, fresh arrays, filters and order |
| Block/component | Public getters | Chunk and wrapper lifetime plus separately measured conversion cost | Stale chunks, block mutation, ownership |
| Dynamic property | Pack-scoped Script API | Explicit write visibility, storage and namespace requirements | Cross-pack contamination and persistence |
| Callbacks | Public scheduler | Instrumented dispatch and an ordering/cancellation contract | Lost events or gameplay timing changes |
| Native allocation | Local sampled captures | Allocation ownership, lifetime and per-binding attribution on each platform | Sharing mutable objects or changing allocator ownership |

Dimension resolution has the strongest existing hotspot evidence. Other targets remain unquantified at the stage a native module could change. Version hashes alone cannot establish a supported callback, calling convention, lifetime, thread, or ABI.

For Phase 5, obtain a supported upstream dimension-resolver development build. Use it to isolate cost and test a minimal post-validation fast path with unchanged packs. Pause transparent Script API replacements if maintainers cannot provide a supported seam. Add-on developers can independently measure short-lived reference reuse for repeated lookups in their own callbacks. The Phase 2 source-level comparison supports testing that option where the lookup is hot. [Resolver design](script-dimension-optimization.md) · [Measured results](../benchmarks/phase4-results.md)
