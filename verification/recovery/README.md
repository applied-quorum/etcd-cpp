# Recovery and lease invariants

[Issue #8](https://github.com/the123saurav/etcd-cpp/issues/8) defines the
safety checks for the proposed [watch design](../../docs/DESIGN.md).
The executable specification has two independent owners and separate monitors.
It does not use the gRPC implementation.

## Run

With .NET 8 and P 3.1.0 on PATH, run the following from the project root.

```sh
bash verification/recovery/check.sh
```

The existing cancellation check also invokes this suite. The runner samples
1,000 watch schedules and 1,000 lease schedules with seed 7 and a limit of
200 steps. Hitting the bound fails the run. Each deterministic regression
runs once on the clean owner and once with a single fault. Only a checker
exit code of 1 and the expected assertion in a fresh trace pass a negative
control. Run a single case after compilation to inspect its trace.

```sh
cd verification/recovery
p check PGenerated/PChecker/net8.0/Recovery.dll -tc tcBadOldLease -s 1 --seed 7
cat PCheckerOutput/BugFinding/Recovery_0_0.txt
```

## Watch contract

[Watch.p](Watch.p) starts after a complete snapshot at revision 100. Each
frame represents a complete revision. There is one outstanding batch per
subscription. The transport generation filters new frames. The delivery
ticket tracks already admitted work independently. An acknowledgement is
local to this client. It does not send a server-side acknowledgement.

- The implicit path advances on normal callback return. A throw closes
  admission with CallbackFailed and leaves the revision unacknowledged.
- Manual delivery transfers one ticket at callback start. An acknowledgement
  can race callback return. Neither return alone nor receipt of a progress
  message while busy advances the manual cursor. Abandonment closes admission
  with DeliveryAbandoned. A duplicate or mismatched ticket has no effect.
- A disconnect invalidates future inputs from the old generation. A reserved
  callback can still start. Wait for existing delivery and callback cleanup
  before recreating the subscription at the safe cursor plus one.
- Cancellation closes admission. It preserves the ability to resolve an
  issued ticket. Neither resolution nor a reconnect can reopen admission.
  Current-generation compaction closes admission for resynchronization.
- Drain requires closed admission and no queued callback, running callback
  or unresolved ticket. A caller retaining a ticket indefinitely can prevent
  drain. The model observes successful drain probes. It does not model
  wall-clock timeouts, executor capacity or the WouldDeadlock return code.

The monitor computes its own expected cursor from callback and ticket events.
A valid, ordered progress notification can establish a later safe cut only
when delivery is idle. The race harness always supplies a final resolution,
callback return, cancellation and drain probe. Its hot-state check exercises
eventual drain under these assumptions.

## Lease contract

[Lease.p](Lease.p) models local permission to perform lease-dependent work.
Suspicion suspends permission. A timely refresh can restore it only in the
currently active generation. Expiry, revocation or crossing the local safety
deadline ends that generation. A subsequent acquisition is explicit and has
a new epoch even if a numeric lease ID is reused. An ended generation cannot
be renewed by a delayed response. The harness races replies across three
acquisitions. A separate deterministic test inserts the old reply at seven
positions around expiry, reacquisition and suspicion. The monitor also counts
accepted renewals so a stale reply cannot silently extend a healthy lease.
Timeliness and safety expiry are environmental inputs.
External resources still need to enforce fencing. This model cannot prove
server ownership or the correctness of a TTL estimate.

## Discriminating traces

The suffixes below identify the tcGood and tcBad pairs in
[Scenarios.p](Scenarios.p). Each pair receives the same ordered stimuli.

| Suffix | Fault the monitor must reject |
| --- | --- |
| Early | Reserve 101 and advance before delivery |
| Revive | Disconnect, cancel and recreate on reconnect |
| Stale | Admit a generation 1 frame after generation 2 connects |
| DropTicket | Disconnect while an issued ticket is still held and discard it |
| FalseDrain | Cancel and report drain with a queued callback |
| OldLease | Accept an epoch 1 refresh while epoch 2 is suspect |
| AutoAbandon | Silently advance on destruction of a pending ticket |
| DoubleAck | Accept the same ticket twice |
| AckThrow | Treat an implicit callback exception as success |
| SkipResume | After reconnect, skip the next undelivered revision |

## Live handoff control

[Issue #2](https://github.com/the123saurav/etcd-cpp/issues/2) supplies the
initial cursor regression. With Python 3 and etcd 3.5.16, run

```sh
python3 verification/recovery/handoff.py /path/to/etcd
```

CTest also registers watch_handoff when ETCD_TEST_BINARY is configured.
The script starts a disposable loopback member. It reads key a at R, deletes
it and creates a watch without a start revision. Only after the creation
response does it write a marker. The control sees only the marker. Replay
from R + 1 must also see the delete. After physical compaction at the marker,
the old cursor must be rejected and a fresh read must contain only the
marker. This is a protocol-level control through the JSON gateway.

The P runs sample bounded schedules. They assume complete ordered batches
and do not check wire fragmentation, arbiter fairness across subscriptions,
durable application effects or arbitrary schedules.
