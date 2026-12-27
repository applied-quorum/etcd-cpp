"""Offline checks for references and backlog dependencies."""
import re
from pathlib import Path

root = Path(__file__).resolve().parents[1]
for doc in root.rglob("*.md"):
    for link in re.findall(r'\]\(([^)]+)\)', doc.read_text()):
        path = link.split('#')[0]
        if path and '://' not in path and not (doc.parent / path).exists():
            raise SystemExit(f"{doc}: missing {link}")
tasks = {}
for row in (root / 'BACKLOG.md').read_text().splitlines():
    if re.match(r'^\| [A-Z]\d+', row):
        key, _, _, deps, _ = map(str.strip, row.strip('|').split('|'))
        if key in tasks:
            raise SystemExit(f"Duplicate {key}")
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
