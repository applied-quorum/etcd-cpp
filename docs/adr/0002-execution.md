# ADR 0002 · Direct unary dispatch and serialized stream ownership

Proposed for [issue #7](https://github.com/the123saurav/etcd-cpp/issues/7).
Extends [ADR 0001](0001-transport.md) and informs [RFC 0001](../rfcs/0001-cancellation.md).
The installed core supports unary KV and transactions. Stream execution
remains proposed. See [ADR 0003](0003-drain.md) for callback lifetime.

## Decision

A simple request should be able to complete without starting a client worker,
passing through a dispatcher or allocating a queue entry for each transition.
Keep the transport independent of where the application schedules work.

| Path | Who owns mutable state | Where work runs |
|---|---|---|
| Blocking unary | One operation and its active attempt | Caller submits directly. A short transport reaction publishes the outcome and wakes the waiter. |
| Async unary | Same operation plus a reserved completion | Caller submits directly. The winner posts one completion to the chosen executor. |
| Retry | Same operation, fresh attempt generation | Scheduler triggers a new dispatch with the remaining budget. |
| Watches and leases | One serialized owner per stream or coordination group | Transport and timer events enter the owner's bounded queue. One worker at a time advances the state machine. |

A shard groups state for scheduling. Start with no mandatory partitioning.
A watch stream can own many subscriptions. A logical owner may migrate between
workers as long as its handlers never overlap and state publication is synchronized.
A slow subscriber must have its own limit and an explicit overflow outcome.
Splitting owners across workers helps independent streams. It cannot parallelize
a single ordered stream without an additional ordering protocol.

## Execution and lifetime contract

- A blocking unary call needs no client callback pool. Applications may supply
  execution and timer services. Otherwise initialize shared workers lazily when
  needed. Count gRPC's own threads separately. Keep framework types out of public headers.
- Require nonblocking submission, explicit rejection, no inline user callbacks
  and a progress and shutdown contract. Reserve terminal delivery before
  accepting work. If a supplied executor cannot honor reservations, use a
  compatible delivery adapter or reject admission. Never block a progress
  thread on work scheduled to the same exhausted pool.
- Coordinate admission with shutdown so every accepted call is visible to
  close. Avoid a global registry lookup on each completion. Bind the attempt
  to its operation and generation. A stale attempt may release its own
  resources but cannot settle the current attempt.
- For a unary call, one operation-local decision serializes outcome selection
  against cancellation, deadline and attempt replacement. Check the monotonic
  deadline at that decision, even if the timer is delayed. Publish an owning
  result before notifying. Preserve unknown mutation outcomes after possible dispatch.
- Treat completion, callback drain and transport cleanup as separate events.
  Keep buffers, contexts, notification storage and callback captures alive
  through their last use. An early return requires independently owned state.
  Never reuse an address as the sole identity of an attempt.
- Keep user code outside gRPC reactions and internal locks. When work starts
  outside a streaming reaction, account for the required gRPC holds through
  final completion. Limit work per queue drain so timers and cancellation progress.

## Allocation baseline

Use ordinary allocation, move results and embed bookkeeping in operation
storage when lifetimes coincide. Stack storage is valid only if the call
cannot return before the final access. Set count and byte budgets even when
there is no pool. A reservation is a capacity guarantee and need not allocate
a whole operation at startup.

For example, 10,000 idle watches might need 10,000 live subscription records.
A free list cannot reduce those live bytes. Measure record size, buffered
events and per-stream overhead first. A pool is a candidate for repeatedly
created and destroyed objects whose allocation cost shows up in profiles.

## Decisions left to measurement

| Question | Baseline and experiment | Evidence that would change the default |
|---|---|---|
| Add shards or dedicated workers? | Vary owner placement and workers independently. Compare one runnable owner with multiple independent owners at fixed load. | Sustained queue age and timer lag fall, with better tail latency or throughput per core under skew. Check idle thread and memory cost. |
| Add a pool? | Compare ordinary allocation with a capped size class for the hottest object. Include cross-thread release, burst then idle and many clients. | Allocator CPU or contention explains a measured bottleneck, and reuse improves end-to-end results within the retained-memory budget. |
| Change synchronization? | Compare a short per-operation mutex and condition variable with a single-winner atomic protocol using equivalent timeout and lifetime guarantees. | Lower cycles or tail latency at matched load, including cancellation storms. Check retries, cache contention and waiter wakeups. |
| Change transport or batching? | Compare reactors to CompletionQueue and vary events per drain independently. | Lower CPU per completion or higher sustainable throughput without worse deadline accuracy, callback fairness or shutdown behavior. |

Use [the benchmark matrix](../DESIGN.md#11--benchmarks-and-release-gates)
and record the compiler, allocator, CPU topology, workload, offered load,
queue limits and user callback cost. Compare both a local transport stub and
a real cluster. Report executor submissions separately from voluntary and
involuntary OS context switches. Separate client bookkeeping allocations
from payload, transport and executor allocations.

Before each comparison, name the target metric and acceptable regression
budgets for tail latency, memory, CPU and errors. Change one variable at a
time and repeat until the gain is distinguishable from run-to-run variation.
Keep the simpler baseline when results are inconclusive. Keep evidence with
the [resource study](https://github.com/the123saurav/etcd-cpp/issues/3)
and [comparative benchmarks](https://github.com/the123saurav/etcd-cpp/issues/17).

## Verification before implementation changes land

Model cancellation, completion, admission and shutdown in P. Replay the same
races against production transitions with virtual time, including a stale
attempt after reuse, a stalled callback and a saturated executor. Require
a single terminal outcome, no callback after successful drain and no
premature reclamation. Run real transport tests and sanitizers separately.
A pool must also survive delayed returns, stale generations and release
from a different worker. Keep an ordinary-allocation fallback for comparison.
