# RFC 0004 — Conditional transactions

Proposed for [#12](https://github.com/the123saurav/etcd-cpp/issues/12).
Use a server-side transaction when a competing update between a read and a
write would violate an application invariant. A client-side read followed
by an unconditional write cannot protect that invariant.

## Example

```cpp
#include <etcd/client.hpp>
#include <chrono>

int main() {
    auto client = etcd::Client::insecure("127.0.0.1", 2379);
    auto request = etcd::Txn{}
        .when(etcd::version("demo/job") == 0)
        .then(etcd::put("demo/job", "pending"))
        .otherwise(etcd::get("demo/job"));
    auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    auto result = client.txn(request, etcd::TxnOptions{}.deadline(until));
    if (!result) {
        if (result.error().outcome() == etcd::Outcome::Unknown) return 2;
        return 1;
    }
    if (result.value().succeeded) return 0;
    const auto& read = std::get<etcd::GetResponse>(result.value().responses.at(0));
    return read.kv ? 0 : 3;
}
```

The example creates a key on a disposable member. Running it again reads
the existing key. The caller gets a successful Result for either branch.

## Contract

- Conditions are ANDed. Compare a single key's version, create_revision,
  mod_revision, lease or binary value with `==`, `!=`, `<` or `>`.
  Use version equal to zero to test absence. The server evaluates comparisons.
- Append exact-key gets and plain puts to either branch. The builder owns
  operands and can be reused. Submitting the same builder twice creates two
  independent invocations. Empty keys, no branch operations and duplicate
  writes within one branch are rejected before dispatch. A branch may be
  empty. Range operations, deletes, lease attachment and nesting are deferred.
- The response owns the transaction header, comparison outcome and an ordered
  vector of GetResponse or PutResponse variants. Each member uses the outer
  transaction header. A missing key is a successful read with an empty optional.
  Plain puts do not request the prior value.
- Use `client.async_txn(request, options, callback)` or omit options.
  Input storage can be released after submission. Keep the returned Operation
  for cancellation and drain. The [unary contract](0003-kv.md) applies.
- The engine submits one Txn RPC. Before dispatch, rejection has no effect.
  After dispatch, loss of a definitive reply yields outcome_unknown if either
  branch contains a put. Even a comparison failure can execute a write.
  Read-only failures retain their ordinary cause. Missing, mismatched or
  truncated branch results are treated as protocol errors. There is no
  automatic replay, inferred success or change to a previously delivered result.

## Verification and limits

The [P model](../../verification/cancellation/Certainty.p) chooses both
branch types and the comparison result. Its mutant ignores writes on
comparison failure and must exhibit false rollback. The KV simulator runs
1,440 transaction schedules alongside the 720 unary schedules. It exercises
the production risk classifier and terminal decision. The loopback service
also injects a mismatched response. The optional live member test checks
both branches, binary inputs, response order and atomic revisions. A proxy
forwards a write to real etcd, discards its successful response and counts
requests. The test checks the stored version and one invocation.

These tests cover the flat operation set. They do not establish arbitrary
cluster failover behavior. The feature adds a method to the private wire
adapter and leaves existing RPC signatures unchanged. Revert the builder
and adapter together if compatibility problems arise.
