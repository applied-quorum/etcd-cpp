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
