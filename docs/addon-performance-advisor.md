# Add-on performance advisor

```sh
optimizer-tools inspect path/to/authorized-loose-pack
optimizer-tools inspect path/to/authorized-loose-pack local-profile-report/report.json
```

The C++ scanner reads the selected pack manifest and bounds source inspection to that pack. It recognizes JavaScript call tokens and named Script API imports, including aliases. It skips comments and ordinary string literals. Findings include file, line, excerpt, confidence, and verification steps for patterns such as repeated dimension lookups, broad entity queries, repeated subscriptions, and polling. It records script entries and declared API dependencies, and flags versions outside the tested stable Script API. Each source file has a 512 KiB scan limit. It never executes the pack's JavaScript.

The scanner flags supported call patterns for dimension resolution, entity enumeration, scheduled callbacks, dynamic property reads and writes, repeated block reads, filtering, serialization and event subscriptions. Each finding suggests equivalence checks for effects such as result order, state visibility and callback timing. Arbitrary repeated computation and temporary allocation sites require profile or manual source review.

The scanner gives static suggestions. It cannot prove dataflow, control flow, or receiver identity across all scopes. Generated, minified, dynamic and template-heavy code can require manual review. The optional profile input is the existing local analyzer's JSON report. Matching pack-UUID attribution carries the original confidence separately from static findings. [Local profiling](profiling.md)

The reviewed source-level comparison uses the two original, project-owned dimension modes. The changed variant obtains a valid Overworld reference at workload start and reuses it. The result checks and checksum are retained. The shared implementation is in `benchmarks/pack/main.js`. The generated `scripts/config.js` selects the reviewed variant:

```diff
-export const mode = "dimension-repeated";
+export const mode = "dimension-reused";
```

The one-run reference lifetime is established by this fixture. Check lifetime and state visibility before adopting the same change in a different add-on. Keep the original, review any proposed diff, and verify callback completion and results in an isolated world.
