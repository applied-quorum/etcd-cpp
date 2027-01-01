# Community and reporting channels

Use [GitHub Issues](https://github.com/applied-quorum/etcd-cpp/issues) for reproducible bugs and feature requests. Include the client revision, etcd version, platform, expected behavior and a minimal example. See [Contributing](CONTRIBUTING.md) for the review process.

## Private reports

- **Security vulnerabilities** — Follow the [security policy](SECURITY.md). Do not post technical details in public threads.
- **Conduct concerns** — Use the private contact in the [code of conduct](CODE_OF_CONDUCT.md). Keep names and incident details out of public reports.

## Discussions

Discussions are public. Use synthetic data and remove credentials, customer identifiers and internal endpoints. Link related issues and RFCs. Summarize off-thread feedback only with permission.

The [maintainer](MAINTAINERS.md) moderates Discussions.

| Category | Format | Use |
| --- | --- | --- |
| Q&A | Question and answer | Ask about builds, API behavior and recovery. Mark a verified answer. |
| Ideas | Open discussion | Discuss proposals before opening an implementation issue. |
| Adopter reports | Open discussion | Share integration results with versions, reproducible steps and sanitized logs. |
| Announcements | Announcement | Maintainers post release notes and project updates. |

Link duplicates to the original thread. Move reproducible bugs to Issues and link back. If someone posts private material, limit its exposure first, then direct them to the relevant private route. Never quote it in a moderation note.

When locking a thread, explain the reason without repeating private information. Locking prevents replies but leaves earlier comments visible.

## Maintainer procedures

Protect `master` against deletion and force pushes. Require pull requests and passing CI checks, including for administrators. Keep mandatory approvals at zero while there is only one maintainer. Retest the private contact whenever it changes.

Track channel verification in [#5](https://github.com/applied-quorum/etcd-cpp/issues/5).

Use a separate non-owner account and synthetic text only. For both private tests, check that no public issue, discussion, archive entry or public notification contains the test text.

| Check | Procedure | Date | Result |
| --- | --- | --- | --- |
| Conduct inbox, before publication | A sender used a separate account for a synthetic report. The responder acknowledged it from the designated inbox. The sender received the reply in the original thread with the expected display name and no other visible recipients. | 2026-12-31 (Pacific) | Passed |
| Discussions, once public | A non-owner starts a test discussion. A moderator locks it. The author confirms replies are blocked, then posts a reply after the moderator unlocks it. | — | Pending |
| Vulnerability reporting, once public | A non-owner submits a clearly labelled test through GitHub's private reporting form. A maintainer acknowledges it privately and the reporter confirms receipt. | — | Pending |

Record the date, roles, outcome and any failure reason. Omit addresses, account identifiers, message links and private content. If a route fails, stop, fix it and retest before advertising it.
