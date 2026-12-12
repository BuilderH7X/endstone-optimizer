# Phase 7 networking and compression

The Windows-hosted offline fixture compared raw DEFLATE at level 6 using zlib 1.3.1 and libdeflate 1.25. The latter is the version Endstone pins. The benchmark used five alternating rounds, 8–512 encodes and decodes each, identical deterministic payloads and matching C++ library format. The Python harness drives the native libraries, and timings include binding and buffer-return costs. Each libdeflate treatment reuses its output buffers and decode context. The fresh treatment opens and closes one compressor per encode. The reused treatment uses a single compressor per measurement. Output round-trips through both decoders, including empty input and rejection of truncated fixture streams. [Workflow measurements](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49001859409) · [Pinned codec source](https://github.com/ebiggers/libdeflate/tree/v1.25)

| Structured input | Encoded bytes zlib / libdeflate | Encode µs zlib / fresh / reused | Decode µs zlib / reused |
| ---: | ---: | ---: | ---: |
| 1 KiB | 356 / 356 | 22.1 / 34.7 / 14.5 | 1.84 / 2.56 |
| 4 KiB | 1,264 / 1,265 | 67.2 / 54.6 / 33.6 | 9.73 / 7.62 |
| 16 KiB | 4,818 / 4,813 | 225.4 / 134.7 / 94.0 | 23.87 / 16.38 |
| 64 KiB | 19,183 / 19,163 | 1,046.6 / 403.2 / 350.7 | 84.94 / 49.32 |
| 256 KiB | 76,619 / 76,516 | 4,690.4 / 1,503.9 / 1,442.9 | 385.06 / 188.33 |
| 1 MiB | 306,521 / 306,033 | 19,671.5 / 5,891.1 / 5,813.4 | 1,670.63 / 914.89 |

For structured 1 MiB, encoder throughput from median wall time was 50.8 MiB/s for zlib and 172.0 MiB/s for reused libdeflate. Encoder CPU time was 19.53 and 5.86 ms per operation. Output was about 29.2% of input. At 1 KiB, the fresh compressor was slower than zlib in this fixture. The small decode runs are below Windows process CPU timer resolution. The 1 MiB noise outputs were 1,048,896 and 1,048,666 bytes for 1,048,576 bytes of input. Source review shows the stock Endstone hybrid send path can fall back to uncompressed bytes if encoding expands the data. The fixture times raw codecs without simulating that send path.

libdeflate's native library already has runtime CPU-feature dispatch. Phase 7 introduces no custom SIMD, compression quality change, codec setting, or network worker. It does not measure negotiated packet sizes, network processing CPU, bandwidth, latency, or queue ordering in a connected match. No matching authorized client was available. Treat codec timings and compression ratios as component evidence. [Endstone network decisions](../research/network-native-boundaries.md) · [Connected-client instructions](phase7-correctness.md)
