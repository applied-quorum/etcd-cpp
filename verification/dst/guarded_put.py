"""Compare the offline C++ helper with two-key cuts from disposable etcd."""
import subprocess
import sys

from compare import Real, encode, decode, member


def cut(server):
    response = server.post("kv/range", {"key": encode("a"), "range_end": encode("c")})
    rows = response["kvs"]
    assert [decode(row["key"]) for row in rows] == ["a", "b"]
    return int(response["header"]["revision"]), rows


def batch(server, keys, value, guards=()):
    ops = [{"request_put": {"key": encode(k), "value": encode(value)}} for k in keys]
    return server.post("kv/txn", {"compare": list(guards), "success": ops})


def run(server, binary, case):
    batch(server, "ab", "0")
    base, before = cut(server)
    guards = [{"target": "MOD", "result": "EQUAL", "key": r["key"],
               "mod_revision": r["mod_revision"]} for r in before]
    if case == "excluded":
        for key in "bbab":
            batch(server, key, "1")
    elif case == "guarded":
        assert batch(server, "ab", "1", guards)["succeeded"]
    elif case == "rival":
        batch(server, "ab", "1")
    elif case == "open":
        batch(server, "z", "1")
    else:
        raise ValueError(case)
    if case in ("guarded", "rival"):
        batch(server, "b", "0")
        batch(server, "b", "1")
    # Advance an unrelated key so even the open case loses its old snapshot.
    high, _ = cut(server)
    batch(server, "z", "0")
    server.post("kv/compaction", {"revision": str(high), "physical": True})
    end, after = cut(server)
    fields = [base, end]
    for old, new in zip(before, after):
        for row in (old, new):
            fields.extend([row["create_revision"], row["mod_revision"], row["version"],
                           decode(row["value"])])
    actual = subprocess.check_output([binary, "--cuts"], text=True,
                                     input=" ".join(map(str, fields)), timeout=10).strip()
    expected = {"excluded": "excluded", "guarded": "possible", "rival": "possible",
                "open": "open"}[case]
    if actual != expected:
        raise AssertionError((case, actual, expected))
    print(case, actual)


if __name__ == "__main__":
    with member(sys.argv[2]) as url:
        store = Real(url)
        for scenario in ("open", "excluded", "guarded", "rival"):
            run(store, sys.argv[1], scenario)
