# etcd-cpp

[![Client package](https://github.com/applied-quorum/etcd-cpp/actions/workflows/package.yml/badge.svg?branch=master)](https://github.com/applied-quorum/etcd-cpp/actions/workflows/package.yml)
[![Repository checks](https://github.com/applied-quorum/etcd-cpp/actions/workflows/check.yml/badge.svg?branch=master)](https://github.com/applied-quorum/etcd-cpp/actions/workflows/check.yml)
[![Simulated and real etcd](https://github.com/applied-quorum/etcd-cpp/actions/workflows/differential.yml/badge.svg?branch=master)](https://github.com/applied-quorum/etcd-cpp/actions/workflows/differential.yml)

**etcd-cpp** is an independent C++ client for etcd v3. It provides blocking and asynchronous key-value operations, conditional transactions and multiplexed prefix watches. Applications can use C++17, C++20 or C++23. Building the library requires C++20.

> **Experimental.** The client uses plaintext gRPC. Use a disposable local etcd instance only. There is no supported release yet, and the API may change.

[Installation](docs/package.md) · [Watch guide](docs/watches.md) · [Design](docs/DESIGN.md) · [Roadmap](BACKLOG.md) · [Contributing](CONTRIBUTING.md)

## Write and read a key

Install the [build dependencies](docs/package.md) first. On Debian 12 with the pinned dependencies, run the following from the repository root. For macOS, see the package guide for the system dependency option.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$PWD/build/prefix"
```

Start a disposable etcd member on `127.0.0.1:2379`. Save the following as `main.cpp` in a separate directory. It overwrites `demo/key` and exits with status zero if the read returns `hello`.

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

Create a `CMakeLists.txt` alongside it.

```cmake
cmake_minimum_required(VERSION 3.22)
project(example LANGUAGES CXX)
find_package(etcdClient CONFIG REQUIRED)
add_executable(example main.cpp)
target_compile_features(example PRIVATE cxx_std_17)
target_link_libraries(example PRIVATE etcd::client)
```

Configure the example with the absolute path to the installation prefix.

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=/absolute/path/to/etcd-cpp/build/prefix
cmake --build build
./build/example
```

## Failure semantics

A client can own a channel before the server is reachable. `is_open()` reports channel ownership. If a write times out after dispatch, etcd may already have committed it. Check for [`outcome_unknown`](docs/rfcs/0002-results.md) before deciding how to recover. The client never automatically replays writes.

### Conditional writes

With the same client, create a key only if absent. On a comparison mismatch,
the server returns the current entry. Check the `Result` before reading the
branch flag. The [complete example](docs/rfcs/0004-transactions.md) handles both branches.

```cpp
auto request = etcd::Txn{}
    .when(etcd::version("demo/job") == 0)
    .then(etcd::put("demo/job", "pending"))
    .otherwise(etcd::get("demo/job"));
auto result = client.txn(request);
```

## API coverage

| Area | Status |
| --- | --- |
| [Client package](docs/package.md) | Installed consumers tested on Linux and macOS. A loopback test exercises the private unary reactor. |
| [Results and errors](docs/rfcs/0002-results.md) | C++17 value and error handling. A lost write reply can carry an unknown outcome and the underlying cause. |
| [KV](docs/rfcs/0003-kv.md) | Get, prefix and range reads, and Put. No automatic write replay. |
| [Transactions](docs/rfcs/0004-transactions.md) | Conditional Get and Put branches. A lost reply can leave either branch’s writes uncertain. |
| [Prefix watches](docs/watches.md) | Application-driven stream, explicit reconnect, implicit or manual acknowledgement. One pending batch per subscription. |
| [Leases](https://github.com/applied-quorum/etcd-cpp/issues/14) | [Local lease state](src/lease_state.hpp) and [pause and stale reply tests](verification/dst/lease.cpp). Public API and transport planned. |

TLS, authentication and endpoint failover are [planned](https://github.com/applied-quorum/etcd-cpp/issues/15). For callback lifetimes and shutdown behavior, see the [cancellation contract](docs/rfcs/0001-cancellation.md).

## Verification

| Method | What it checks |
| --- | --- |
| [P models](verification/cancellation) and [recovery scenarios](verification/recovery/README.md) | Bounded schedules for cancellation, write uncertainty, watch acknowledgement, reconnect and lease generations. |
| [Trace checker](tests/trace.hpp) and [fixtures](tests/trace_contract.cpp) | Test-only C++17 checks for local lease renewals and terminal delivery. Incomplete observations are invalid evidence. |
| [Deterministic simulation](verification/dst/README.md) | Replayable deadlines and delivery schedules. Differential tests compare selected histories with a disposable etcd member. |
| [Package tests and Z3 models](docs/package.md) | Installed consumers, loopback transport behavior and abstract ownership and notification invariants. |

These checks cover specific models and executions. They do not establish correctness for every C++ thread interleaving. [Trace conformance and a Lean cursor lemma](https://github.com/applied-quorum/etcd-cpp/issues/16) remain open. The [verification roadmap](BACKLOG.md#verification-sequence) describes the planned shared test infrastructure.

### Check lease and cancellation traces

```sh
mkdir -p build
c++ -std=c++17 tests/trace_contract.cpp -o build/trace_contract
./build/trace_contract
```

The test observes the C++ lease owner and checks synthetic cancellation
histories. For example, a renewal dispatched at tick 10 with a previous
cutoff of 10 must be rejected. Accepting it fails the renewal rule.
Omitting the decision makes the evidence invalid, even if the capture
includes an end record.

Version 1 uses in-memory records. Each source owns its operation IDs,
monotonic clock and sequence numbers. A decision links to a reply, which
links to its send and grant. The checker reports the rule, source and
relevant sequence numbers. It does not compare clocks across sources,
infer server expiry or verify transport delivery.

### Replay a simulated failure

From a configured test build, run the same [scenario checks](tests/scenario_test.cmake)
as CI. The C++20 test executable uses the virtual scheduler, simulated member
and client decision code. It needs no running etcd service.

```sh
cmake --build build --target scenario_dst
ctest --test-dir build -R '^scenario_dst$' --output-on-failure --no-tests=error
build/tests/scenario_dst --record paused-owner 1 build/lease.manifest
build/tests/scenario_dst --replay build/lease.manifest
```

In `paused-owner` the member renews at 3 ms but the owner processes the reply
at 12 ms, after its 10 ms cutoff. In `cancel-race` both cancellation and
completion are ready at 5 ms. The `double-delivery` negative control injects
an extra callback only when cancellation wins. Seed 1 reproduces the
`call.single_terminal` violation. Seed 2 exercises the opposite order.

```sh
# Both commands intentionally exit 1.
build/tests/scenario_dst --record double-delivery 1 build/failure.manifest
build/tests/scenario_dst --replay build/failure.manifest
```

Replay consumes the saved choices and checks build identity, configuration,
eligible events, observations and the final trace verdict. Exit codes are
0 for pass, 1 for a rule violation, 2 for invalid evidence or replay mismatch
and 3 for a required capability the adapter lacks. For example, `live-pause`
requires process control and cannot pass in simulation. These scenarios
exercise serialized decisions, without scheduling real threads or gRPC.

### Reproduce a watch handoff race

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

## Offline recovery tools

The [C++17 watch gap helper](docs/watch-gap.md) compares two snapshots of a
single key. It reports possible mutation counts, uninterrupted presence and
whether the event sequence for that key is uniquely determined. The helper
runs offline and never delivers inferred events.

The experimental [guarded Put analyzer](docs/guarded-put.md) checks whether
a conditional write across multiple keys could fit a single revision. It
works from complete checkpoints after compaction. It cannot identify the
writer and never retries a request.

## Project resources

- [Experiments](MOTIVATION.md) and [roadmap with issue links](BACKLOG.md)
- [Design](docs/DESIGN.md), [cancellation RFC](docs/rfcs/0001-cancellation.md) and [transport decision](docs/adr/0001-transport.md)
- [Community and reporting channels](COMMUNITY.md)
- [Contributing](CONTRIBUTING.md), [maintainers](MAINTAINERS.md), [conduct](CODE_OF_CONDUCT.md) and [security](SECURITY.md)

## Licensing

Original source code, scripts, build configuration and code examples use
[Apache-2.0](LICENSE). Original documentation prose and diagrams use
[CC BY 4.0](LICENSE-docs). Third-party material, including the Contributor
Covenant, retains its own terms. For documentation attribution, identify the
contributors, link to the source revision and license, and note changes.
