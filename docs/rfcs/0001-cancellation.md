# RFC 0001 · Cancellation and drain

**Draft for review.** Tracks D01. No public review has opened.

## Problem

An application cannot safely free callback-owned state based only on a cancellation request. A blocking destructor can deadlock if called inside its own callback.

## Proposal

Cancellation is idempotent and prevents new admissions once the owner observes it. An already admitted callback may still run. Drain waits for the callback count to reach zero and prevents further admissions. Reentrant drain returns WouldDeadlock. Deadline expiry returns Incomplete and leaves resources owned by the runtime. A successful drain prevents future callbacks for this subscription.

## Alternatives and cost

Always joining in the destructor can block an I/O thread. Detaching callbacks transfers lifetime hazards to users. The proposed approach needs generation checks, outstanding callback accounting and a reserved completion slot.

## Verification

Cancel before dispatch, while queued, during a callback, during reconnect and after terminal completion. Race a timeout against final completion. Simulate late events, then run the same cases under TSan. Require a single terminal outcome and no callback after successful drain.

## Migration and open decision

An adapter must retain state until drain succeeds. Decide whether handle destruction requests cancellation alone and whether to offer a separate scoped join helper. Reject any solution that waits on the calling executor.
