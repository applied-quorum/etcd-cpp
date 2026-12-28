# C++ client for etcd

A C++ service reads a prefix at revision 41. Before its watch starts, another
writer deletes a key at revision 42. A watch that starts at the current
revision can leave the deleted key in the service's cache indefinitely.

This independent project explores a native etcd v3 client that resumes at the
next revision, detects when history has been compacted and lets callers bound
shutdown time. The first decision is whether changes to an existing client
can meet these goals.

**Status** — Design and experiments. There is no installable SDK or supported
release. This project is independent of the etcd maintainers.

## Try the watch model

With Python 3 and a C++17 compiler, run these commands from the repository root.

```sh
python3 tools/check.py
mkdir -p build
c++ -std=c++17 tests/watch_replay.cpp -o build/watch
./build/watch
```

The model compares a stale cache with a replay that applies both changes
from revision 42. It also checks that a compacted cursor signals a new
snapshot. It runs offline. Real cluster experiments are tracked separately.

## Analyze a disconnected interval

The [C++17 watch gap helper](docs/watch-gap.md) compares two snapshots of a
single key. It reports possible mutation counts, uninterrupted presence and
whether the event sequence for that key is uniquely determined. The helper
runs offline and never delivers inferred events.

## Where to start

- [Experiments](MOTIVATION.md) and [roadmap with issue links](BACKLOG.md)
- [Design](docs/DESIGN.md), [cancellation RFC](docs/rfcs/0001-cancellation.md) and [transport decision](docs/adr/0001-transport.md)
- [Contributing](CONTRIBUTING.md), [maintainers](MAINTAINERS.md), [conduct](CODE_OF_CONDUCT.md) and [security](SECURITY.md)

## Licensing

Original source code, scripts, build configuration and code examples use
[Apache-2.0](LICENSE). Original documentation prose and diagrams use
[CC BY 4.0](LICENSE-docs). Third-party material, including the Contributor
Covenant, retains its own terms. For documentation attribution, identify the
contributors, link to the source revision and license, and note changes.
