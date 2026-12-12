# Phase 5 overhead

The test-only SDK probe acquires loaded chunk metadata and copies 256 block IDs on the owner thread. It compares one serial classification with two newly dispatched tasks plus one caller partition over the same immutable data. Dispatch/join includes the combined calculation and scheduling overhead. This is neither a persistent pool benchmark nor a test of parallel engine execution.

| Hosted platform | Material and condition | Capture µs | Serial µs | Dispatch/join µs |
| --- | --- | ---: | ---: | ---: |
| Windows | Stone | 110.90 | 1.70 | 82.60 |
| Windows | Glass | 60.00 | 1.60 | 88.80 |
| Windows | Glass after restart | 65.10 | 2.50 | 140.80 |
| Ubuntu | Stone | 59.74 | 3.96 | 244.54 |
| Ubuntu | Glass | 50.91 | 2.58 | 107.28 |
| Ubuntu | Glass after restart | 48.12 | 2.60 | 181.28 |

These are individual observations from the development verification workflows. Capture cost includes enumeration, validation and SDK conversion. Classifying strings is too small for transient dispatch to pay off. The timings do not establish how a persistent worker executor would behave for an engine-owned payload. [Windows candidate runtime](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/48971896089) · [Ubuntu candidate runtime](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/48971893662)

## v0.4 versus v0.5 control

Three alternating Windows pairs used the same dimension pack hash, 60 seconds of warm-up and 120 seconds of measurement. A separate endurance instance was active during part of the comparison.

| Repeat | Version | Completed | Mean MSPT | CPU % of one core | Mean RSS MiB | Median telemetry callback µs |
| ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 1 | 0.4 | 14,412 | 0.720 | 2.19 | 532.5 | 20.5 |
| 1 | 0.5 | 14,412 | 0.799 | 2.14 | 532.7 | 20.8 |
| 2 | 0.4 | 14,412 | 0.753 | 2.36 | 533.6 | 20.5 |
| 2 | 0.5 | 14,412 | 0.761 | 2.15 | 532.7 | 20.5 |
| 3 | 0.4 | 14,418 | 0.683 | 2.20 | 533.3 | 20.4 |
| 3 | 0.5 | 14,412 | 0.788 | 2.07 | 84.5 | 20.3 |

The third v0.5 residency sample differed markedly from the other trials. The data do not explain that difference. Median callback time across trials was 20.5 µs in both versions. No reliable performance gain is demonstrated.

Production topology sampling runs once on enable. The plugin creates zero engine workers and does not wait on an engine queue.
