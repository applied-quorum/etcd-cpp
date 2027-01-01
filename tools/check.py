"""Offline checks for references and backlog dependencies."""
import re
from pathlib import Path

root = Path(__file__).resolve().parents[1]
for doc in root.rglob("*.md"):
    for link in re.findall(r'\]\(([^)]+)\)', doc.read_text()):
        path = link.split('#')[0]
        if path and '://' not in path and not (doc.parent / path).exists():
            raise SystemExit(f"{doc}: missing {link}")
issue_prefix = "https://github.com/applied-quorum/etcd-cpp/issues/"
issue_ids = set()
tasks = {}
for row in (root / 'BACKLOG.md').read_text().splitlines():
    if re.match(r'^\| [A-Z]\d+', row):
        key, _, task, deps, _ = map(str.strip, row.strip('|').split('|'))
        if key in tasks:
            raise SystemExit(f"Duplicate {key}")
        issue = re.fullmatch(r'\[[^\]]+\]\(' + re.escape(issue_prefix) + r'([1-9]\d*)\)', task)
        if not issue or issue[1] in issue_ids:
            raise SystemExit(f"{key}: expected a unique issue under {issue_prefix}")
        issue_ids.add(issue[1])
        tasks[key] = set(re.findall(r'[A-Z]\d+', deps))
if not tasks:
    raise SystemExit("Missing backlog")
total = len(tasks)
while tasks:
    ready = {k for k, deps in tasks.items() if not deps}
    if not ready:
        raise SystemExit(f"Missing dependency or cycle: {tasks}")
    tasks = {k: deps - ready for k, deps in tasks.items() if k not in ready}
print(f"Local links and {total} backlog items checked.")
