# Phase 9 benchmark results

The test stack is Endstone 0.11.17 with Bedrock 1.26.70.3. Windows reference comparisons ran sequentially on a Ryzen 5 7600X. Hosted Linux stress and runtime compatibility tests ran on isolated Ubuntu 24.04 runners. All workloads in this record kept online authentication enabled and used an empty allowlist.

| Question | Verified result |
| --- | --- |
| Does the stock runtime upgrade change tick cost? | Two closely matched twenty-pack Windows pairs measured about 24–25% lower sampled mean MSPT. A third pair completed fewer operations on the new runtime. |
| Does a low worker cap change chunk readiness? | The stock automatic setting reached 1,400 loaded chunks in a median 4.05 s versus 17.03 s with one worker. |
| Does reviewed source reuse help? | With matched work, dimension reuse lowered sampled mean MSPT about 11.5% at fifty packs. Serializing a deeply frozen record once lowered it about 19.6% in a separate original fixture. |
| What combined load sustained the threshold? | On the four-logical-processor hosted runner, twenty mixed packs and 250 entities sustained 20.00 sampled TPS. Fifty mixed packs and about 500 entities stopped on overload in all three trials. |
| Did archives or prepared terrain improve startup? | They passed behavior and readiness checks. The measured startup ranges did not establish a speedup in either fixture. |
| What changed with region cycling? | It increased Windows private commit in all four configurations, including bare Bedrock. The Optimizer callback averaged about 25 µs with monitoring active in the two reference trials. |

See the [runtime migration](phase9-runtime-migration.md), [CPU scaling](phase9-core-scaling.md), [stress ladders](phase9-extreme-stress.md), [memory controls](phase9-memory.md), and [stability runs](phase9-stability.md) for workloads, limits and reproduction. Versioned report metadata distinguishes measured runtime samples from unknown engine internals. The earlier headless comparison fixtures omitted the stock BDS packet-limit file while staging the server. The updated staging fixture retains that file. Phase 9 reports zero active Minecraft engine optimization modules and zero Optimizer engine workers. The [connected test](../multiplayer-verification.md) verifies one authenticated Windows client.
