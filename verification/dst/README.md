# Deadline schedule regression

[D03](https://github.com/the123saurav/etcd-cpp/issues/9) exercises the
[unary decision core](../../src/unary_decision.hpp) shared with the
threaded cancellation test. The installed channel and blocking gRPC adapter
are unchanged. The simulator has one thread and no wall clock.

From a configured build at the repository root, run

```sh
cmake --build build --target deadline_dst
ctest --test-dir build -R '^deadline_dst$' --output-on-failure
build/tests/deadline_dst --replay verification/dst/deadline.trace > build/replay.trace
cmp verification/dst/deadline.trace build/replay.trace
```

Seed 3 schedules a reply at the 100 ms deadline before the eligible timer.
The negative control supplies a stale clock sample to completion. Removing
the unrelated wakeup, drain probe and cancellation reduces the failure to
dispatch and reply. The trace ends at the first invalid success. Replay
returns zero when it reproduces the trace, including this expected failure.
The test also requires expiry with the correct clock under the same ordering.

## Scheduling contract

- Dispatch, response, cancellation and timer each execute one serialized
  decision. Enqueue, start, return and drain are separate events. An accepted
  call reserves its notification until callback return. Transport cleanup
  may follow drain.
- Time advances only when ready work runs out. Ties enter the ready vector
  by increasing ID. Choice uses an MT19937-64 draw modulo ready count.
  Removal swaps with the last element. Every child records its cause.
- The header identifies the format and scenario version, seed, timing and
  fault settings. Keep the Git revision alongside the trace in the test
  report so the logical fixture stays comparable across builds.
- Rows record chosen ID, nanoseconds, draw, eligible events, parent and
  post-transition state. Replay checks each row and rejects extra or missing
  steps. The step limit bounds nonterminating workloads.
- Reduction reruns candidates with groups of optional inputs removed and
  requires the same invariant to fail. Generated consequences always follow
  their causes. This heuristic does not guarantee a global minimum.

Seeds 0 through 255 must cover all six orders of reply, cancellation and
timer at the boundary. Separate scenarios check an earlier reply, cancellation
with a delayed reply, and a late timer. The transport is scripted. There is
no server model, retry generation, CPU memory model or real gRPC scheduling.

## Simulated etcd subset

[D04](https://github.com/the123saurav/etcd-cpp/issues/10) uses a single
member, a revision log and a per-key index of revision IDs. One scheduler
event owns each transaction. Validate the selected branch before mutation.
A missing delete or an empty branch consumes no revision. Replay groups
changes by main revision and preserves mutation order within a batch.

Compaction keeps the last live value before the floor when no change at
the floor replaces it. Events at the floor, including deletes, remain
available. A watch here is a bounded history query. Zero means start now.
Lease timers carry a generation that survives ID reuse. Renewing schedules
a new timer. Expiry and revoke share a deletion path.

Build and run from the repository root with a configured test build and
an etcd 3.5.16 executable. The runner launches its own temporary loopback
members. It takes an executable path, never an existing cluster endpoint.

```sh
cmake --build build --target store_dst transport_dst history_dst
ctest --test-dir build -R '^(store|transport)_dst$' --output-on-failure
python3 verification/dst/compare.py build/tests/history_dst "$(command -v etcd)" --seed 10
```

The fixed history checks create and modification revisions, versions, a
version-equality transaction, deletes, bounded watch replay, compaction
on a transaction and a deletion, and expiry of one leased key. Normalize
revisions against the empty snapshot. Check continued presence after grant,
then poll for removal with a 15-second watchdog and verify the delete event.
Expiry times need not match. The watchdog bounds the test only.

Generated histories pair each mutation with a current range read. CI uses
32 mutations per pull request and 512 with a run-specific seed nightly.
On mismatch the job prints both histories through the failing observation,
seed and member version. The reducer trims the suffix and tries removing
groups of independent inputs. It preserves revision-dependent prefixes.
Rerun with the reported seed and count. The line protocol accepts only
the synthetic workloads in compare.py.

The separate unary transport fixture schedules send, receipt, application,
response and delivery. It exercises a dropped third reply, directional
partitions, late replies, a server stall, local cancellation on reset and
seeded loss. Replay checks scheduling choices, loss draws and outcomes.
The test inspects the server independently. A timeout alone cannot establish
whether a dispatched write committed.

This subset omits nested transactions, streaming delivery, election and
replication, authentication and wire-level failures. Real-member comparison
covers sequential histories. It does not establish equivalence for arbitrary
concurrent executions or validate a production retry policy.

## Local lease authority

Run the serialized C++ owner with virtual time, without etcd or gRPC.

```sh
mkdir -p build
c++ -std=c++17 verification/dst/lease.cpp -o build/lease
./build/lease
```

Only healthy owners can admit dependent work. Sample the clock immediately
before admission and on reply dispatch. A paused owner may have missed its
timer. At the cutoff, even a queued successful reply cannot restore authority.
Suspicion before the cutoff is reversible. Only a fresh grant starts a new
generation after loss. Each owner permits one pending refresh and rejects
retired attempts within the same generation.

The test permutes six events after local timeout and confirmed loss, then
checks the exact new cutoff. It also probes the old cutoff and retry races.
The [P model](../recovery/Lease.p) abstracts timeliness and generation changes.
The C++ test additionally checks concrete deadline comparisons and attempt IDs.
Neither validates TTL estimation, stream routing or remote fencing. A protected
resource must still reject stale writes.
