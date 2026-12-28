"""Compare a bounded sequential workload with a fresh loopback etcd member."""
import argparse
import base64
import contextlib
import json
import random
import socket
import subprocess
import tempfile
import time
import urllib.error
import urllib.request


def encode(s):
    return base64.b64encode(s.encode()).decode()


def decode(s):
    return base64.b64decode(s).decode()


RANGE = {"key": encode("a"), "range_end": encode("z")}
VERSION = "3.5.16"


def endpoint():
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return f"http://127.0.0.1:{sock.getsockname()[1]}"


@contextlib.contextmanager
def member(binary):
    client, peer = endpoint(), endpoint()
    while peer == client:
        peer = endpoint()
    with tempfile.TemporaryDirectory() as data:
        args = [binary, "--data-dir", data, "--listen-client-urls", client,
                "--advertise-client-urls", client, "--listen-peer-urls", peer,
                "--initial-advertise-peer-urls", peer, "--initial-cluster", "default=" + peer,
                "--logger", "zap", "--log-level", "error"]
        with subprocess.Popen(args) as proc:
            try:
                for _ in range(100):
                    if proc.poll() is not None:
                        raise RuntimeError("member exited")
                    try:
                        with urllib.request.urlopen(client + "/version", timeout=1) as reply:
                            if json.load(reply)["etcdserver"] != VERSION:
                                raise RuntimeError("unexpected etcd version")
                        break
                    except (urllib.error.URLError, TimeoutError):
                        time.sleep(0.1)
                else:
                    raise RuntimeError("member startup timed out")
                yield client
            finally:
                proc.terminate()
                try:
                    proc.wait(5)
                except subprocess.TimeoutExpired:
                    proc.kill()


class Real:
    def __init__(self, url):
        self.url = url
        self.offset = int(self.post("kv/range", RANGE)["header"]["revision"]) - 1
        self.head = 1

    def request(self, method, body):
        return urllib.request.urlopen(self.url + "/v3/" + method,
                                      json.dumps(body).encode(), timeout=5)

    def post(self, method, body):
        with self.request(method, body) as stream:
            return json.load(stream)

    def revision(self, n):
        return int(n) - self.offset

    def watch(self, start):
        body = {"create_request": dict(RANGE, start_revision=str(start + self.offset))}
        events = []
        r = 0
        with self.request("watch", body) as stream:
            for line in stream:
                response = json.loads(line)["result"]
                if response.get("compact_revision"):
                    return "compacted"
                for event in response.get("events", []):
                    kv = event["kv"]
                    r = self.revision(kv["mod_revision"])
                    val = "-" if event.get("type") == "DELETE" else decode(kv["value"])
                    events.append(f"{r}/{decode(kv['key'])}/{val}")
                # Each watch workload ends with a known single-key mutation.
                if events and r == self.head:
                    return " ".join([str(self.head)] + events)
        raise RuntimeError("watch ended early")

    def run(self, command):
        op, *args = command.split()
        details = []
        if op == "put":
            result = self.post("kv/put", dict(key=encode(args[0]), value=encode(args[1])))
        elif op == "del":
            result = self.post("kv/deleterange", {"key": encode(args[0])})
        elif op == "txn":
            compare = dict(key=encode("a"), target="VERSION", result="EQUAL", version=args[0])
            writes = [{"request_put": dict(key=encode(k), value=encode(v))}
                      for k, v in [("a", "X"), ("b", "Y")]]
            result = self.post("kv/txn", dict(compare=[compare], success=writes))
            details.append(str(int(result.get("succeeded", False))))
        elif op == "get":
            rev = int(args[0])
            try:
                result = self.post("kv/range", dict(RANGE, revision=str(rev + self.offset if rev else 0)))
            except urllib.error.HTTPError as error:
                if b"required revision has been compacted" in error.read():
                    return "compacted"
                raise
            for kv in result.get("kvs", []):
                details.append("/".join([decode(kv["key"]), decode(kv["value"]),
                                         str(self.revision(kv["create_revision"])),
                                         str(self.revision(kv["mod_revision"])), kv["version"]]))
        elif op == "compact":
            result = self.post("kv/compaction", dict(revision=str(int(args[0]) + self.offset),
                                                     physical=True))
        elif op == "watch":
            return self.watch(int(args[0]))
        elif op == "lease":
            self.granted_at = time.monotonic()
            lease = self.post("lease/grant", {"TTL": "2"})
            self.ttl = int(lease["TTL"])
            result = self.post("kv/put", dict(key=encode("l"), value=encode("live"), lease=lease["ID"]))
        elif op == "expire":
            until = time.monotonic() + 15
            while True:
                result = self.post("kv/range", {"key": encode("l")})
                if not result.get("kvs"):
                    if time.monotonic() < self.granted_at + self.ttl:
                        raise RuntimeError("lease key disappeared before granted TTL")
                    break
                if time.monotonic() >= until:
                    raise TimeoutError("lease key still present")
                time.sleep(0.1)
        else:
            raise ValueError(command)
        self.head = self.revision(result["header"]["revision"])
        return " ".join([str(self.head)] + details)


def compare(options, commands):
    model = subprocess.run([options.model], input="\n".join(commands) + "\n",
                           text=True, stdout=subprocess.PIPE, timeout=15, check=True).stdout.splitlines()
    if len(model) != len(commands):
        raise RuntimeError("incomplete model history")
    actual = []
    with member(options.etcd) as url:
        real = Real(url)
        for command, expected in zip(commands, model):
            actual.append(real.run(command))
            if actual[-1] != expected:
                return dict(commands=commands, model=model, actual=actual,
                            failed=command, version=VERSION, seed=options.seed)
    return None


def workload(seed, count):
    rng = random.Random(seed)
    commands = []
    for i in range(count):
        key = rng.choice("abcd")
        commands.extend([rng.choice([f"put {key} v{i}", f"del {key}",
                                     f"txn {rng.randrange(4)}"]), "get 0"])
    return commands


def reduce_failure(options, failure):
    # The fixed history has absolute revision dependencies. Preserve its
    # prefix. Random workloads use only current reads and independent writes.
    prefix = failure["commands"][:len(failure["actual"])]
    if any(cmd.startswith(("watch ", "compact ", "lease")) for cmd in failure["commands"]):
        return prefix
    attempts = 32  # Each candidate needs a fresh member.
    width = len(prefix) // 2
    while width:
        i = 0
        while i + width < len(prefix):
            if not attempts:
                return prefix
            attempts -= 1
            candidate = prefix[:i] + prefix[i + width:]
            result = compare(options, candidate)
            if result and result["failed"] == failure["failed"] and len(result["actual"]) == len(candidate):
                prefix = candidate
            else:
                i += width
        width //= 2
    return prefix


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("model")
    parser.add_argument("etcd")
    parser.add_argument("--seed", type=int, default=10)
    parser.add_argument("--count", type=int, default=32)
    options = parser.parse_args()
    fixed = ["put a old", "put c base", "txn 1", "txn 1", "get 4", "del b", "put d marker",
             "watch 2", "compact 4", "get 3", "get 4", "watch 3", "watch 4",
             "lease", "get 0", "expire", "get 0", "watch 7",
             "compact 5", "watch 5", "get 5"]
    for commands in [fixed, workload(options.seed, options.count)]:
        failure = compare(options, commands)
        if failure:
            print(json.dumps(failure), flush=True)
            print("Reduced workload", json.dumps(reduce_failure(options, failure)))
            raise SystemExit(1)
        print(f"etcd {VERSION}, seed {options.seed}, {len(commands)} observations matched")
