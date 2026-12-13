# Official pack optimization

On Windows, supply a verified executable, a directory of authorized loose packs, and a new workspace:

```powershell
optimizer-tools.exe optimize-packs C:/verified/bedrock_server.exe C:/authorized/packs "C:/work/pack review"
```

The native toolkit requires the exact hash of Windows BDS 1.26.70.3 build 53798458. It rejects links and caps each tree at 2,048 entries, 32 MiB per file and 128 MiB combined. It stages input copies, then calls the documented `PackOptimizerConfigPath` operation in a bounded Windows process job. The configuration explicitly sets `"mode": "brarchive"` because BDS 26.70 defaults to BRPAK. The output tree and `result.json` contain verified archive identity and source/output hashes. The workspace is separate from the original packs. A failed workspace may contain partial output.

Microsoft specifies client **1.26.40 or later** for the BRARCHIVE format. Use the supported 26.70 client with the 26.70 server. Phase 9 verifies the original Script API fixture in BDS and has no connected-client archive delivery result. Use an isolated server to verify your packs before installation. Roll back by reinstalling the original packs and restarting. Mojang released its Linux conversion mode in 26.70. The hosted smoke uses the official Linux executable directly and checks that a copied fixture can be baked, loaded and reopened. The native Linux toolkit exposes inspection and tuning. [Microsoft pack optimization](https://learn.microsoft.com/en-us/minecraft/creator/documents/bedrockserver/pack-optimization?view=minecraft-bedrock-stable)
