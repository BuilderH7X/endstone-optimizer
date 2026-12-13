# Authenticated Bedrock verification

## Phase 10 packaged candidate

One consenting Bedrock 26.70 client joined the exact Windows candidate extracted from a verified native ZIP on BDS build 53798458. Online authentication and the allowlist remained enabled. The server loaded the packet-limit configuration on both startups. The console confirmed movement between sampled locations, an Overworld teleport, a change to the Nether and return to the Overworld. Server-side checks found the player's torches before and after the dimension round trip and again after a graceful restart and reconnect.

After reconnect the mixed Script API fixture completed 14,400 operations with zero failures and zero pending callbacks. All 67 samples recorded one online player and 20.00 TPS. Peak sampled MSPT was 3.34. The temporary ticking area was removed. The final save and shutdown exited cleanly. [Windows candidate CI](https://github.com/BuilderH7X/endstone-optimizer/actions/runs/49115903061)

## Phase 9 baseline

On Windows, one authorized Bedrock 26.70 client joined the isolated server with online authentication and an explicit allowlist entry. Server-side observations verified spawn, movement and a return after a graceful server restart. The restarted server logged that it loaded the official BDS packet-limit configuration. The console confirmed an Overworld teleport, a transfer to the Nether and a return to the Overworld. The player confirmed normal rendering and building after the Overworld teleport. A server-side inventory query confirmed the test items remained after the dimension changes.

The first scripted run after that restart recorded block-query failures while the fixture's spawn terrain unloaded. After adding and verifying a temporary ticking area, the restarted mixed workload completed 14,400 operations with zero failures or pending callbacks. During the workload, the server sampled 20.00 TPS and 2.79 MSPT with the player online. The two temporary ticking areas were then removed and the server shut down gracefully. No public benchmark logs contain the player identifiers. The verification scope is one consenting client. Multi-client saturation, client resource-pack delivery and a prolonged authenticated soak remain unverified.

## Reproduce the connected test

1. Start a disposable server on the verified Bedrock 1.26.70.3 build with Endstone 0.11.17 and the candidate Optimizer. Give it a new world name and a separate port. Keep online authentication, the allowlist, and the default connection protections enabled. Add only the consenting test gamertags.
2. From an authorized matching Bedrock client, join over the intended private test network. Record the server startup and authentication logs. Check that the client receives chunks while moving into fresh terrain.
3. Check a permitted teleport and dimension transition. Exercise a project-owned test add-on, inventory transfer, custom mob movement and behavior, and any pack offer and acceptance shown by the client.
4. Disconnect, reconnect through the normal UI, and verify inventory and saved position. If a second authorized client is available, repeat with overlapping movement and reconnects at ordinary play cadence.
5. Capture server-side TPS, MSPT and time to readiness with the matching Optimizer report. Record the client version, runtime build, active pack IDs, number of actual players, individual pass or fail results, and shutdown outcome.

Keep account credentials, private player identifiers, production worlds, and local IP addresses out of published evidence.
