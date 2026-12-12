# Phase 3 overhead methodology

Ordinary monitoring leaves the actor observer off. Opt-in observation runs at most once per configured interval and uses local per-callback maps. The public world enumerator builds a vector of all visible actors. The configured maximum caps further inspection, and there is no public paginated enumeration facility. Shadow validation adds per-dimension world scans only when the observed list fits the configured bound.

The shadow comparison independently times one enumeration/grouping pass and repeated per-dimension enumeration, alternating order. Both paths construct ordered runtime-ID results and compare on the same server thread. The separate full observer duration includes metadata and density aggregation. No timing measured here represents engine-query or AI savings. [Actual timings](phase3-results.md)
