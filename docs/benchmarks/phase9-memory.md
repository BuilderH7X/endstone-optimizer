# Phase 9 — Memory and monitoring cost

Memory counters describe separate quantities. Windows working set measures resident pages, while private commit measures private committed virtual memory. Linux hosted raw results record RSS and virtual address size, with Windows-equivalent private commit unavailable. Region churn can raise retained process memory even on bare Bedrock. Benchmark outputs treat that observation separately from an allocation leak.

The report-export component replay preserved 3,816,790 allocations and 151,151,232 requested bytes per 36,000-sample candidate report. CSV, Markdown and JSON remained equivalent after excluding measured timing fields. A representative candidate peak was 80,572,416 bytes. AddressSanitizer and UndefinedBehaviorSanitizer passed. These are offline export timings and allocations. [Component CI](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49073722398)

The Windows host reproduces the separate fixed-region and repeated-region comparisons across bare BDS, stock Endstone, installed Optimizer with monitoring disabled, and installed Optimizer with monitoring enabled. Run `benchmarks/tools/phase8_matrix.py memory` with the Phase 9 executable and package. See [Phase 8 memory measurements](phase8-results.md#memory-and-monitoring-overhead) for the historical comparison.
