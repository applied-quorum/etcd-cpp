# Contributing

Choose a [backlog item](BACKLOG.md) and discuss the intended outcome in its
issue. Branch from `master` and open a focused pull request. Run the
[local checks](README.md) and document the workload and limits of your tests.
Keep build output in `build/`. Use synthetic data and remove secrets from logs.

## Local checks

Run the documentation and backlog checks from the repository root. The watch replay requires a C++17 compiler and runs offline.

```sh
python3 tools/check.py
mkdir -p build
c++ -std=c++17 tests/watch_replay.cpp -o build/watch
./build/watch
```

For client changes, follow the [build and test instructions](docs/package.md). Include the compiler, dependency versions and exact test commands in the pull request. State which tests require a running etcd member.

For changes to failure handling, identify the safety property at stake. Include a [replayable schedule](verification/dst/README.md) where applicable. If the change affects a [recovery invariant](verification/recovery/README.md), update the model and describe its bounds and assumptions.

## Contribution rights

Read the [Developer Certificate of Origin 1.1](https://developercertificate.org/).
For each new contribution, use `git commit -s` only if you can make that
certification yourself. Reviewers check the Signed-off-by trailer on each
contributor commit. The sign-off records your name and email in Git history.
Do not sign for another person.

Contribute code under [Apache-2.0](LICENSE) and documentation under
[CC BY 4.0](LICENSE-docs). Identify original sources, modifications and
license terms when importing material. Preserve required third-party notices.

## Review

Link the issue, explain expected failure behavior and include test evidence.
For concurrency fixes, include a failing schedule or sanitized replay trace.
Propose significant API, protocol, dependency and governance changes with
the [RFC template](docs/rfcs/TEMPLATE.md). Allow seven days for initial RFC
feedback. Record the resulting decision in docs/adr and link the review.
Defer unresolved breaking changes.

Follow the [code of conduct](CODE_OF_CONDUCT.md) and use the
[security policy](SECURITY.md) for sensitive reports.
