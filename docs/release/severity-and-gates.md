# Severity and release gates

Every defect, security finding, and release-blocking issue is assigned exactly
one severity. Use the same values for issue labels (`severity:*`) and the
`Severity` field in the GitHub Project.

| Severity | Definition | Examples | Release gate |
| --- | --- | --- | --- |
| **Blocker** | Prevents building, testing, or releasing; or causes data loss, secret disclosure, or authentication bypass | Release artifact missing; vault write corrupts data; plaintext secret saved or logged | Release is prohibited while any Blocker is open or failed |
| **Critical** | Major core flow is broken or security posture is seriously weakened with no workaround | Cannot unlock a valid vault; backup import silently loses accounts; weak KDF/authentication | Must be fixed before release, or covered by a written, maintainer-approved waiver with rationale and expiry |
| **Major** | Core flow impaired or a requirement from the acceptance matrix fails, but a safe workaround exists | Theme contrast below AA on one screen; editing label fails validation incorrectly; countdown off by one without wrong code | May ship deferred only if recorded as a known issue in release notes |
| **Minor** | Minor functional or usability defect with low risk | Misaligned icon; non-blocking validation wording issue | Track in backlog; can ship |
| **Trivial** | Cosmetic or documentation nit | Typo in docs; comment formatting | Track in backlog; can ship |

## Classification rules

- When unsure between two levels, choose the more severe level and record the
  reasoning in the issue.
- Security-relevant defects involving secret exposure or authentication bypass
  are at least **Critical**; if they occur in a released artifact or affect
  data integrity directly, they are **Blocker**.
- Flaky tests that hide release failures are **Critical** until fixed or
  explicitly waived.
- A failed acceptance-matrix requirement inherits the severity of its risk; the
  default for an unimplemented MVP **Must** requirement is **Critical** unless
  explicitly deferred in the matrix.

## Release decision

Before creating a release tag (`totp-vX.Y.Z` or `desktop-vX.Y.Z`):

1. No open **Blocker** items remain.
2. Every **Critical** item is closed or has a written waiver (issue comment
   approved by a maintainer, including impact and expiry/target release).
3. Every deferred **Major** item is listed in the release notes as a known
   issue.
4. **Minor** and **Trivial** items remain in the backlog.

The release checklist in [checklist.md](checklist.md) records these checks.
