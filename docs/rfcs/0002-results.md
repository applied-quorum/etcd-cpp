# RFC 0002 — Owning results and mutation certainty

Proposed for [#12](https://github.com/the123saurav/etcd-cpp/issues/12).
Review with the maintainers before adopting this API in RPCs.

## Why two error codes?

A timeout before dispatch and a lost reply after commit can have the same
transport cause. A caller needs to know which recovery actions are safe.
A timeout alone cannot establish rollback.

| Observation | Construction | Outcome |
| --- | --- | --- |
| Invalid input or deadline before dispatch | `Error::no_effect(reason)` | `NoEffect` |
| Read fails | `Error::no_effect(reason)` | `NoEffect` |
| Mutating request may have reached the server, no definitive answer | `Error::unknown(cause)` | `Unknown` |

`code()` compares with `etcd::errc`. For unknown writes it is
`errc::outcome_unknown` and `cause()` retains the underlying error code.
For definite failures the two codes match. Outcome is derived from the
primary code. An unknown result never authorizes a fresh write. The
operation owner must classify the failure when it chooses the terminal
result. This API alone cannot inspect transport history or prevent retries.

## Contract

Include `<etcd/result.hpp>` and link `etcd::client`. Explicitly construct
`Result<T>` from a value or an Error. The wrapper stores one alternative
inline. Payloads may allocate. Move or copy construct as the payload allows.
Assignment is disabled to prevent a failed replacement from leaving a
valueless variant. A successful missing key belongs inside a response.

- Check `has_value()` or use a contextual bool. `value()` borrows from an
  lvalue and permits moving from an rvalue. `error()` returns a copy.
  Wrong-alternative access throws `std::logic_error`.
- `value_or` returns a value and discards any error. Avoid it for mutation
  recovery where certainty matters.
- `transform` maps a success to an owned object. `and_then` requires a
  callable returning another Result. Both skip the callable on failure,
  preserve the error and propagate callable exceptions. Use an rvalue
  result to consume a move-only value. Void, reference and Error payloads
  are outside this proposal.

The C++17 interface stays the same in C++20 and C++23. Selecting
`std::expected` by language mode would change public types. Keep diagnostic
formatting and access violations out of the template hot path. Compare
optimized value access with the equivalent variant before adding hints.
No stable binary layout is promised.

## Verification and rollout

The installed consumer runs under all three standards. The P model races
dispatch with cancellation or timeout and allows a late commit. Its negative
control commits a write, loses the reply and incorrectly reports no effect.
These checks cover a single attempt. Verify the transport mapping with
deterministic lost-reply tests before enabling mutation RPCs. No RPC or
retry policy changes here. Reverting this addition leaves Client unchanged.
Revisit assignment and void continuations if consumers need them.
