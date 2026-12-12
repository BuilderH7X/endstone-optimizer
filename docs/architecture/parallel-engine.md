# Parallel engine and owner-thread boundary

Production v0.5 and v0.6 create zero engine worker threads. It snapshots OS topology once at plugin enable and records it in the existing local report under `optimization.parallel`. This schema is versioned independently of configuration. It reports a worker count of zero and a null engine budget. Configuration schemas 1–3 remain supported. No new processing profile is exposed.

| Field | Scope |
| --- | --- |
| Online logical CPUs | OS-reported online processors, potentially broader than the process can use |
| Physical processors and efficiency classes | Windows processor-core records and reported efficiency classes. Linux derives eligible physical cores from Linux affinity and sysfs sibling lists. |
| Startup affinity logical/physical | Windows single-group process mask and Windows core records. Linux starting thread affinity and allowed sibling groups. |
| Groups, NUMA and default CPU sets | Windows OS topology. Default CPU-set presence is reported separately. The hard mask count does not resolve CPU-set assignment or per-thread group policy. |
| Unavailable data | Null. The report does not synthesize cgroup quotas or scheduler capacity from a machine-wide processor count. |

The smoke fixture launches two asynchronous classifiers and runs one partition on the caller, then joins both futures before releasing the snapshot. Only immutable, owned strings cross the thread boundary. This measures the cost of transient dispatch and join on real copied data. It has no scheduler lifetime or gameplay effects. [Fixture results](../benchmarks/phase5-overhead.md)

A future supported implementation should use bounded tasks on the runtime-owned executor where practical. Keep a single ownership boundary. Capture a ticket and owned data on the owner thread, dispatch only eligible work, and revalidate on that thread before ordered commit. Use synchronous fallback before side effects or after rejecting a stale read-only calculation. A worker may never wait for the owner thread while the owner waits for the worker. Cancellation releases owned input without requiring a world callback. Define one commit token per request so late results cannot commit twice. Queue depths, allocations, live revisions and fallback rate need independent measurement before supplying a configurable worker budget. [Ownership proposal](../research/parallel-gameplay-feasibility.md)
