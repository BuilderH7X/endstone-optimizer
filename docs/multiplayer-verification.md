# Authenticated Bedrock verification

Phase 9 headless tests kept online authentication enabled and the allowlist empty. The Windows reference machine has a Bedrock 26.70 client installed. An authorized connected session has yet to be observed.

1. Start a disposable server on the verified Bedrock 1.26.70.3 build with Endstone 0.11.17 and the candidate Optimizer. Give it a new world name and a separate port. Keep online authentication, the allowlist, and the default connection protections enabled. Add only the consenting test gamertags.
2. From an authorized matching Bedrock client, join over the intended private test network. Record the server startup and authentication logs. Check that the client receives chunks while moving into fresh terrain.
3. Check a permitted teleport and dimension transition. Exercise a project-owned test add-on, inventory transfer, custom mob movement and behavior, and any pack offer and acceptance shown by the client.
4. Disconnect, reconnect through the normal UI, and verify inventory and saved position. If a second authorized client is available, repeat with overlapping movement and reconnects at ordinary play cadence.
5. Capture server-side TPS, MSPT and time to readiness with the matching Optimizer report. Record the client version, runtime build, active pack IDs, number of actual players, individual pass or fail results, and shutdown outcome.

Keep account credentials, private player identifiers, production worlds, and local IP addresses out of published evidence.
