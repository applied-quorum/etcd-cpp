# Community launch checklist

These channels are proposed. No mailing list, public repository or security inbox has been provisioned.

1. Confirm publication rights. Confirm the initial maintainer roster and private security and conduct contacts before opening submissions.
2. Verify issue tracking and enable Discussions when needed. Use Q&A, Ideas, Adopter reports and Announcements. Add board views by milestone, priority and blocked work. Map each backlog ID once.
3. Create one Google Group named after the project with a dev suffix. Enable email posting and searchable conversation history. Allow public reading, restrict posting to members and moderate first posts. Limit member list visibility to managers. Assign a backup moderator.
4. Test subscription, digest, post approval, reply, archives and unsubscription from a non-owner account. Explain the public archive before people post. Do not post credentials or confidential reports. Keep security reports private.
5. Use [DISCUSS] for feedback, [RFC 0001] for a proposal and [RELEASE] for a release. Link to the canonical PR. Summarize off-thread feedback with permission.
6. Publish a code of conduct, reporting policy, verified contacts and links. Add a second release custodian when available. No parallel Notion tracker.

## Verification record for #5

Keep the channel list in draft until both checks pass. Use synthetic text only.
Record the date, role, result and failure reason here. Keep addresses, account
identifiers, message links and private conversations out of the record.

| Check | Evidence required | Status |
| --- | --- | --- |
| Non-owner moderation | A new member posts a harmless test, a moderator verifies it was held before approval, then the member verifies visibility, reply, archive and unsubscribe. | Pending |
| Private reporting | A non-owner sends a harmless test through the designated route. A responder acknowledges it privately. Confirm no public issue, archive entry or notification exposed the text. | Pending |

Stop if a route is missing or unexpectedly public. Resolve the configuration
and repeat the check before advertising a contact.

## Draft first post

Subject — [DISCUSS] How should a C++ watch behave during shutdown?

We are evaluating a native C++ client for etcd. The first experiment covers shutdown with a stalled lease revoke. Our proposed API separates a cancellation request from confirmation that callbacks have stopped. Which integrations would need stronger guarantees? Please include the client version and a sanitized sequence of events. We will summarize feedback in RFC 0001.
