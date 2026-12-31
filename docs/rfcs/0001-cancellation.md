# RFC 0001 · Cancellation and drain

**Selected for implementation** · [D01](https://github.com/the123saurav/etcd-cpp/issues/7) · [Execution model](../adr/0002-execution.md)

A cancellation request alone cannot tell an application when it can free callback
state. A blocking destructor can deadlock inside its own callback. This contract
applies to [unary KV handles](0003-kv.md) and guides future subscriptions.

## Unary decision

Reserve one terminal notification before accepting an asynchronous call. Serialize
dispatch, completion, cancellation and timeout per operation. At each decision,
preserve any committed result first. Otherwise sample the monotonic clock under
the same synchronization. At or beyond the absolute deadline, commit expiry,
even when the timer is late. Before the deadline use the following rules.

| Event while pending | Effect |
| --- | --- |
| Dispatch | Mark the attempt as possibly sent before handing it to the transport. |
| Cancellation | Commit cancellation. Suppress dispatch if possible, otherwise request transport cancellation. |
| Current attempt completes | Commit its result. |
| Early timer or stale completion | Leave the result pending. Release only the old attempt's resources when safe. |

A committed outcome prevents further dispatch. Publish an owning result before
waking a waiter or posting the single reserved callback. Invoke user code outside
locks and transport reactions. After possible dispatch, a local timeout or
cancellation leaves the effect of a mutation unknown. Never infer rollback.

## Subscription and handle lifetime

The serialized owner closes admission when it processes cancellation or shutdown.
Reserve each callback before enqueueing it. Queued callbacks can still start.
A late event or reconnect cannot reopen a closed subscription. Account for
exceptional callback exits and release each reservation exactly once.

Cancellation is idempotent. Destroying the owning handle requests cancellation
without joining. A caller needing quiescence must retain the handle and explicitly
drain before destruction. A scoped joining helper is deferred.

## Watch acknowledgement

Choose the policy per subscription. The proposed implicit policy borrows a
complete batch and acknowledges normal return. An exception stops delivery
with CallbackFailed. The manual policy transfers a move-only delivery ticket
and permits one outstanding batch. Destruction without acknowledgement
reports DeliveryAbandoned. The client never automatically retries that batch.
An acknowledgement is local and may occur before or after callback return.

A stream generation filters network responses. An independent ticket identifies
admitted work. Disconnect preserves that ticket. Recreate the subscription at
the last safe revision plus one only after delivery settles and callback cleanup
finishes. Cancellation preserves the right to settle an issued ticket without
reopening admission. Stale or repeated acknowledgements have no effect.
See the [recovery monitors](../../verification/recovery/README.md).

## Drain

Drain observes progress independently of cancellation. For unary calls admission
closes after the terminal slot is reserved. For subscriptions, request cancellation
first to stop ongoing admission. Evaluate these conditions in order.

1. Return `Drained` if admission is closed and no callback remains reserved,
   queued or running and no manual ticket remains outstanding. No callback
   for this handle can start afterward.
2. Return `WouldDeadlock` if waiting requires this callback or the calling
   executor's occupied progress capacity.
3. Return `Incomplete` if the separate drain budget has expired.
4. Otherwise wait for progress or budget expiry and recheck.

Until successful drain, the delivery owner retains callback storage and captures.
Callers must keep borrowed objects alive through the last callback. Drain is
optional for internal cleanup. The transport retains its context, buffers and
reactor through final use, even after callback drain. Early return requires
independently owned storage. A late final reaction cleans up without delivering
another result. Reuse requires the last reference to be released.

## Review log

- 2026-12-27 · Chose deadline precedence at the decision point and cancellation
  on handle destruction. A callback may destroy its own handle safely.
- 2026-12-27 · Rejected counting only running callbacks. In the faulty P model,
  cancellation posts a terminal callback, then drain succeeds before it starts.
  Preserve the reservation from acceptance through callback return.
- 2026-12-31 · Reviewed [E01](../../MOTIVATION.md) alongside the reservation
  counterexample and [recovery checks](../../verification/recovery/README.md).
  Adopt the separate deadline, cancellation and drain rules in
  [ADR 0003](../adr/0003-drain.md). Independent review remains open.

## Verification

With .NET 8 and P 3.1.0 on PATH, run `bash verification/cancellation/check.sh`
from the repository root. The [P model](../../verification/cancellation/Cancellation.p)
samples 1,000 schedules each for a unary call and a bounded subscription with
seed 7. The negative control must produce the specific false-drain assertion.
Progress assumes eventual transport completion and callback return.

The [C++ reference](../../verification/cancellation/reference.cpp) runs via
`ctest --test-dir build -R cancellation --output-on-failure` after building.
It enumerates 180 orders of dispatch, finish, cancellation, virtual deadline,
timer and delivery probe, with finish after dispatch and timer after deadline.
It also checks exceptional return, subscription accounting and a real-thread
race under the separate ThreadSanitizer job.

These bounded checks cover the reference rules. They do not prove the gRPC
implementation, executor progress, generation reuse or retry correctness.
The [deterministic scheduler](https://github.com/the123saurav/etcd-cpp/issues/9)
exercises selected KV races. Executor saturation and stalled streaming
work need additional coverage.
