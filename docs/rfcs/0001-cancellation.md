# RFC 0001 · Cancellation and drain

**Draft for review.** Tracks [D01](https://github.com/the123saurav/etcd-cpp/issues/7). See [ADR 0002](../adr/0002-execution.md) for execution options.

## Problem

An application cannot safely free callback-owned state based only on a cancellation request. A blocking destructor can deadlock if called inside its own callback.

## Proposal

Cancellation is an idempotent request. Its effect depends on which transition wins.

- **Unary call.** The operation arbitrates dispatch, cancellation, deadline and completion locally. A cancel that wins before dispatch prevents the send. Once dispatch is possible, cancellation alone cannot establish whether a write took effect. Check the absolute deadline when deciding the result. Preserve a previously committed outcome and the single reserved terminal notification.
- **Subscription.** The serialized owner stops admitting new events when it processes cancellation. Count admitted callbacks before enqueueing them and until they return, including exceptional exits. A queued callback may still start. A late stream event cannot reopen admission.
- **Drain.** Success requires closed callback admission and zero outstanding reservations, queued tasks or running callbacks for the handle. A call that would wait on itself returns `WouldDeadlock`. If the drain budget expires first, return `Incomplete`. Captured references must remain valid until quiescence is established.
- **Reclamation.** Callback drain and transport completion are independent. Each attempt retains its context, buffers and reactor until the transport finishes using them. Only the last release permits reuse. This rule applies even with no dedicated runtime thread.

For example, a caller cancels after dispatch and the terminal notification runs. Drain may now succeed even though the transport has yet to deliver its final reaction. That reaction releases the old attempt without notifying the user again.

## Alternatives and cost

Always joining in the destructor can block an I/O thread. Detaching callbacks transfers lifetime hazards to users. The proposed approach needs generation checks, outstanding callback accounting and a reserved completion slot.

## Verification

Cancel before dispatch, while queued, during a callback, during reconnect and after terminal completion. Race a timeout against final completion. Simulate late events, then run the same cases under TSan. Require a single terminal outcome and no callback after successful drain.

## Migration and open decision

A caller need not invoke drain for completed operations to be reclaimed. Decide whether handle destruction requests cancellation alone and whether to offer a separate scoped join helper. Reject any solution that waits on the calling executor.
