# Evidence log

## E01 · Can shutdown wait for lease revoke?

On December 27 we tested two unmodified builds of etcd-cpp-apiv3 against
fresh three-member etcd 3.5.21 clusters on loopback. Each trial paired a
healthy call with a stalled call through the same TCP relay.
[Per-trial observations](experiments/revoke/observations.csv) retain the
timing, status and byte counts from the original logs.

| Client | Healthy revoke, microseconds | Stalled process still outstanding, milliseconds |
| --- | --- | --- |
| v0.15.4 | 1355, 1458, 1023 | 4006, 4008, 4004 |
| 7c6e714 | 1368, 934, 1066 | 4003, 4009, 4005 |

**Reproduction parameters.** Debian 13 amd64, g++ 14.2.0, C++17,
-DWITH_GRPC_CHANNEL_CLASS, gRPC++ 1.51.1, Protobuf 3.21.12, Python 3.12.
The [release](https://github.com/etcd-cpp-apiv3/etcd-cpp-apiv3/tree/ba6216385fc332b23d95683966824c2b86c2474e)
and [upstream snapshot](https://github.com/etcd-cpp-apiv3/etcd-cpp-apiv3/tree/7c6e714f188f9576e25e0350cac4181139eec23e)
used SyncClient with a 1000 ms gRPC timeout and a fresh 60 s lease per call.

1. Wait for the grant response before releasing the revoke caller.
2. For the control, forward both directions. Measure the synchronous
   leaserevoke call with a steady clock. All six returned code zero.
3. For the stall, consume and discard client-to-server bytes before releasing
   the caller. Continue forwarding the reverse direction. The OS still
   acknowledges TCP bytes. This models an application relay stall, not packet loss.
4. Start a separate four-second process watchdog at release. Kill the probe
   if it has not exited. Each stalled run discarded 105 bytes.

All six stalled observations are right-censored. The watchdog includes process
overhead. Its readings are neither completed RPC timings nor measurements of
graceful drain. The final remote effects are unknown. This small sample motivates
[separate drain semantics](docs/adr/0003-drain.md). It cannot establish a
latency distribution, a root cause or a comparison with this client.

## E02 · Snapshot to watch handoff

Three runs on December 31 used the [loopback regression](verification/recovery/handoff.py)
with etcd 3.5.16. Run it from the repository root with Python 3.

```sh
python3 verification/recovery/handoff.py /path/to/etcd
```

The snapshot at 2 included key a. A delete at 3 preceded watch creation.
After the creation reply, the marker write at 4 reached the new watch.
Replay from 3 delivered the delete followed by the marker. Physical compaction
at 4 invalidated the old cursor. A fresh read contained only the marker.
This tests the JSON gateway protocol. It does not measure failover.

## E03 · Next measurement

Measure idle and active subscription costs under a fixed memory and thread
budget. Record versions, workload, raw outcomes, failures and resource limits.
