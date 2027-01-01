# Community launch checklist

Track launch readiness in [#5](https://github.com/applied-quorum/etcd-cpp/issues/5).
The checks below are pending. Keep unverified contacts out of public posts.

## Where to go

- Use [Issues](https://github.com/applied-quorum/etcd-cpp/issues) for reproducible bugs and feature requests. Link implementation PRs to the relevant issue.
- Once Discussions opens, use Q&A for questions, Ideas for proposals, Adopter reports for integration feedback and Announcements for releases. Link the relevant RFC or PR. Summarize off-thread feedback only with permission.
- For harassment or other misconduct, follow the [code of conduct](CODE_OF_CONDUCT.md). For vulnerabilities, follow the [security policy](SECURITY.md). Keep both kinds of reports out of public threads and logs.

Defer Google Groups until contributors need a mailing list. Keep one backlog in GitHub, with each backlog ID mapped once and views by milestone, priority and blocked work.

## Before publication

Confirm publication rights and the [maintainer roster](MAINTAINERS.md). Check that Issues is enabled, prepare the Discussions categories and assign a moderator. Designate a maintainer to monitor a dedicated conduct inbox. Test it before listing the address in the code of conduct. Add a second release custodian when available.

## Once public, before announcing

Enable Discussions and GitHub private vulnerability reporting. Explain that discussions are public. If a thread needs moderation, explain the reason for locking it without repeating sensitive material. A lock prevents replies but leaves existing content visible.

## Verification record for #5

Use a separate non-owner account and synthetic text only. For both private tests, check that no public issue, discussion, archive entry or public notification contains the test text.

| Check | Procedure | Date | Result |
| --- | --- | --- | --- |
| Conduct inbox, before publication | A non-owner sends a harmless message. The designated responder replies from the inbox. The sender confirms a private reply from the intended address. | — | Pending |
| Discussions, once public | A non-owner starts a test discussion. A moderator locks it. The author confirms replies are blocked, then posts a reply after the moderator unlocks it. | — | Pending |
| Vulnerability reporting, once public | A non-owner submits a clearly labelled test through GitHub's private reporting form. A maintainer acknowledges it privately and the reporter confirms receipt. | — | Pending |

Record the date, roles, outcome and any failure reason. Omit addresses, account identifiers, message links and private content. If a route fails, stop, fix it and retest before advertising it.

## Draft first post

Subject — [DISCUSS] How should a C++ watch behave during shutdown?

We are evaluating a native C++ client for etcd. The first experiment covers shutdown with a stalled lease revoke. Our proposed API separates a cancellation request from confirmation that callbacks have stopped. Which integrations would need stronger guarantees? Please include the client version and a sanitized sequence of events. We will summarize feedback in RFC 0001.
