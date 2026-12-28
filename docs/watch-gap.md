# What survives a watch gap?

The C++17 helper in [watch_gap.hpp](../include/etcd/watch_gap.hpp) compares
two complete observations of one named key. It performs no I/O, queues no
events and allocates no storage on the heap. It can be used independently of
a live watch. It never advances a watch cursor.

## Example

A key is absent at revisions 100 and 102. The two intervening revisions
could involve unrelated keys, or this key could have been created and deleted.
Exactly one mutation would have left it present.

```cpp
#include <etcd/watch_gap.hpp>

int main() {
    const etcd::KeyCheckpoint before{1, "config", 100, std::nullopt};
    const etcd::KeyCheckpoint after{1, "config", 102, std::nullopt};
    auto gap = etcd::analyze_watch_gap(before, after);
    if (!gap) return 1;
    return gap->mutations.contains(0) && !gap->mutations.contains(1)
           && gap->mutations.contains(2) ? 0 : 2;
}
```

The first field is a caller-assigned, nonzero history epoch. Use the same
epoch only after establishing that both observations belong to the same
uninterrupted store history. Invalidate it after restore. A revision number
alone cannot establish this. Pass the revision actually read or fully applied,
even when the key was last modified much earlier. A missing entry must mean
confirmed absence. Never pass a partial range, filtered stream or failed read.
For a present key supply creation revision, modification revision, version
and full value bytes in that order. Keep input views alive through the call.

## Reading the result

An empty result rejects inconsistent metadata or mismatched inputs. Valid
inputs are a precondition. The helper cannot detect a caller reusing the
wrong history epoch or omitting data.

- A counter may use the minimum when `mutations.exact()` is true. Count
  successful puts (including identical bytes) and deletes of an existing key.
  Use `contains()` for membership because one interior count may be impossible.
- `continuously_present` means the key was present at both cuts and never
  deleted between them. Its value and lease may have changed.
- `unique_events` means all compatible histories agree on the sequence of
  revision, put/delete kind and new value for this key. It says nothing
  about raw response boundaries, previous values, lease metadata, other
  keys or external effects. Do not turn it into synthetic watch callbacks.

For example, version 4 to 7 with the same creation revision proves three
puts and uninterrupted presence. Even equal endpoint values leave the
intermediate bytes unknown. A strict event consumer still needs replay
or an explicit resync. For a prefix, keys absent at both endpoints may
have existed briefly. The union of endpoint keys cannot establish completeness.

## Why the counts are exact

Assume [etcd's revision rules](https://etcd.io/docs/v3.6/learning/api/),
at most one mutation per key per revision, unrestricted byte values and
arbitrary writes elsewhere. Analyze the interval after the old cut through
the new cut, inclusive of the new cut.

1. In one surviving generation, the version difference counts puts. Zero
   means no events. One identifies the final put at its modification revision.
   Two or more leave an earlier payload unconstrained.
2. Otherwise, a surviving new generation contributes exactly its version in
   puts. Subtract it from the problem by ending the earlier interval just
   before its creation. If the key ends absent, use the entire interval.
3. The earlier interval must end absent. Starting present requires one delete
   and permits any number of preceding puts that fit. Starting absent permits
   zero events or a create, optional puts and a delete. Unused revisions
   can always be filled with unrelated writes. Thus the only possible hole
   is one event above the minimum in the second case.
4. If the count is unique, the earlier interval is empty of key events or
   has just one available slot for a mandatory delete. The final generation
   then gives a unique projected sequence exactly when it has at most one put.

The summary uses constant space independent of revision distance. Comparing
input keys and checking unchanged bytes can take linear time in their length.
The [bounded oracle](../tests/watch_gap.cpp) independently enumerates 95,928
histories of one to eight revisions with two possible values. It checks every
feasible count, presence and uniqueness across 1,064 observation classes.

Run the oracle without a cluster from the repository root.

```sh
mkdir -p build
c++ -std=c++17 -Iinclude tests/watch_gap.cpp -o build/watch_gap
./build/watch_gap
```
