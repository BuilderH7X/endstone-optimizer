# Phase 4 overhead

The fixed-work smoke runs lasted roughly three seconds each. All Endstone trials sampled 20 minimum TPS. Vanilla BDS lacks the Endstone status channel. Short-trial CPU is sensitive to counter granularity.

| Scenario | Variant | Mean sampled MSPT | CPU % of one core | Mean RSS MiB |
| --- | --- | ---: | ---: | ---: |
| Dimension | A | unavailable | 6.03 | 401.1 |
| Dimension | B | 0.720 | 0.00 | 525.0 |
| Dimension | C | 0.860 | 0.50 | 526.0 |
| Dimension | D | 0.825 | 1.02 | 525.0 |
| Mixed | A | unavailable | 5.02 | 486.4 |
| Mixed | B | 2.230 | 0.00 | 609.3 |
| Mixed | C | 1.720 | 3.07 | 607.6 |
| Mixed | D | 1.875 | 0.00 | 609.9 |

v0.4 median monitoring callback time was 22.4 µs for dimension and 21.9 µs for mixed, based on three samples each. Phase 4 adds availability metadata through the status and report path. The unavailable modules register no per-call or per-tick engine work. These trials do not establish a reliable overhead delta.

## Repeated throughput control

The Windows CI v0.4 DLL and stock Endstone used alternating B/D, D/B and B/D order. Each accepted trial had 60 seconds of warm-up and 120 seconds of measurement on the same pack SHA-256 `71a0dadd941f2a56aafd108ac352d969bb88584b5d8665fc10fae4dadde15e7a`. A harness port collision aborted one attempted startup. The series resumed on separate ports. Stability servers were active on other ports, so host contention and residency changes limit inference.

| Pair | Variant | Completed | Mean MSPT | CPU % of one core | Mean RSS MiB | Monitoring callback median µs |
| ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 1 | B | 14,418 | 0.730 | 1.64 | 530.7 | unavailable |
| 1 | D | 14,406 | 0.731 | 1.73 | 534.4 | 20.0 |
| 2 | D | 14,412 | 0.748 | 1.84 | 425.2 | 19.9 |
| 2 | B | 14,418 | 0.816 | 2.46 | 534.3 | unavailable |
| 3 | B | 14,412 | 0.720 | 1.95 | 533.6 | unavailable |
| 3 | D | 14,412 | 0.745 | 2.30 | 532.6 | 19.65 |

Median of trial means was 0.730 MSPT and 1.95% CPU in B, and 0.745 MSPT and 1.84% CPU in D. Median sampled TPS floor was 20 in both. The throughput spread was 12 cases. The sample shows ordinary platform and measurement variability, with no verified engine speedup.
