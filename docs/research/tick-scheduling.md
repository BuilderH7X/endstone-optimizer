# Tick scheduling

At the pin, the implementation of `EndstoneServer::tick` closes the preceding time window, drives the primary scheduler heartbeat, invokes the original tick and checks operator state. This source ordering exposes an observation boundary within the loader, with no public stage replacement or gameplay dependency scheduling. [Pinned server source](https://github.com/EndstoneMC/endstone/blob/23cb5758bdc070888cb89ecd1541ef25c4305b5c/src/endstone/core/server.cpp)

The release preserves the production runtime's stock tick order and sampled MSPT. A future task graph requires identified independent engine work with ordered application, an exactly-once result token and teardown guarantees. No worker budget, adaptive mode or synthetic scheduler is presented as available. [Parallel design](../architecture/parallel-engine.md)
