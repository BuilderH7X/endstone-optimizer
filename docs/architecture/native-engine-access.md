# Native engine access

Phase 5 verifies the public SDK boundary on pinned BDS executables. The isolated driver hashes the executable before staging and reads its build banner. It also hashes the staged Optimizer binary before launch. Production plugin support uses public SDK metadata. The `native_binary_identity` field remains null because the running plugin has no verified executable measurement provider.

The existing activation gate in `EntityAnalysis.cpp` requires declared implementation, verified executable identity, dependencies, a verified target, and conflict-free ownership. No Phase 5 engine target meets those requirements. Chunk work and publishing are unavailable. Unknown targets preserve the stock path. No production interception or symbols are registered.

## Public implementation attempt

The native test DLL and shared object enumerate `Dimension::getLoadedChunks` on the server command thread, look for coordinate (0,0), and call `getBlockAt` for 256 positions at Y=105. Chunk adapters are destroyed within the same command. The caller then owns only copied block IDs. The public `Chunk` contract at API 0.11 exposes coordinates, level and dimension. The pinned adapter uses the main chunk source for block access. Calling it on a worker is outside the verified contract. [Public Chunk header](https://github.com/EndstoneMC/endstone/blob/23cb5758bdc070888cb89ecd1541ef25c4305b5c/include/endstone/level/chunk.h) · [Pinned Dimension implementation](https://github.com/EndstoneMC/endstone/blob/23cb5758bdc070888cb89ecd1541ef25c4305b5c/src/endstone/core/level/dimension.cpp)

The smoke changes stone to glass and confirms the new material both immediately and after restart. A stale coordinate-only cache would keep returning the old material. Across both ABIs, acquisition stays on the owner thread and the parallel fixture can only classify copied IDs. The API contains no stable event or lease for replacing engine chunk preparation. [Results](../benchmarks/phase5-results.md)

## Phase 6 lifecycle confirmation

The pinned chunk lifecycle dispatcher reaches the public native test plug-in through actual Bedrock-triggered events. The callback can observe coordinates at load and discard. A callback-scoped adapter is not a transferable snapshot or a request that can be rescheduled. [Integration record](../research/native-runtime-integration.md)

## Required capability

Start with a supported development-runtime interface for an owner-thread chunk preparation request. Return an immutable runtime-owned payload and a generation/revision key. Provide bounded timing at request, data preparation, completion and ordered commit. The baseline service must be callable before any side effects when a request cannot be supported. Conditions for safe measurement include an exact executable identity, documented data lifetime, and separate compatibility verification for each ABI. [Upstream proposal](../research/parallel-gameplay-feasibility.md)
