# ADR 0003 · Separate cancellation from callback drain

Selected for implementation on December 31, 2026 under [#7](https://github.com/the123saurav/etcd-cpp/issues/7).
This is a project design decision. Independent review of executor progress
and transport lifetime remains open.

## Decision

Use [RFC 0001](../rfcs/0001-cancellation.md) as the contract. Keep the first
terminal decision. For a pending call with a deadline of 50 ms, a completion
committed at 49 ms wins even if delivered later. A decision at 50 ms commits
expiry even if a cancellation or completion arrives before the timer callback.
A potentially dispatched mutation may have taken effect.

Cancellation closes future admission when processed. Never block a handle
destructor on a transport reply. A queued callback holds its reservation until
return, including exceptional return. A manual ticket is a distinct obligation.
A caller that needs quiescence retains the handle and drains against its own
budget. A self-dependent wait returns WouldDeadlock. Budget expiry with work
outstanding returns Incomplete. Neither result permits freeing borrowed state.

The delivery owner keeps callback storage through completion. Callers own any
borrowed referents. The transport retains independent storage through its last
reaction. Successful callback drain does not imply transport shutdown or
remote lease revocation.

## Alternatives and checks

The [revoke samples](../../MOTIVATION.md) give no usable upper bound for a
blocking destructor. Counting only running callbacks admits false drain after
enqueue. The faulty control in the [cancellation model](../../verification/cancellation/Cancellation.p)
exposes that schedule. The [watch model](../../verification/recovery/README.md)
also exercises cancellation while a ticket remains outstanding.

Allow further feedback on the linked issue. Revisit the decision if an
executor cannot preserve reservations across shutdown or cannot identify
a wait that depends on its own occupied capacity.
