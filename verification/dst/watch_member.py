"""Exercise a compacted cursor and live siblings on one C++ watch stream."""
import subprocess
import sys
from urllib.parse import urlsplit

from compare import Real, member

with member(sys.argv[2]) as url:
    server = Real(url)
    for value in ("a", "b", "c"):
        server.run("put seed " + value)
    server.post("kv/compaction", {"revision": "4", "physical": True})
    subprocess.run([sys.argv[1], str(urlsplit(url).port)], check=True, timeout=30)
