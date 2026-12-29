"""Run the C++ KV contract against a new local etcd 3.5.16 instance."""
import subprocess
import sys
from urllib.parse import urlsplit

from compare import member

with member(sys.argv[2]) as url:
    subprocess.run([sys.argv[1], str(urlsplit(url).port)], check=True, timeout=30)
