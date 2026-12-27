# Milestone backlog

All work is initially unassigned. Convert each row into an issue using its stable key. A dash means no dependency.

| ID | Milestone | Task | Depends on | Acceptance evidence |
|---|---|---|---|---|
| E01 | Discovery | Measure lease revoke during a partition | — | Pinned build, healthy control, timing and outcome logs |
| E02 | Discovery | Reproduce snapshot to watch race | — | Compare watch from now with R+1 under controlled deletion |
| E03 | Discovery | Measure thread and memory growth | — | RSS, threads and p99 at increasing subscriptions with a safety cap |
| E04 | Discovery | Review native client alternatives | — | Go, Rust and C++ comparison and patch versus replacement decision |
| G01 | Discovery | Prepare public channels | — | Two-account moderation and private reporting test |
| G02 | Discovery | Seek downstream feedback | E01,E02,G01 | Document outreach approval and responses, including objections |
| D01 | Design | Resolve cancellation RFC | E01 | Review log and agreed drain semantics |
| D02 | Design | Specify recovery and lease invariants | E02 | P monitors and a known bad trace each should reject |
| D03 | Design | Build deterministic scheduler | D01 | Reproduce and minimize a deadline race |
| D04 | Design | Implement simulated etcd subset | D03 | Match permitted histories on a real cluster |
| C01 | 0.1 | Package core and reactor adapter | D04 | Install and link C++17, 20 and 23 consumers |
| C02 | 0.2 | Implement KV and transaction policies | C01 | Lost response yields an uncertain outcome |
| C03 | 0.3 | Multiplex watches | C02,D02 | Compaction, cancellation and slow-consumer regressions |
| C04 | 0.4 | Implement leases | C02,D02 | Stale-generation and paused-owner regressions |
| C05 | 0.5 | Verify failover and authentication | C03,C04 | Three-node TLS, rolling upgrades, token rotation |
| V01 | 0.6 | Check trace conformance and cursor lemma | C05 | P monitor output, stated assumptions and Lean check |
| V02 | 0.7 | Publish comparative benchmarks | E03,C05 | Raw traces, CPU and memory profiles, workload manifest |
| A01 | 0.8 | Pilot downstream adapters | G02,V02 | Pitaya, NIXL and xLLM trial reports with limitations |
| R01 | 1.0 candidate | Review release | A01,V01 | Soak, compatibility, licensing and incident-response records |
