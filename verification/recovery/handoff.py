"""Reproduce the snapshot/watch handoff on a fresh loopback etcd 3.5.16."""
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "dst"))
from compare import RANGE, Real, decode, member


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def watch(server, start=None):
    create = dict(RANGE)
    if start is not None:
        create["start_revision"] = str(start)
    events = []
    with server.request("watch", {"create_request": create}) as stream:
        for line in stream:
            response = json.loads(line)["result"]
            if response.get("compact_revision"):
                return "compacted"
            if response.get("created") and start is None:
                # Only write after the control watch is active. No sleep or timer race.
                server.run("put marker done")
            for event in response.get("events", []):
                key = decode(event["kv"]["key"])
                events.append((event.get("type", "PUT"), key,
                               int(event["kv"]["mod_revision"])))
                if key == "marker":
                    return events
    raise RuntimeError("watch ended before marker")


def run(server):
    server.run("put a old")
    snapshot = server.post("kv/range", RANGE)
    base = int(snapshot["header"]["revision"])
    require([decode(row["key"]) for row in snapshot["kvs"]] == ["a"], "missing seed")
    server.run("del a")
    control = watch(server)
    replay = watch(server, base + 1)
    require(control == [("PUT", "marker", base + 2)], control)
    require(replay == [("DELETE", "a", base + 1)] + control, replay)
    server.post("kv/compaction", {"revision": str(base + 2), "physical": True})
    require(watch(server, base + 1) == "compacted", "expected compacted cursor")
    fresh = server.post("kv/range", RANGE)
    require([decode(row["key"]) for row in fresh["kvs"]] == ["marker"], fresh)
    print("snapshot", base, "from now", control, "from R+1", replay,
          "compacted, fresh read contains marker only")


if __name__ == "__main__":
    with member(sys.argv[1]) as endpoint:
        run(Real(endpoint))
