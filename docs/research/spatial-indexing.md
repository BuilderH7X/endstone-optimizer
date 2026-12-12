# Research spatial index

The original C++ fixture uses a bounded grid of 16-block horizontal cells over one immutable point snapshot. It applies a precise circle predicate in the selected dimension and sorts matching input positions to preserve ordering. Randomized and boundary fixtures compare it with a linear scan. The grid is rebuilt per research query and has an input cap of 8,192 points and radius cap of 256. Construction overhead is part of the trade-off. There is no production index allocation.

Spatial hashing or chunk/section grids may be useful when many nearby searches amortize maintenance. Dense cells offer little pruning, and an index can lose on a single query. Tree indexes trade more construction and update cost for range pruning at variable density. All require correct spawn, removal, moves, teleportation, resizing, dimension transitions, loading/unloading and teardown. Same-tick mutation invalidates a copied world view. These conditions are unverified for a replacement BDS index.

A cache would need a lifetime key, mutation epoch, owner, memory limit, original-order contract and fallback for unknown invalidation. The release exposes no mutable actor cache. The fixture's immutable input has no invalidation events because its lifetime ends with the query.
