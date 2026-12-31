# Experimental prefix watches

Use one WatchStream per group of consumers that can share an endpoint and
a transport failure. Each stream opens one bidirectional gRPC call. Test on
disposable plaintext endpoints only. The application schedules the stream
owner and its consumers. This API does not start a polling loop.

## From a snapshot to a subscription

```cpp
#include <etcd/client.hpp>
#include <chrono>
#include <map>
#include <thread>

int main() {
    auto client = etcd::Client::insecure("127.0.0.1", 2379);
    auto snapshot = client.get_prefix("jobs/");
    if (!snapshot) return 1;
    std::map<std::string, std::string> cache;
    for (const auto& kv : snapshot.value().kvs) cache[kv.key] = kv.value;

    auto stream = client.watch_stream();
    auto sub = stream.prefix("jobs/", snapshot.value().header.revision,
        [&cache] (const etcd::WatchBatch& batch) {
            for (const auto& change : batch.events) {
                const auto& kv = change.kv;
                if (change.kind == etcd::WatchEvent::Kind::Delete)
                    cache.erase(kv.key);
                else cache[kv.key] = kv.value;
            }
        });

    using namespace std::chrono_literals;
    auto deadline = std::chrono::steady_clock::now() + 5s;
    while (std::chrono::steady_clock::now() < deadline &&
           sub.status() == etcd::WatchStop::Active) {
        auto step = stream.poll();
        sub.dispatch();
        if (step == etcd::WatchPoll::Disconnected) return 2;
        if (step == etcd::WatchPoll::Idle) std::this_thread::sleep_for(1ms);
    }
    sub.cancel();
    while (!sub.drained()) {
        stream.poll();
        sub.dispatch();
    }
    return sub.status() == etcd::WatchStop::Cancelled ? 0 : 3;
}
```

Pass the **snapshot** revision R. The library requests R + 1. Start another
subscription on the same stream by calling prefix again with its own snapshot.
Use a complete snapshot and the same cluster and key interval throughout.
The example stops on disconnect. A real application can call reconnect after
backoff on Disconnected, with an overall budget. Reconnect creates a new
generation. Existing subscriptions wait for any admitted work to settle before
resuming from their safe revision plus one. Old reactions cannot target a new
generation. A stream holds its own channel reference even after Client::close.

## Scheduling and limits

Serialize stream methods and destruction on one owner. Each poll consumes
at most one response and scans at most 256 subscriptions, including pending
cancellations. It can issue creates or cancels when the write buffer is free.
Idle requires a later poll. This first version trades a bounded scan and polling
latency for explicit scheduling. Measure both before choosing a polling interval.
Each attempt reserves one slot in the shared delivery queue for retirement.
A saturated queue rejects new attempts. Retiring off the gRPC callback thread
avoids dropping the last channel reference inside the final reaction.

Call dispatch from one consumer per subscription. It returns false if nothing
is queued and otherwise runs one handler on the calling thread. Separate
workers can dispatch different subscriptions. A blocking handler on the
polling thread delays the entire group. Transport reactions never call handlers.
Use a nonempty prefix, a positive snapshot revision and positive limits.
Invalid arguments and resource exhaustion can throw during setup.

The default admission limits are 1024 events and 1 MiB of serialized response
per subscription. These apply after gRPC decoding. They do not bound transport
buffers, caller-retained data or the cost of an unusually large allocation.
A single complete response is a batch and may span several revisions. The
client does not request fragmentation and rejects unexpected fragments.
A create header cannot advance the cursor. An ordered progress response
may do so when no earlier work is pending.

## Processing and shutdown

The implicit handler borrows the batch until return. A normal return
acknowledges it. An exception stops the watch with CallbackFailed.
With manual_prefix the callback receives a WatchBatch and a move-only
WatchTicket by value. Move both to a worker if needed. A successful ack()
consumes the ticket. Repeating it returns false. Dropping an unresolved
ticket reports DeliveryAbandoned. Never use one ticket concurrently.
An acknowledgement before a callback throws remains effective.

The one outstanding ticket retains its slot across disconnect and cancellation.
A single owner and a unique move-only ticket allow a direct atomic publication.
The owner observes it on a later poll. There is no per-ACK ready queue or
wakeup. Batch storage, handler construction and gRPC can still allocate.
No end-to-end lock-freedom or latency guarantee is implied.

Cancel requests are processed by poll. A reserved callback can still start.
Keep dispatching queued work and settle tickets until drained() is true.
Use a separate shutdown budget if a worker can stall. Retain borrowed objects
until quiescence. Destroying a stream closes admission without waiting for
transport cleanup. Destroying a subscription requests cancellation and
relinquishes the ability to dispatch a remaining batch.

| Status | Recovery |
| --- | --- |
| ResyncRequired | Build a fresh snapshot. Missing events may be unrecoverable. |
| SlowConsumer | Another response arrived with work outstanding. Settle the original batch, then explicitly resubscribe from safe_revision() if history permits. |
| TooLarge | Review event and byte limits before replay. |
| CallbackFailed or DeliveryAbandoned | Reconcile any partial application effects before deciding to replay. |
| Rejected or InvalidResponse | Inspect server configuration or protocol assumptions before retrying. |
| Cancelled | No automatic reopening. |

The first terminal reason wins. Active includes a pending create. A local
acknowledgement is neither durable nor a server request. Process recovery
requires an application checkpoint or a fresh snapshot.

## Verification

Run CTest with the watch_dst and watch_stream filters for deterministic
owner schedules and the controlled gRPC peer. Configure ETCD_TEST_BINARY
with an absolute path to etcd 3.5.16 to enable watch_member. It runs a
compacted cursor, an unresolved ticket with overflow and a healthy consumer
on one stream. The [P monitors](../verification/recovery/README.md) cover
a single logical subscription. They do not verify C++ atomics or multiplexing.
