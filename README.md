# etcd-cpp

Independent design proposal. No runnable SDK, official affiliation or published support claims yet.

- [Design and roadmap](docs/DESIGN.md)
- [Initial backlog](BACKLOG.md) and [experiment plan](MOTIVATION.md)
- [RFC 0001 — cancellation](docs/rfcs/0001-cancellation.md)
- [ADR 0001 — transport boundary](docs/adr/0001-transport.md)
- [Review process](CONTRIBUTING.md) and [community launch](COMMUNITY.md)

Start with E01 and E02. Record upstream versions before testing. Update the backlog through review until GitHub Issues are live. Then retain issue links here and use the board for status.

## Development

Branch from `master` for one backlog item, for example
`git switch -c experiment/E03-watch-resources`. Run `python3 tools/check.py`
from the repository root to check local Markdown links and backlog dependencies.
Open a pull request with the workload, versions, observed behavior and limitations.
The same checks run on pushes and pull requests.

Keep reproducible drivers under `experiments/` and regression tests under
`tests/`. When the API is ready, put public headers under `include/` and
implementation files under `src/`. Keep generated files under `build/`.
