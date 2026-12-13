# Phase 10 release validation

The supported product is a native monitoring, diagnostics and reviewed tuning toolkit on Endstone 0.11.17. [Exact Windows and Linux executable identities](compatibility.md)

## Report export

Five alternating native component pairs on hosted Ubuntu with Clang 18 and libc++ exported 36,000 rows. Phase 10 streams CSV on the existing export worker. JSON, CSV and Markdown retained equivalent content after normalizing measured timing fields. AddressSanitizer and UndefinedBehaviorSanitizer also exercised the 36,000-row export and native offline tools. [CI measurements and parity](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49113934216)

| Component metric | Phase 9 median | Phase 10 median |
| --- | ---: | ---: |
| Peak process RSS | 76.83 MiB | 73.81 MiB |
| Cumulative requested allocation bytes | 151,151,424 | 144,860,016 |
| Allocation calls | 3,816,794 | 3,816,777 |
| CPU time | 313.89 ms | 285.63 ms |

Peak RSS ranged from 76.73 to 76.90 MiB for Phase 9 and from 73.74 to 73.82 MiB for Phase 10. This represents roughly 4% less peak RSS and 4.2% fewer requested allocation bytes in the standalone export fixture. [Earlier Phase 7 exporter measurements](benchmarks/phase7-memory.md)

## Runtime and packages

The exact packaged 15cc0a34885709a4f8e78fe5fa3081409307d3e8 candidate passed the native runtime, clean install, schema reload, saved-world property, upgrade and rollback tests on Windows and Ubuntu. The release verification workflow matched both artifact run commits and rechecked the ZIP contents and SHA-256. [Windows](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49115903061) · [Linux](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49115902899) · [Verification](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49116281194)

All five Linux endurance runs kept 20 sampled TPS and reopened saved worlds. The 4-hour run completed 11,520,000 operations with zero measured workload failures. The Windows client replay covered authentication, reconnect, both dimensions, and inventory persistence. [Endurance and stress evidence](benchmarks/phase10-results.md) · [Authenticated Windows candidate verification](multiplayer-verification.md#phase-10-packaged-candidate)

## Supported boundaries

Production engine optimization and Optimizer engine worker counts both remain zero. Automatic worker tuning exercises stock BDS. Verified add-on effects depend on changing and validating the owning pack's source. World preparation and engine diagnostics retain their experimental scope. [Capability matrix](optimization-modules.md) · [World preparation](world-pregeneration.md)

## Security and privacy

Configuration reads require a regular file and enforce a size bound before parsing. Incomplete reads fail. Rejected reloads preserve active settings. Settings and pack reviews use local bounded inputs. Package verification requires exact platform members and checksums before extraction. Runtime inputs have pinned SHA-256 identities. The plugin uses Endstone operator permission for administrative commands and adds no listener. [Security reporting](../SECURITY.md)
