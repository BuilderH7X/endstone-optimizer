# Phase 9 — Runtime migration and paired comparison

The Windows 11 build 26300 reference machine uses a Ryzen 5 7600X with six physical cores, twelve logical processors and 31.1 GiB RAM. The two stock Endstone stacks are Phase 8 `0.11.16` with BDS `1.26.65.1` build 53624742 and Phase 9 `0.11.17` with BDS `1.26.70.3` build 53798458. The comparison reuses the exact old benchmark source from v0.8.0 and the same seeds, workload bytes, properties and warm-up. Each runtime uses a new isolated world, online authentication and an empty allowlist. Trials alternate order in the middle pair. The test measures the combined runtime upgrade.

The migration rebuilds native components with the verified Endstone 0.11.17 SDK. The runtime smoke checks BDS binary identity, real world readiness, the stable Script API, native plugin loading, report recovery, clean shutdown and reopening. Linux also exercises its supported signal forwarding. See the [platform and pin record](../compatibility.md) and the [stability evidence](phase9-stability.md).

## Stock runtime results

Medians of three alternating 35-second trials on each runtime. Warm-up was eight seconds and status sampling was once per second. All trials shut down cleanly and the sampled minimum was 20.00 TPS.

| Workload | Old mean sampled MSPT (range) | New mean sampled MSPT (range) | Old → new median process CPU, one-core scale | Old → new median mean working set |
| --- | ---: | ---: | ---: | ---: |
| Idle | 0.290 (0.279–0.303) | 0.255 (0.254–0.264) | 0.62% → 0.80% | 495.6 → 379.3 MiB |
| Twenty mixed packs | 7.966 (7.896–8.567) | 6.047 (5.960–6.385) | 17.63% → 13.84% | 795.9 → 689.5 MiB |
| Fresh chunk ramp | 1.681 (1.663–1.852) | 1.615 (1.610–1.851) | 57.45% → 57.01% | 743.4 → 630.2 MiB |

The first two mixed-pack pairs completed closely matched work, within 72 operations out of about 174,000 per trial, and sampled mean MSPT was about 24–25% lower on the new stack. The third new-runtime trial completed about 4.7% fewer operations and had a much lower resident working set than the other new trials. Treat it as a throughput and residency outlier. The measurements cannot isolate how much of the change came from BDS, Endstone or memory residency. The 1,400-loaded-chunk milestone was about 5.02 seconds at both trial medians. Median idle startup was 5.84 and 5.91 seconds.

## Reproduced source optimization

The original benchmark compares repeated Overworld dimension lookup with reuse of an already validated reference. The callback cadence, checksums and completed work match. Each active pack completed 8,960 operations with checksum `440111104`. All runs reported zero measurement failures and a minimum sampled 20.00 TPS.

| Active packs | Operations per trial | Repeated lookup mean sampled MSPT | Reference reuse mean sampled MSPT |
| ---: | ---: | ---: | ---: |
| 1 | 8,960 | 0.60 | 0.54 |
| 5 | 44,800 | 1.14 | 0.88 |
| 10 | 89,600 | 1.81 | 1.13 |
| 20 | 179,200 | 2.88 | 2.19 |
| 50 | 448,000 | 6.52 | 5.77 |

The first four rows are scouting pairs. The 50-pack row uses the medians of three alternating pairs. It measured about 11.5% lower sampled MSPT for this specific source change, with broadly equivalent completion time. The same Phase 8 fixture measured 27.5% on the old runtime. The source change is in the controlled add-on and can apply only where the reference has the same lifetime and behavior. The plugin runs zero active engine optimization modules. [Phase 8 source results](phase8-results.md#reviewed-add-on-source)

## Immutable serialization fixture

Three alternating pairs ran an unchanged callback schedule in an original fixture. Each trial made 6,720 calls, checked 7,795,200 serialized characters with checksum `4239093248`, and recorded zero failures. Each pair serialized the same deeply frozen options record either on each call or once at start. The loop still consumed and checked every serialized character.

Repeated serialization yielded 10.07 median mean sampled MSPT (10.01–10.11), versus 8.10 (8.03–8.85) for reuse, about 19.6% lower in this fixture. All six trials stayed at 20.00 minimum sampled TPS and completed in about seven seconds. The result applies where the serialized value and serialization options stay unchanged. Reproduce with `benchmarks/tools/phase8_matrix.py values`.

## Official pack conversion

Three alternating Windows loose-versus-archived pairs ran five original Script API packs. Source hashes and output manifests were checked. The converter reduced the installed file count from 15 to 10 while increasing the stored size from 35,195 to 36,580 bytes. All six trials executed 2,700 calls with checksum `292140` per pack, zero measured failures and minimum 20.00 TPS. Loose versus archived trial medians were 6.14 versus 6.30 seconds to readiness and 0.90 versus 1.01 mean sampled MSPT. The measured differences provide no clear startup or tick-rate benefit for these small packs.

## Saved terrain preparation

Three alternating Windows pairs requested the same eight areas using fresh seeded worlds and copies of a prepared world. Every trial observed 1,475 loaded Overworld chunks. The 1,400-chunk milestone had medians of 4.04 seconds fresh and 4.05 seconds prepared at one-second resolution. Median sampled MSPT was 1.39 and 1.22. Median peak RSS was about 644.4 and 640.6 MiB. This fixture showed no clear readiness gain from the prepared copy. Connected chunk delivery and durable verification of every target remain outside this observation.

Use `benchmarks/tools/phase9_runtime.py` for a paired stock-runtime comparison and `benchmarks/tools/phase8_matrix.py source`, `packs` or `terrain` for the reproductions.
