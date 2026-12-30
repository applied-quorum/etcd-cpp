# Can two checkpoints rule out a conditional write?

Suppose the response to a conditional write was lost. Key A changed once,
at revision 105. Key B changed three times, last at 106. Both now have the
intended value. If the request guarded both original modification revisions,
its batch would have been the first change to each key. A requires revision
105. B needs room for two later changes and therefore requires revision 104
or earlier. No single atomic batch can satisfy both observations.

## Example

```cpp
#include <etcd/experimental/guarded_put.hpp>

int main() {
    using namespace etcd;
    using namespace etcd::experimental;
    GuardedPut rows[] = {
        {{1, "a", 100, GapValue{90, 90, 1, "old"}},
         {1, "a", 106, GapValue{90, 105, 2, "new"}}, 90, "new"},
        {{1, "b", 100, GapValue{95, 95, 1, "old"}},
         {1, "b", 106, GapValue{95, 106, 4, "new"}}, 95, "new"}
    };
    auto result = analyze_guarded_put(rows, 2);
    return result && result->verdict == PutVerdict::Excluded ? 0 : 1;
}
```

## Caller obligations

Pass the complete, strictly byte-sorted key set. Every row represents one
equality compare against that key's original positive modification revision
and one plain Put of the intended bytes. All compares are ANDed. The
alternate branch must have no writes. Exclude additional guards, leases,
deletions, restores, nested transactions and retries. The request is issued
after the before-cut. Both cuts must be complete consistent snapshots from
the same uninterrupted history, with a linearizable recovery read. Use a
nonzero caller-assigned history epoch. A matching cluster ID alone does not
establish continuity. These conditions cannot all be checked by the helper.

The helper borrows key and value bytes for the call. It performs no I/O,
allocates no storage and retains only numeric indices and revisions. Analysis
takes one pass plus byte comparisons. It does not change any RPC outcome.

| Result | Meaning |
| --- | --- |
| Empty optional | Unsupported or inconsistent evidence. Includes a missing key, a different creation revision, mixed cuts, mismatched guards and impossible version deltas. |
| GuardOpen | Nothing changed. An outstanding request could still write. |
| Excluded | The guarded branch could not have written, and at least one original guard can never match again in this history. The alternate branch may have run. |
| PossibleUnattributed | The inclusive revision window fits the write. Another caller could have produced exactly the same changes. |

An exclusion reports a zero-based row index for a wrong value or unchanged
key. For disjoint bounds the first index supplied the lower bound and the
second supplied the upper bound. Checkpoints are validated before returning
an exclusion. No result authorizes a fresh mutation.

## Why the window works

The [etcd transaction contract](https://etcd.io/docs/v3.6/learning/api/)
gives the batch one revision. The [watch gap helper](watch-gap.md) validates
each checkpoint pair. For an unchanged generation let d be the increase in
version, m the last modification revision and B the before snapshot revision.

- Zero changes preclude past application.
- One change requires the intended value and exactly revision m.
- More changes allow B + 1 through m − d + 1. Each later overwrite needs
  its own revision.

Intersect the windows. Under unrestricted competing plain puts, a common
revision yields a witness. Put all intended values there. Schedule each
key's remaining writes at consecutive revisions ending at m, combining
writes to distinct keys when needed. Unrelated writes fill unused revisions.
This construction assumes enough capacity for those transactions. Replacing
the target with an identical competing write preserves every observation.

## Checks

Run the guarded_put CTest and the P suite via
`bash verification/cancellation/check.sh`. The C++ oracle enumerates two
keys over six revisions and three keys over four, with two values. It checks
every feasible revision against the interval, including gaps. P samples
two-key histories and checks that an actual write is never excluded.

For the live test, configure with `-DETCD_TEST_BINARY=/path/to/etcd` using
etcd 3.5.16 and Python 3. Run `ctest --test-dir build -R guarded_member`.
It starts a fresh loopback member, compacts intermediate history and checks
open, excluded, actual and competing writes. These bounded tests do not
verify caller-supplied history or coverage of the original transaction.
