# C++ client for etcd

An independent C++ client for etcd v3, under development. The installable
core supports blocking and asynchronous KV operations, transactions and
experimental multiplexed prefix watches over plaintext gRPC.
There is no supported release yet. Use disposable local endpoints only.

## Try the client core

Build the library with C++20. Applications can use C++17, C++20 or C++23.
Follow the [package guide](docs/package.md) for Linux and macOS dependencies,
installation and standalone CMake builds.

In your application’s CMake project, link the installed target after
defining your executable.

```cmake
find_package(etcdClient CONFIG REQUIRED)
target_link_libraries(example PRIVATE etcd::client)
```

```cpp
#include <etcd/client.hpp>

int main() {
    auto client = etcd::Client::insecure("127.0.0.1", 2379);
    auto write = client.put("demo/key", "hello");
    if (!write) return 1;
    auto read = client.get("demo/key");
    return read && read.value().kv && read.value().kv->value == "hello" ? 0 : 2;
}
```

Construction returns without waiting for the server. `is_open()` reports
whether the handle owns a channel. This example writes to a disposable local
member. A timeout after dispatch can leave a write's outcome unknown.
See the [KV guide](docs/rfcs/0003-kv.md) for deadlines, async callbacks and drain.

## Conditional writes

With the same client, create a key only if absent. On a comparison mismatch,
the server returns the current entry. Check the Result before reading the
branch flag. The [complete example](docs/rfcs/0004-transactions.md) handles both branches.

```cpp
auto request = etcd::Txn{}
    .when(etcd::version("demo/job") == 0)
    .then(etcd::put("demo/job", "pending"))
    .otherwise(etcd::get("demo/job"));
auto result = client.txn(request);
```

## What works today

| Area | Status |
| --- | --- |
| [Client package](docs/package.md) | Installed consumers tested on Linux and macOS. A loopback test exercises the private unary reactor. |
| [Results and errors](docs/rfcs/0002-results.md) | C++17 value and error handling. A lost write reply can carry an unknown outcome and the underlying cause. |
| [KV](docs/rfcs/0003-kv.md) | Get, prefix and range reads, and Put. No automatic write replay. |
| [Transactions](docs/rfcs/0004-transactions.md) | Conditional Get and Put branches. A lost reply can leave either branch’s writes uncertain. |
| [Prefix watches](docs/watches.md) | Application-driven stream, explicit reconnect, implicit or manual acknowledgement. One pending batch per subscription. |
| [Leases](https://github.com/applied-quorum/etcd-cpp/issues/14) | Public API planned. Simulation covers selected behaviors. |

The [deterministic simulator](verification/dst/README.md) can replay a
deadline race and compare revision, compaction and lease expiry histories
with a disposable etcd member. The KV schedule test exercises the same
deadline and certainty decisions used by the installed client.

The following example handles a simulated lost reply without contacting a server.

```cpp
#include <etcd/result.hpp>

int increment(int revision) { return revision + 1; }

int main() {
    etcd::Result<int> revision(etcd::Error::unknown(etcd::errc::deadline_exceeded));
    auto next = revision.transform(increment);
    if (next) return 1;
    auto error = next.error();
    return error.code() == etcd::errc::outcome_unknown &&
           error.cause() == etcd::errc::deadline_exceeded ? 0 : 1;
}
```

The [P recovery suite](verification/recovery/README.md) checks watch
acknowledgement, reconnect, cancellation, drain and lease generations.
It includes deliberately broken controls and a live snapshot handoff test.

## Try the watch model

A service reads a prefix at revision 41. Before its watch starts, another
writer deletes a key at revision 42. A watch that starts at the current
revision can leave the deleted key in the service's cache indefinitely.

With Python 3 and a C++17 compiler, run these commands from the repository root.

```sh
python3 tools/check.py
mkdir -p build
c++ -std=c++17 tests/watch_replay.cpp -o build/watch
./build/watch
```

The model compares a stale cache with a replay that applies both changes
from revision 42. It also checks that a compacted cursor signals a new
snapshot. It runs offline. See the [live handoff and revoke observations](MOTIVATION.md)
for the corresponding protocol checks and their limits.

## Analyze a disconnected interval

The [C++17 watch gap helper](docs/watch-gap.md) compares two snapshots of a
single key. It reports possible mutation counts, uninterrupted presence and
whether the event sequence for that key is uniquely determined. The helper
runs offline and never delivers inferred events.

The experimental [guarded Put analyzer](docs/guarded-put.md) checks whether
a conditional write across multiple keys could fit a single revision. It
works from complete checkpoints after compaction. It cannot identify the
writer and never retries a request.

## Where to start

- [Experiments](MOTIVATION.md) and [roadmap with issue links](BACKLOG.md)
- [Design](docs/DESIGN.md), [cancellation RFC](docs/rfcs/0001-cancellation.md) and [transport decision](docs/adr/0001-transport.md)
- [Community channels and launch checklist](COMMUNITY.md)
- [Contributing](CONTRIBUTING.md), [maintainers](MAINTAINERS.md), [conduct](CODE_OF_CONDUCT.md) and [security](SECURITY.md)

## Licensing

Original source code, scripts, build configuration and code examples use
[Apache-2.0](LICENSE). Original documentation prose and diagrams use
[CC BY 4.0](LICENSE-docs). Third-party material, including the Contributor
Covenant, retains its own terms. For documentation attribution, identify the
contributors, link to the source revision and license, and note changes.
