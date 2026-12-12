# Tick observation on Endstone 0.11.16

The public SDK exposes current and average MSPT and TPS. It lacks a completed-tick subscription or ring with sequence IDs. The pinned implementation measures elapsed server work in `EndstoneServer::endTick`, stores the latest duration, and updates rolling statistics. Polling the public value may repeat or omit observations. The scheduler runs inside the update and can only measure its own callback. Callback interval includes pacing, sleep and external delays. [Pinned implementation](https://github.com/EndstoneMC/endstone/blob/23cb5758bdc070888cb89ecd1541ef25c4305b5c/src/endstone/core/server.cpp) · [Pinned public interface](https://github.com/EndstoneMC/endstone/blob/23cb5758bdc070888cb89ecd1541ef25c4305b5c/include/endstone/server.h)

Spark 0.6.3 can report its observed tick baselines and select stacks from ticks above a duration. Its profile may expose included tick counts and per-window aggregates. These are distinct from a chronological stream of durations. Native execution sampling includes waiting and deliberate sleep unless filtered. CPU time from process or thread counters is separate from elapsed execution. [Spark commands](https://github.com/EndstoneMC/spark/blob/v0.6.3/docs/using-spark.md)

## Proposed upstream integration

Expose an opt-in completed-tick observer through an additive service or versioned extension surface. Preserve the existing `Server` vtable and loader ABI. An event payload should contain a monotonic sequence, monotonic completion timestamp, measured active elapsed duration, dropped-count semantics, and explicit measurement boundaries. A registered subscriber should receive callbacks on the server thread and copy only scalar data. Request a stable cancellation contract and tests for registration order, one callback per tick, teardown, overload, shutdown and absence of observers.

A before/after measurement must separate elapsed inter-tick interval, active update, intentional pacing, blocked time and CPU runtime. Subtracting sleep based on clock gaps cannot establish blocked time or CPU attribution. Where no downstream stack or CPU evidence exists, preserve the unknown category.

Phase 2 provides sampled MSPT histograms and thresholds, with `individual_ticks: null`. Windows and Linux should use the same upstream contract before claiming full completed-tick coverage.
