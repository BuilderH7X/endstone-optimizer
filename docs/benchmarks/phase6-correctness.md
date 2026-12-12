# Phase 6 correctness

The runtime smoke checks the exact BDS executable digest and build. The native SDK fixture requests an isolated ticking area and verifies a load notification for overworld chunk (64,64). It removes the area and verifies the matching unload notification. Each event is observed on the primary thread. It repeats the sequence after a clean restart. Separately, the existing block probe verifies stone, glass after mutation and glass after restart. The fixture uses callback-local data and keeps no handle.

The stock candidate's command-to-event measurements were 786–812 ms for load and 70–103 ms for unload on hosted Ubuntu, and 1,296–1,484 ms for load and 94–125 ms for unload on hosted Windows. They include console queueing, engine work, event forwarding and log delivery. They are not per-adapter timings. [Ubuntu run](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/48993557304) · [Windows run](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/48993554687)

The smoke also exercises v1/v2 configuration migration, refusal to activate unavailable modules, property persistence and isolation, dimension identity, and Spark and Script Profiler parsing.

Connected players remain unverified. The installed Windows client package is 1.26.7003.0. It is outside the pinned server's 26.65 version line. With an authorized protocol-compatible 26.65 client, connect to a separate authenticated allowlisted instance. Cross chunk borders, change dimensions, exercise custom mobs and add-ons, and reconnect after a save. Check load, publication order and visible data on both stock and any explicitly tested development build.
