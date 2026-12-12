# Dimension lookup investigation

Phase 2 compared repeated retrieval with source-level reference reuse at equal recorded work. Both cases completed 7,680 operations with checksum 1,331,142,656. Sampled MSPT was 0.953 and 0.812, respectively. The repeated-call script profile attributed 49.6% of exported delta weight to the binding. This is one comparison between two authored pack versions. [Phase 2 evidence](../benchmarks/phase2-results.md)

The Phase 4 C++ fixture matched 12,000 public SDK name lookups on each startup against the three vanilla adapter references held within that callback. It verified type and missing-name behavior. A direct attempt to compile the internal integer overload against the public Level interface failed. The fixture demonstrates access to the adapter registry. Access to the JavaScript binding still requires a runtime extension.

The fixed JavaScript workload found that consecutive same-ID returns passed `Object.is`, different IDs yielded distinct wrappers and an unknown ID threw. A separate Windows startup probe across vanilla BDS, stock Endstone and v0.4.0 found that bare and `minecraft:`-qualified names returned canonical IDs. `Overworld`, `end`, an empty string and an unknown string threw `Error`. A number threw `TypeError`. Explicit `undefined` threw `InvalidArgumentError`. Error messages and lifetime across realms were outside the tested scope. [Correctness](../benchmarks/phase4-correctness.md)

## Proposed upstream change

First obtain a supported development build with a versioned read-only capability that times argument decode, canonical resolution, and wrapper return separately in a bounded diagnostic window. Require executable identity, scheduler/thread rules, lifecycle and teardown, ownership, and baseline rules for illegal, missing and unsupported dimensions.

If canonical resolution accounts for meaningful cost, evaluate a realm-local fast path after existing argument validation. Return a runtime-owned opaque dimension result to the usual wrapper factory. Use the ordinary resolver for unsupported identifiers, missing dimensions, unknown realms or any mismatch. Invalidate before teardown or realm replacement and preserve exception mapping, object identity, and scheduling. Require read-only shadow comparisons, a kill switch and equivalent outcomes with identical add-on files on each verified ABI. No runtime seam or corresponding development build was available to implement this change in Phase 4.
