# Add-on attribution

Inventory reads direct `manifest.json` files under explicit behavior and resource pack roots. Active status comes from the selected world's behavior and resource pack lists and matching UUID/version. It leaves active status unknown when a world is omitted. Manifest-declared modules, entry points and dependencies describe installed content. No LevelDB files are read. Symlinks and paths escaping the selected roots are skipped.

| Confidence | Interpretation |
| --- | --- |
| Confirmed | Reserved for verified runtime module identity. The tested script CPU exporter does not supply enough evidence for this tier. |
| Probable | One eligible active or status-unknown inventory matches the profile's explicit behavior-pack folder path. |
| Ambiguous | Multiple eligible packs match the profile evidence. |
| Unknown | A frame is missing a scoped pack path, or the inventory cannot match it. |

The real profiler often emits only `main.js`, including native API frames. These captures retain unknown ownership. No shares are assigned to a pack solely because it is installed, or because a function mentions a custom entity. Findings from controlled packs remain attached to the scenario rather than displayed as per-pack MSPT.

Optional entry-point scanning detects lexical API call sites and is advisory. It omits aliased, dynamically computed and cross-module calls. Counts do not prove a loop executes frequently. Confirm runtime relevance with a profile and verified module identity. Third-party scripts remain unchanged.
