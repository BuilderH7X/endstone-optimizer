# Official pack optimization

On Windows, supply a verified executable, a directory of authorized loose packs, and a new workspace:

```powershell
optimizer-tools.exe optimize-packs C:/verified/bedrock_server.exe C:/authorized/packs "C:/work/pack review"
```

The native toolkit requires the exact hash of Windows BDS build 53624742. It rejects links and caps each tree at 2,048 entries, 32 MiB per file and 128 MiB combined. It stages input copies, then calls the documented `PackOptimizerConfigPath` operation in a bounded Windows process job. The output tree and `result.json` contain verified archive identity and source/output hashes. The workspace is separate from the original packs. A failed workspace may contain partial output.

Microsoft specifies client **1.26.40 or later** for official archives. Use an isolated server to verify your packs before installation. Roll back by reinstalling the original packs and restarting. The Linux plugin and native inspection/tuning toolkit are independently supported. [Microsoft pack optimization](https://learn.microsoft.com/en-us/minecraft/creator/documents/bedrockserver/pack-optimization?view=minecraft-bedrock-stable)
