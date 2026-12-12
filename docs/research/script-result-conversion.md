# Script result conversion and alternate targets

Phase 3 ran 2,880 large-result queries returning 288,000 results. Script profile weights did not scale cleanly with return counts. Phase 4 fixed-work probes compared 25 and 100 chickens and recorded 2,400 completed queries per condition. The allocated byte weight rose in the larger condition. Array creation, actor ticking and validation all coexist in that sample. [Phase 3 results](../benchmarks/phase3-results.md) · [Phase 4 results](../benchmarks/phase4-results.md)

| Target | Investigation and remaining gate |
| --- | --- |
| Entity result conversion | The public SDK can enumerate native plugin adapters. Phase 4 checks reported cardinality, unique IDs, validity and types. A production replacement requires runtime-owned ordered descriptors, query option parity, exception mapping, result freshness, invalidation and wrapper ownership. |
| Block and component | Phase 4 checks loaded block type and location plus a stand-alone item's durability component. Reuse requires a verified contract for chunk unload, mutations and component lifetime. |
| Dynamic properties | Two packs with the same key kept distinct values through restart. Any coalescing needs contract evidence for namespace, persistence, deletion and immediate visibility. |
| Callbacks | Fixed-work tests count delivery and drain queued callbacks. Schedule changes require verified cancellation, order and timing. |
| Allocations | Spark sampled allocation weights alongside a separate Script CPU profile. Neither capture ties wrapper creations or frees to a particular conversion call. |

Runtime data and documentation supply probes for further research. The replacement boundary is unavailable for each target. A future shadow comparison must observe one original result and an independently safe prediction. Calls that mutate world state execute only once.
