# Native C++ client for etcd

**Engineering design · Draft 0.2 · 27 December 2026**

Build a small, reliable client for the etcd v3 API. A C++17 application should be able to watch a prefix, survive a reconnect and shut down within a deadline without owning a network thread per key. C++20 and C++23 callers should share the same engine.

> **Scope.** This design describes the target architecture. See the [README](../README.md) for implemented operations and the [roadmap](../BACKLOG.md) for outstanding work. The [initial experiments](../MOTIVATION.md) document the lease revocation and watch handoff cases.

### Decisions for the first implementation

| Area | Direction |
|---|---|
| Language | C++17 core headers, C++20 implementation, optional coroutine headers. Test consumers in all three modes. |
| Wire protocol | Native etcd v3 over gRPC C++ and Protobuf. Isolate both libraries in a replaceable adapter. |
| Runtime | Direct unary dispatch, serialized watch and lease state, bounded admission and pluggable execution. |
| Verification | P models, deterministic simulation of the production core, real cluster tests and planned Lean proofs. |
| Distribution | CMake package and pkg-config first. Provide Conan and vcpkg recipes after consumer tests pass. |
| Adoption | Prioritize Pitaya shutdown, NIXL watch scaling and xLLM packaging. No migration commitments yet. |

### Reading guide

| Sections | Review question |
|---|---|
| 02–04 | Which downstream problems justify the work? Who can build and use it? |
| 05–08 | How do requests, watches, leases and resource limits work? |
| 09–11 | How do we discover failures and measure improvements? |
| 12–14 | How do we ship, govern the work and maintain the client? |

**Status.** This document records design intent. All numerical goals, platforms and schedules are provisional. No implementation, benchmark result, proof or foundation affiliation is claimed.

---

## 02 · Motivation and evidence

The working hypothesis is that C++ teams will try a replacement when it solves a failure they can reproduce or removes measurable integration cost. The following evidence comes from public repositories. Firsthand measurements are still pending.

### Three initial integrations

| Project and evidence | Experiment and decision |
|---|---|
| **Pitaya** · [Release report](https://github.com/topfreegames/libpitaya-cluster/pull/86) and [client 0.15.4](https://github.com/etcd-cpp-apiv3/etcd-cpp-apiv3/blob/v0.15.4/src/SyncClient.cpp#L958) | The team observed about two minutes of waiting on revoke during an outage. Its dependency omits the timeout on this path. Blackhole traffic after lease grant, measure shutdown and verify no false success. |
| **NIXL** · PR #2755 and `src/core/nixl_etcd_metadata_backend.cpp` | Recreate a deletion between read and subscription. Compare with their existing fix. Measure threads, memory and delivery latency as the number of watched peers grows. |
| **xLLM** · Build changes (PR #3103) and lease recovery (PR #1078) | Build a static position-independent client using an existing package toolchain. Test relocation, authentication and loss of registration. Count required patches and build steps. |

### What other projects teach us

[FastRG](https://github.com/FastResidentialGateway/fastrg-node/pull/231) guarded against a completion callback surviving its owner. Keep its teardown pattern as a sanitizer regression. Mooncake (PR #188) adopted a Go wrapper partly to simplify installation. A package that forces another full gRPC build risks losing that audience.

The [incumbent tracker](https://github.com/etcd-cpp-apiv3/etcd-cpp-apiv3/issues/315) contains a request for maintenance. Compare against both the released client and a pinned upstream revision. Record where the newer revision already fixes a problem.

### Validate before expanding scope

Publish reproducible cases in MOTIVATION.md. Separate reported symptoms, locally observed behavior and proposed improvements. Ask maintainers which acceptance tests matter. If a small upstream patch solves the dominant problems, weigh maintaining that patch against a separate SDK. No public outreach has taken place.

---

## 03 · Engineering principles

[FoundationDB](https://www.foundationdb.org/files/fdb-paper.pdf) and [TigerBeetle](https://tigerbeetle.com/newsletters/2026-10-12-september-in-tigerland/) inspire the test strategy. Run the production protocol code with controllable time and events. A failed simulation should become a permanent regression test.

### Design rules for review

| Rule | What reviewers should look for |
|---|---|
| Bound resources | Each queue has a byte cap, item cap and overflow behavior. Each admitted operation owns enough capacity to report its terminal result. |
| Allocate on demand | Bound outstanding bytes and items. Start with ordinary allocation. Require profiling evidence before pooling. |
| Make ownership visible | Prefer values, RAII and unique ownership. Document shared lifetimes for in-flight RPCs. Never detach a thread to escape a shutdown race. |
| Coordinate state changes | Resolve unary races per operation. Serialize stream and lease transitions per logical owner. Never invoke user code under an internal lock. |
| Expose uncertainty | Timeouts describe what the caller knows. A server may already have applied a write. Return the ambiguity explicitly. |
| Make failures replayable | Inject time, randomness, transport completions and scheduling. Report trace identifiers and operation generations. |
| Measure before tuning | Establish a baseline before adding lock-free structures, custom allocators, zero-copy views or a bespoke transport. |
| Keep integrations optional | The core must compile and simulate without third-party runtime libraries. Keep logging and metrics sinks replaceable. |

### Scope boundary

The first client handles metadata access, coordination and failure recovery. It does not implement Raft, proxy the JSON gateway, expose the v2 API or provide durable application event processing. Service owners decide whether a lost lease permits re-registration or requires shutdown.

> **Review test.** For every new asynchronous path, identify its owner, memory budget, deadline or cancellation trigger, terminal state and replayable failure case.

---

## 04 · Compatibility and dependencies

### Consumer contract

| Consumer | Surface | Verification |
|---|---|---|
| C++17 | Blocking calls, callbacks, handles and typed results | Compile a separate consumer without coroutine headers. |
| C++20 / 23 | Same API plus opt-in awaitables | Link both modes to the same installed library and run equivalent scenarios. |
| Library build | C++20 required | Start with GCC 12+, Clang 15+ and Apple Clang 15+. Probe GCC 11 separately before promising support. |

Use PImpl and stable core declarations across language modes. Put awaitables in separate free functions or adapters. Avoid compiler-mode-dependent class layouts. PImpl cannot guarantee interoperability across C++ runtimes, compiler ABIs or incompatible build flags.

```cmake
target_compile_features(etcd_client PUBLIC cxx_std_17 PRIVATE cxx_std_20)
```

### Platform targets

| Tier | Intended coverage |
|---|---|
| P0 · release gate | Ubuntu 22.04, 24.04, 26.04 and Amazon Linux 2023 on x86-64 and ARM64. macOS on Apple Silicon. |
| P1 · expand CI | Debian 12/13 and Rocky Linux 9 on both architectures. Intel macOS while runners remain available. |
| P2 · investigate | Windows and Alpine Linux. Record unsupported combinations explicitly. |

### Protocol and build

Pin the etcd 3.7 API definitions with provenance and notices. Target 3.5, 3.6 and 3.7 initially. Follow the [upstream rolling three-release policy](https://etcd.io/docs/v3.7/op-guide/versioning/). Test adjacent mixed-version upgrades. Use the common subset unless feature support is established. Return Unsupported for unavailable features.

Use CMake 3.22+ with Ninja in CI. Generate stubs with protoc and grpc_cpp_plugin from a compatible toolchain. [Protobuf C++](https://protobuf.dev/support/cross-version-runtime-guarantee/) requires matching generated code and runtime. Keep generated types private. Support system packages and pinned dependency builds. Test static PIC, shared libraries and relocation.

Only gRPC C++ and Protobuf are direct production dependencies. Track Abseil, TLS provider, c-ares, RE2 and zlib as resolved by the build. Keep Boost, Asio, cpprestsdk, Folly, fmt, spdlog, libcurl and Go outside the required stack.

---

## 05 · Runtime architecture

The [execution decision](adr/0002-execution.md) separates the common unary path from state that spans events. The transport owns wire encoding, channels and RPC lifetimes. Production and simulation deliver equivalent events to the protocol core.

```mermaid
flowchart TD
    A[Application] --> B[Admission and deadline]
    B --> U[Unary operation]
    B --> S[Watch or lease owner]
    U -->|Direct dispatch| T[Transport adapter]
    S --> T
    T -->|Attempt completion| U
    T -->|Stream event| S
    U -->|Blocking result| W[Waiting caller]
    U -->|Async result| E[Callback executor]
    S -->|Ordered delivery| E
```

### Execution contract

1. **Admit.** Validate the deadline, reserve capacity for work and terminal delivery, and coordinate with shutdown. Reject overload before dispatch.
2. **Dispatch.** Start ordinary unary calls on the submitting thread. A retry retains the operation, advances its attempt generation and uses the remaining deadline. Stateful streams serialize transitions without requiring dedicated threads.
3. **Complete.** Arbitrate completion, timeout and cancellation once per operation. Late events release their resources without overwriting the result. See the [cancellation proposal](rfcs/0001-cancellation.md).
4. **Deliver.** Wake a blocking caller directly or post user code to the selected executor. Never wait for progress on a thread needed to make that progress.

Applications can supply an executor and scheduler. Otherwise the client initializes shared workers lazily as needed. Blocking unary calls require no client-owned worker. gRPC manages its own execution resources. Shard count, worker placement, batching and pooling remain [benchmark decisions](adr/0002-execution.md#decisions-left-to-measurement).

### Transport choice

Start with [gRPC reactors](https://grpc.io/docs/languages/cpp/best_practices/). Keep at most one read and one write outstanding per stream and synchronize concurrent reactions. Retain adapter state through final completion. Compare [CompletionQueue](https://grpc.io/docs/guides/performance/) under the same load before selecting a high-throughput alternative.

---

## 06 · API and request semantics

### Release scope

| Priority | Capability |
|---|---|
| P0 | Range, get, put, delete, transactions and compare-and-swap. Prefix watches, grants, keepalives, revoke and TTL. Authentication, TLS, mTLS, status and health probes. |
| P1 | Lock and election helpers, cluster membership APIs and targeted compatibility adapters. |
| P2 | Snapshot streaming, defragmentation and extended administrative tools. |

The following signatures illustrate the intended user experience. Names and exact return types remain open for API review.

```cpp
auto value = client.get(key, deadline);
auto op = client.async_get(key, deadline, on_result);
auto watch = client.watch_prefix(prefix, options, on_batch);
// Optional C++20 adapter inside a coroutine
auto next = co_await async::get(client, key, deadline);
```

Use an owning Result<T> with a stable error category, retry advice and optional revision. Distinguish missing data, compare failure, compaction, cancellation, deadline, overload, authorization failure, unavailable endpoints and unknown write outcome. Never expose a borrowed response beyond its documented lifetime.

### Retry policy

| Situation | Action |
|---|---|
| Read fails transiently | Retry within one monotonic deadline and bounded attempt count. Keep a pinned historical revision when requested. A latest read may observe a newer revision. |
| Mutation failed before send | Retry only when non-execution is established. Preserve the original budget. |
| Put, delete, grant or transaction may have committed | Return OutcomeUnknown. Do not replay automatically. A repeated write can create revisions or duplicate external effects. |
| Permanent failure or compaction | Return a typed result. Reauthenticate only through an explicit bounded policy. Resynchronize compacted watches separately. |

Account for [gRPC transparent retries](https://grpc.io/docs/guides/retry/). Disable configured transport retries where the client owns policy. Track logical calls separately from attempts. Use capped jittered backoff and rotate unhealthy endpoints without resetting the deadline. A timed-out request alone cannot establish server failure.

---

## 07 · Watch delivery and recovery

### Snapshot and subscribe

1. Read a linearizable range and capture its header revision **R**. If paginating, pin subsequent pages to R. Restart the snapshot if R is compacted mid-scan.
2. Apply the snapshot. Start the watch at **R + 1**. Changes committed during handoff remain available while history is retained.
3. Group events by complete revision, including multiple updates in one transaction. If fragmentation is enabled, reassemble before delivery or surface an explicit size failure.
4. Deliver serially per subscription. Track the last fully acknowledged revision. A valid progress notification advances the safe cursor only after earlier work is acknowledged.
5. On failure, invalidate the old stream generation. Drain or resolve outstanding delivery before replay. Resume from the safe cursor plus one. Ignore stale completions.

> **Worked example.** A snapshot ends at 100. Revision 101 updates two keys. The connection breaks after the batch is queued and before acknowledgement. The safe cursor remains 100. Resolve the pending batch before deciding whether to replay 101. Advancing to 102 too early can lose the second update.

### Failure contract

| Event | Required behavior |
|---|---|
| History compacted | Emit ResyncRequired. A cache helper may replace state from a fresh snapshot. A [single-key gap report](watch-gap.md) can establish some facts about missing events. Keep inferred facts separate from replay. |
| Slow handler or full queue | Bound queued bytes and events. Stop the affected subscription with an explicit recoverable error before dropping data. Preserve unrelated watches. |
| Cancel during reconnect | Invalidate pending creates. An old stream ID cannot revive a cancelled subscription. |
| Ambiguous delivery | Allow documented replay. Applications with external effects need idempotency or durable acknowledgement. |

Share a bounded set of bidirectional streams. Route by stream generation and server watch ID with a separate stable local handle. Maintain per-subscription ordering. A hot prefix must not starve unrelated subscriptions. Test stream partitioning before choosing a default count.

See [etcd watch guarantees](https://etcd.io/docs/v3.7/learning/api_guarantees/) and the [watch API](https://etcd.io/docs/v3.7/learning/api/). The acknowledgement rule is a proposed client guarantee. A callback returning successfully does not establish durable application processing.

---

## 08 · Leases, shutdown and resource limits

### Session semantics

| State | Transition and application signal |
|---|---|
| Acquiring | A successful grant starts a new generation. Use the server’s TTL. An ambiguous grant requires reconciliation. |
| Healthy | Schedule refresh on a shared stream. Start with one third of the TTL, allowing bounded jitter and a safety margin. Validate under stalls. |
| Suspect | A failed refresh or delayed response consumes the remaining safety budget. Suspend leadership-sensitive work. Only a valid response for the active generation may restore confidence. |
| Lost or unsafe | Confirmed expiration or revocation ends the generation. A local safety deadline also ends reliance on the lease, even if server state is unknown. Report the distinction. |
| Closing | Reject new work, stop refreshes and attempt revoke within the remaining shutdown budget. Reacquisition requires explicit application policy. |

Use a fencing token checked by the protected resource for exclusive work. A paused process can resume after another owner acquires the lease. Local timers alone cannot prevent stale writes.

### Cancellation and shutdown

A nonblocking cancel requests termination. A successful drain confirms no callback remains active or can start later. Calls from inside the callback must never wait on themselves. A close deadline may return Incomplete while in-flight work still owns state. Keep memory alive until transport and callback completion. Arbitrary user code cannot be forcibly stopped safely.

### Budget design

Track active calls, coroutine frames, buffered events, timer entries and pending callbacks against explicit item and byte limits. Allocate on demand. A future pool must cap retained bytes, handle cross-thread frees and delay reuse until every transport and callback reference is gone.

**Admission rule.** Reserve capacity for completions and cancellation even at saturation. Reject new work with ResourceExhausted when a reservation cannot be made. Separate control traffic from bulk delivery. Expose active counts, high-water marks, retries, dropped diagnostics and oldest queued age.

The zero-allocation goal applies to selected warmed-up core paths. Report gRPC, Protobuf, TLS, executor and application memory separately. Never log secrets, tokens or raw key contents by default.

---

## 09 · Deterministic simulation testing

See the [deadline regression and replay instructions](../verification/dst/README.md) for the first executable scenario.

Exercise the same C++ state transitions in both runtimes. Simulate RPC dispatch, completion, timeout and failure before expanding protocol behavior. Keep real gRPC, TLS, kernel timing and thread races in separate integration tests.

| Input | Deterministic substitute |
|---|---|
| Time and timers | Monotonic virtual clock and a priority queue with stable event IDs. Jump to the next due time only when no current task can run. |
| Execution | One simulation thread. Choose among eligible events with a seeded PRNG. Preserve causal ordering and real stream constraints. Allow delayed callback returns. |
| Network | Model send, server application and response separately. Inject delays, partitions, lost replies, reconnects and late completions. |
| Server | Revisioned KV, atomic transactions, watch history, compaction, lease expiry and availability changes. Model externally visible effects. Leave Raft to real etcd. |
| Inputs | Record workload, client configuration, random draws, scheduling choices, faults and code revision. Avoid hidden clocks, unstable iteration order and OS randomness. |

### First permanent regression

| Step | Scheduled event | Invariant |
|---|---|---|
| 1 | Read at 100, then delete at 101 before watch creation. | Start at 101 and deliver the deletion. |
| 2 | Disconnect. Suspend an old callback. Queue a new stream. | No stale progress or double delivery in flight. |
| 3 | Cancel while the replacement is being created. | A late create cannot restore the watch. |
| 4 | Resume the callback and drain. Deliver an obsolete response. | No callback after drain. All reservations released. |

### Replay contract

Check safety after every event. Check progress after bounded fault-free intervals under explicit fairness assumptions. On violation, persist a versioned trace, seed, build ID and first failing invariant. Replay the exact choices and reject divergent histories. Minimize the failing schedule while preserving the violation. Commit it as a regression.

Compare the model with real etcd on small operation histories. Require outputs to fall within permitted results, allowing valid differences in timing or revision numbers.

---

## 10 · Verification and failure testing

### Independent checks

| Layer | Artifact and pass criterion |
|---|---|
| [P](https://p-org.github.io/P/) | State machines for the client, server, callback executor and faults. Check safety and conditional progress. Publish bounds, fairness assumptions, schedules and counterexamples. |
| [Lean 4](https://lean-lang.org/learn/) | Prove a narrow lemma first. Given complete ordered acknowledgements, resumption never skips an unacknowledged revision. Next consider generation isolation and retry classification. |
| C++ simulation | Execute real core code. Check histories with an independent reference model. Reproduce every saved failure after changes. |
| Trace validation | Map core events to P monitors with request, attempt, generation and revision IDs. Detect missing trace events. An incomplete trace cannot count as a pass. |
| Native concurrency | GoogleTest and GoogleMock, separate ASan/UBSan and TSan builds, libFuzzer on malformed responses and event sequences. |
| Real clusters | Run Docker Compose with three etcd nodes. Use Toxiproxy and Linux tc netem for faults. Test TLS, auth renewal and rolling upgrades. |

### Shared verification infrastructure

**Proposed work.** Reuse the [deterministic scheduler and member harness](../verification/dst/README.md),
the [recovery models](../verification/recovery/README.md) and the existing
scripted gRPC tests. Start with two lifecycles, lease renewal and cancellation.
Keep trace collection in test builds and adapters. Production calls should
incur no additional allocations, locks, branches or logging.

#### A shared contract and independent checks

[V03](https://github.com/applied-quorum/etcd-cpp/issues/39) defines a versioned record of observations. Each source supplies
a run ID, a source ID, contiguous sequence numbers and a completion record
with the expected count. Each event carries a kind and the operation or
owner it concerns. Include generation, attempt, revision, monotonic clock
domain and causal references when required by the event. Use synthetic
identifiers. Omit payloads, keys, credentials and tokens.

Validate required sources, schema, sequence continuity, causal references
and completion before judging a run. Missing evidence makes the trace
invalid. A complete trace can pass or violate a named rule. On failure,
report the rule and the events that establish it. Derive expected outcomes
from observations independently of the implementation. Never call the
client transition function to compute the expected result.

**Example.** A local grant for generation 7 sets a cutoff at tick 10.
Attempt 1 starts at tick 3. The owner pauses and handles its reply at
tick 12 before handling the timer. Compare dispatch time to the previous
cutoff in the same clock domain. Even a reply offering a later cutoff
cannot restore authority at or beyond tick 10. A recorded transition to
healthy violates the rule. An explicit rejection with authority disabled
passes this case. A missing decision is incomplete evidence. This check
says nothing about server expiry or the correctness of the original cutoff.

For cancellation, correlate the request, cancellation and terminal delivery
by operation ID. Two terminal deliveries violate the contract even if their
results match. A cancellation request alone does not determine which result
wins a race with completion.

#### Scenarios and execution environments

[V04](https://github.com/applied-quorum/etcd-cpp/issues/40) separates named actions, required observations and capabilities
from their execution. Save the seed, scheduler choices, build identity,
configuration and schema version. An unsupported case is visible in the
coverage report and cannot satisfy a required check.

| Environment | What it can establish | Boundary |
|---|---|---|
| P | Allowed event orderings within stated model bounds | Maintain independent transitions and monitors. |
| Deterministic C++ | Real core decisions under controlled time and scheduling | Replay a saved schedule without depending on wall time. |
| [V05](https://github.com/applied-quorum/etcd-cpp/issues/41) scripted gRPC peer | Request receipt, delayed replies, cancellation and stream resets through generated stubs | A peer sending a reply does not establish client delivery. |
| [V06](https://github.com/applied-quorum/etcd-cpp/issues/42) native or Docker etcd | Public client behavior and independent observations of server state | Isolate ports and data, verify readiness and version, then clean up even on failure. |
| [V07](https://github.com/applied-quorum/etcd-cpp/issues/43) fault supervisor | Directional stalls, disconnects and client pauses during live operations | Require evidence the fault occurred. Control a disposable child from outside the paused process. |

Use a scripted peer to withhold one specific RPC reply. A TCP proxy can
stall a connection carrying several streams. Record which fault actually
ran. Keep a healthy control and bound waits and teardown.

#### Comparing and retaining evidence

[V08](https://github.com/applied-quorum/etcd-cpp/issues/44) compares permitted outcomes and causal order across layers.
Use explicit links between sources. Never sort unrelated clocks into a
global history. Normalize revision relationships while preserving gaps.
Report the earliest supported divergence or missing observation.
[V01](https://github.com/applied-quorum/etcd-cpp/issues/16) owns the P property review and Lean cursor lemma.

[V09](https://github.com/applied-quorum/etcd-cpp/issues/45) reduces a failure while preserving causal prerequisites and the
same violated rule. Keep a sanitized regression fixture. Report exact
deterministic replay separately from live reproduction attempts and their
success rate.

### Coverage by client feature

| Feature | Example property | Additional evidence |
|---|---|---|
| Reads | Respect requested revision and consistency | Compare with a controlled member history. |
| Writes and transactions | A lost reply alone cannot prove failure | Suppress a response after commit and independently inspect server state. |
| Watches | Never resume beyond an unacknowledged revision | Exercise replay, compaction and reconnect with slow callbacks. |
| Leases | No stale generation or late reply can restore local authority | Test paused dispatch and actual attached-key expiry separately. |
| Cancellation and shutdown | One terminal completion and no callback after successful drain | Race completion, cancellation and close under native sanitizers. |
| Failover and authentication | Preserve the call budget and reject invalid credentials | Use a disposable cluster with endpoint changes and credential rotation. |

### Required failure cases

| Fault | Acceptance criterion |
|---|---|
| Leader stopped, quorum lost, then restored | Finite calls finish by budget. New eligible operations recover. No unlimited retry loop. |
| Commit succeeds, response disappears | Application sees uncertain outcome. No automatic duplicate mutation. |
| Compaction during reconnect | Explicit resync or successful replay from retained history. Never claim a continuous feed across a gap. |
| Process pause beyond TTL | Stale keepalive cannot revive ownership. Fenced writes from the previous owner fail. |
| Full queue, blocked callback, concurrent close | Control path remains responsive. No deadlock, unsafe free or false drain success. |
| Invalid credentials or certificate | Report the failure. Never fall back to plaintext. Sanitize all diagnostics. |

A model proof covers its assumptions. Simulation explores selected schedules. Real integration tests exercise implementation details outside both models. Publish the boundaries of each claim.

---

## 11 · Benchmarks and release gates

### Comparable baselines

Run the released and pinned upstream C++ clients, official Go client, Rust client and raw gRPC C++ stubs where semantics match. Use the same cluster, payloads, consistency, TLS settings, deadlines and connection warm-up. Record CPU affinity, limits, architecture, compiler flags, versions and workload seeds.

Use Google Benchmark for local operations and an independent load driver for end-to-end tests. Report offered and achieved load. Measure from intended dispatch time for scheduled traffic. Include timeouts, errors and queueing in the report. Repeat runs and publish raw samples with variance.

| Workload | Measures and provisional objectives |
|---|---|
| Reads, writes and CAS | Concurrency 1, 16, 64, 256. Values 128 B to 256 KiB. Test 90/10, 50/50 and 10/90 read/write. Aim for unary p99 within 10% of raw gRPC at matched load. |
| Watches and leases | Sweep 1 to 10,000 subscriptions. Track RSS, thread count, CPU, context switches, network bytes and p50/p95/p99/p99.9. Aim for fivefold lower incremental watch memory at a common feasible load. |
| Shutdown and recovery | Blackhole traffic, restart nodes, stall callbacks. Target return within two seconds under a two-second budget plus measured scheduling tolerance. Report successful drain separately. |
| Memory and runtime | Count client, application and gRPC threads separately. Measure idle and post-burst RSS, allocations and bytes per operation, cycles per completion, queue age and timer lag. Separate executor handoffs from measured OS context switches. |

### CI budgets to calibrate

| Cadence | Proposed checks |
|---|---|
| Commit | Fast unit tests and 100 fixed simulation seeds. |
| Pull request | 1,000 mixed seeds, saved regressions, consumer builds, sanitizer jobs and three-node smoke test. |
| Nightly | Up to 100,000 sharded seeds, P checks, failure injection and platform matrix. |
| Weekly / release | Dedicated performance runs, package install tests and 72-hour release soak. |

**Release blockers.** Any reproducible safety violation, silent event gap, unresolved sanitizer finding or failed declared compatibility test blocks release. Treat speed and memory goals as hypotheses until repeatable baselines establish thresholds.

---

## 12 · Delivery plan and adoption

The [verification track](../BACKLOG.md#verification-sequence) spans milestones.
Begin with V03 before extending lease transport. Reuse the same scenario
definitions locally and in CI. Target a single disposable member and fast
checks per pull request, then schedule three-member Docker runs, process
pauses and longer fault campaigns on Linux. Check that required integration
tests actually ran. Keep native member support for hosts without Docker.

Planning estimate for one experienced contributor at 15–20 hours a week. Treat 20 weeks as a review horizon. Readiness depends on passing gates and obtaining independent feedback.

| Weeks | Work and release checkpoint | Exit evidence |
|---|---|---|
| 1–2 | Reproduce upstream behavior. Review Go, Rust and C++ client designs. Draft API and cancellation RFCs. | Pinned reproducer, control trace, requirement matrix and feedback questions. |
| 3–5 | Model watches, leases and retries in P. Build baseline driver, virtual scheduler and simulated store. | Replay one failing schedule deterministically and compare a small history with real etcd. |
| 6–7 | v0.1–0.2 · Range, mutations, deadlines, transactions and reactor adapter. | Consumer builds and fault after commit with no duplicate mutation. |
| 8–10 | v0.3–0.4 · Multiplexed watches, leases, cancellation and shutdown. | No silent gaps in retained history. Explicit compaction and bounded close. |
| 11–12 | v0.5 · Failover, TLS, authentication, metrics and trace validation. | Three-node failure suite and credential rotation pass. |
| 13–16 | v0.6–0.7 · Adapters, comparison report, soak runs and selected Lean lemmas. | Raw data, reproducible scripts, stated proof boundaries and regression traces. |
| 17–20 | v0.8–1.0 candidate · Downstream trials, packaging and release review. | Independent evaluation, compatibility report and documented unresolved risks. |

### Adoption sequence

1. **Pitaya.** Target its existing client interface. Demonstrate an isolated network outage and bounded shutdown with an honest uncertain revoke result.
2. **NIXL.** Offer a switchable metadata backend. Demonstrate read/watch handoff, stable thread counts and per-peer resource cost at realistic scale.
3. **xLLM.** Demonstrate a relocatable CMake package and session recovery. Preserve the current build as a fallback.

Request feedback early. Make migration optional. Record an organization as an adopter only with public evidence or consent. At week five, reassess scope if there is neither a reproducible advantage nor downstream interest.

---

## 13 · Repository and community

### One durable record per decision

| Where | What belongs there |
|---|---|
| GitHub repository | README, design, motivation, RFCs, architecture decision records (ADRs), test traces, release notes and reproducible scripts. Render docs with MkDocs and Doxygen later. |
| Issues and [Projects](https://docs.github.com/en/issues/planning-and-tracking-with-projects/learning-about-projects/about-projects) | One issue per testable outcome. Track area, priority, owner, dependencies, milestone and evidence. Board columns are Backlog, Ready, Active, Review and Done. |
| [GitHub Discussions](https://docs.github.com/en/discussions/managing-discussions-for-your-community/managing-categories-for-discussions) | Q&A, design ideas, adopter reports and announcements. Convert actionable work to issues. |
| Private reports | Follow the [security policy](../SECURITY.md) or [code of conduct](../CODE_OF_CONDUCT.md). The [community guide](../COMMUNITY.md) describes moderation and channel verification. |

### Proposed RFC process

Use [Kafka’s KIP template](https://cwiki.apache.org/confluence/spaces/KAFKA/pages/50859709/KIP-Template) as inspiration. Kafka keeps proposal text on Confluence and discussion on its mailing list. For this project, keep text and review together in a GitHub pull request.

1. Open an issue for a change to public behavior, wire compatibility, dependencies, concurrency or governance. Routine bug fixes can go straight to a PR.
2. Submit a numbered RFC covering motivation, alternatives, failure semantics, migration and tests. Announce it once. Bring email feedback into the PR with attribution and permission.
3. Allow seven calendar days for ordinary review as a starting policy. Document objections, seek consensus and record the responsible reviewer. Silence does not imply endorsement.
4. Record acceptance, deferral or rejection with rationale. Link accepted decisions to an ADR, implementation issues and tests. Supersede historical records through new decisions.

Keep Notion for private scratch notes if needed. Avoid duplicating the public roadmap or running a second issue tracker. Before opening the list, test posting, moderation, archive visibility, unsubscribe and privacy settings with a non-owner account.

---

## 14 · Future work

- **Transport.** If profiling isolates a material gRPC cost, compare CompletionQueue first. A later nghttp2 adapter would own gRPC framing, flow control, trailers, TLS and streaming. Retain Protobuf wire compatibility. Evaluate Lite or upb separately.
- **Runtime.** Consider io_uring, C++26 senders and receivers, custom coroutine pools or zero-copy buffers only after portable baselines. Reconsider C++23 requirements using downstream build data.
- **Community.** Evaluate C ABI demand, optional observability adapters and a research paper after independent results.
