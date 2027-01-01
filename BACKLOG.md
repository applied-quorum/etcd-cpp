# Milestone backlog

Use the linked issues for status. A dash means no dependency.

| ID | Milestone | Task | Depends on | Acceptance evidence |
|---|---|---|---|---|
| E01 | Discovery | [Measure lease revoke during a partition](https://github.com/applied-quorum/etcd-cpp/issues/1) | — | Pinned build, healthy control, timing and outcome logs |
| E02 | Discovery | [Reproduce snapshot to watch race](https://github.com/applied-quorum/etcd-cpp/issues/2) | — | Compare watch from now with R+1 under controlled deletion |
| E03 | Discovery | [Measure thread and memory growth](https://github.com/applied-quorum/etcd-cpp/issues/3) | — | RSS, threads and p99 at increasing subscriptions with a safety cap |
| E04 | Discovery | [Review native client alternatives](https://github.com/applied-quorum/etcd-cpp/issues/4) | — | Go, Rust and C++ comparison and patch versus replacement decision |
| G01 | Discovery | [Prepare public channels](https://github.com/applied-quorum/etcd-cpp/issues/5) | — | Conduct inbox, Discussion lock and unlock, and private vulnerability reporting tests |
| G02 | Discovery | [Seek downstream feedback](https://github.com/applied-quorum/etcd-cpp/issues/6) | E01,E02,G01 | Document outreach approval and responses, including objections |
| D01 | Design | [Resolve cancellation RFC](https://github.com/applied-quorum/etcd-cpp/issues/7) | E01 | Review log and agreed drain semantics |
| D02 | Design | [Specify recovery and lease invariants](https://github.com/applied-quorum/etcd-cpp/issues/8) | E02 | P monitors and a known bad trace each should reject |
| D03 | Design | [Build deterministic scheduler](https://github.com/applied-quorum/etcd-cpp/issues/9) | D01 | Reproduce and minimize a deadline race |
| D04 | Design | [Implement simulated etcd subset](https://github.com/applied-quorum/etcd-cpp/issues/10) | D03 | Match permitted histories on a real cluster |
| C01 | 0.1 | [Package core and reactor adapter](https://github.com/applied-quorum/etcd-cpp/issues/11) | D04 | Install and link C++17, 20 and 23 consumers |
| C02 | 0.2 | [Implement KV and transaction policies](https://github.com/applied-quorum/etcd-cpp/issues/12) | C01 | Lost response yields an uncertain outcome |
| C03 | 0.3 | [Multiplex watches](https://github.com/applied-quorum/etcd-cpp/issues/13) | C02,D02 | Compaction, cancellation and slow-consumer regressions |
| C04 | 0.4 | [Implement leases](https://github.com/applied-quorum/etcd-cpp/issues/14) | C02,D02 | Stale-generation and paused-owner regressions |
| C05 | 0.5 | [Verify failover and authentication](https://github.com/applied-quorum/etcd-cpp/issues/15) | C03,C04 | Three-node TLS, rolling upgrades, token rotation |
| V03 | Verification | [Define a shared event schema and invariant checker](https://github.com/applied-quorum/etcd-cpp/issues/39) | D02,D03 | Versioned traces, independent verdicts and negative fixtures |
| V04 | Verification | [Run shared scenarios with deterministic replay](https://github.com/applied-quorum/etcd-cpp/issues/40) | V03 | Replay manifest, capability matrix and repeatable failing seed |
| V05 | Verification | [Extract reusable scripted gRPC peers](https://github.com/applied-quorum/etcd-cpp/issues/41) | V04 | Unary and streaming faults through real C++ stubs |
| V06 | Verification | [Provision disposable native and Docker etcd clusters](https://github.com/applied-quorum/etcd-cpp/issues/42) | V04,D04 | Isolated member and three-node runs with verified cleanup |
| V07 | Verification | [Inject network faults and client pauses](https://github.com/applied-quorum/etcd-cpp/issues/43) | V05,V06 | Directed partition, paused owner and recovery traces |
| V08 | Verification | [Compare observable histories across verification layers](https://github.com/applied-quorum/etcd-cpp/issues/44) | V05,V06,V07 | Cross-layer projections, divergence reports and coverage matrix |
| V09 | Verification | [Minimize counterexamples and generate replay regressions](https://github.com/applied-quorum/etcd-cpp/issues/45) | V08 | Reduced causal trace and repeatable regression fixture |
| V01 | 0.6 | [Check trace conformance and cursor lemma](https://github.com/applied-quorum/etcd-cpp/issues/16) | C05 | P monitor output, stated assumptions and Lean check |
| V02 | 0.7 | [Publish comparative benchmarks](https://github.com/applied-quorum/etcd-cpp/issues/17) | E03,C05 | Raw traces, CPU and memory profiles, workload manifest |
| A01 | 0.8 | [Pilot downstream adapters](https://github.com/applied-quorum/etcd-cpp/issues/18) | G02,V02 | Pitaya, NIXL and xLLM trial reports with limitations |
| R01 | 1.0 candidate | [Review release](https://github.com/applied-quorum/etcd-cpp/issues/19) | A01,V01 | Soak, compatibility, licensing and incident-response records |

### Verification sequence

Start V03 with lease renewal and cancellation. V04 makes scenarios replayable.
V05 and V06 can then proceed in parallel. V07 combines those environments
for fault tests. V08 compares the resulting histories and V09 turns failures
into smaller regressions. The [verification design](docs/DESIGN.md#shared-verification-infrastructure)
describes the evidence each layer can provide.

These tasks track shared infrastructure across milestones. V01 retains the
property-specific P monitor review and Lean cursor proof. Track coverage
for each API separately so a passing model cannot stand in for a missing
transport test.
