# Experimental Overworld preparation

During a maintenance window, create `plugins/optimizer/pregeneration.json` for the active world. Use its exact level name and seed. Replace these example values before enabling it.

```json
{
  "world": "test-world",
  "seed": 4310926,
  "dimension": "overworld",
  "chunk_x": 80,
  "chunk_z": 80,
  "width": 2,
  "depth": 2,
  "disk_budget_mib": 64,
  "cpu_percent_one_core": 200,
  "mspt_limit": 40
}
```

Run `eo pregenerate start confirm` as an operator with no players connected. The tool validates the world on the owner thread and processes one chunk-sized ticking area at a time. It waits for sampled TPS, MSPT and process CPU headroom. It clears its active area and waits if a player joins or load rises. A disk guard measures volume free-space loss and reserves 256 MiB. Data flushes and other processes can affect this reading.

Use `eo pregenerate status`, `pause`, `resume`, or `cancel`. Progress counts loaded target chunks observed through the SDK. It cannot establish whether a target was new or durably saved. A request has a 45-second continuous wait limit. Normal shutdown and completed, paused or canceled operations clean up their temporary area.

After interruption, consult `plugins/optimizer/pregeneration-active/operation.json`. In the matching world, check the console's `tickingarea list all-dimensions` output. Clear only the recorded temporary area if it exists. Once verified, clear the marker before starting again. Undoing generated terrain requires restoring an offline world backup. [Microsoft ticking areas guide](https://learn.microsoft.com/en-us/minecraft/creator/documents/simulationrenderdistanceguide?view=minecraft-bedrock-stable)
