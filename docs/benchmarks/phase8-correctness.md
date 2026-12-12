# Phase 8 correctness

The Windows x64 BDS smoke uses build 53624742 and SHA-256 `1dd638ca380b1f30156a814e7bf568932f04f977b504601817961f782609dc4e`. Hosted Ubuntu x86-64 uses build 53624744 and SHA-256 `ae606d06f9803b4e56b6af7ae15fdc149736fb27096221a0ec082881e897b067`. Both use Endstone 0.11.16, SDK API 0.11, and Script API 2.11.0.

- Hosted tests exercise the native build, prior configuration migrations, existing reports and profiler capture imports, local advisor exports, source inspection, and safe-profile tuning. The tooling test exercises aliases, comments, strings, exact file/line findings and profile attribution. The review test verifies original-file preservation and refuses to reuse an output directory.
- Runtime smoke checks wrong-world rejection, pause, resume, cancellation after ticking-area creation and a positively observed target chunk. The ordinary lifecycle and actor witnesses from Phase 6 and Phase 7 also run. The Windows archive smoke reopens the same saved world with the baked pack and verifies real script operations.
- The Phase 7 report fixture repeats export byte parity after masking elapsed timings. Sanitizer jobs cover native report export and toolkit parsing/inspection separately from BDS instrumentation.

[Windows runtime and native toolkit](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49023996042) · [Hosted Linux runtime and native toolkit](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49023998764) · [Sanitizers and report parity](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49024001438)

## Authenticated multiplayer

Installed Windows Minecraft UWP 1.26.7003.0 is on the 26.70 line, protocol 2259. The tested BDS 26.65 uses protocol 2225. A matching authorized client was unavailable. Follow the disposable, authenticated [manual client checklist](phase7-correctness.md#authenticated-client-checklist). Add a loose-versus-archived pack smoke and fresh-versus-prepared exploration on the same route. Record chunk delivery and client delay alongside server timings. [26.70 protocol](https://github.com/Mojang/bedrock-protocol-docs/releases/tag/v1.26.70) · [26.65 protocol](https://github.com/Mojang/bedrock-protocol-docs/releases/tag/v1.26.65)
