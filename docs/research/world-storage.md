# World storage

Only the existing isolated BDS instances open LevelDB. The harness collects process read/write transfer counters and measures a clean shutdown. Reopening the saved copy confirms that Bedrock can open the data and that a controlled block mutation survives. The counters cover process I/O and cannot be attributed to LevelDB calls, compaction, or physical disk latency.

Over the 30-second fresh and saved-region runs, process read-transfer deltas were 485,301 and 488,047 bytes. Process write-transfer deltas were 1,241,780 and 177,997 bytes, respectively. The saved database directories after exit contained 2,520,209 and 1,098,750 bytes. File sizes and process transfers do not distinguish cached reads, write amplification, compaction, save ordering, or physical media latency.

Potential savings in data preparation, compression or avoiding copies require the engine to expose ownership before a save and its exact transaction and crash-recovery contract. Applying writes from a plugin or changing durability can change save and recovery semantics. Phase 5 has no LevelDB replacement, asynchronous write path or save delay. [Stability](../benchmarks/phase5-stability.md)
