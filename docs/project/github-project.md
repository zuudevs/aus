# GitHub delivery project

Delivery work is tracked in the linked GitHub Project
[`Aus Delivery`](https://github.com/users/zuudevs/projects/7) (project number 7
under `zuudevs`, linked to this repository). It is the single place to see
features, defects, and release readiness.

## Fields

| Field | Type | Options |
| --- | --- | --- |
| `Status` | Single select | `Backlog`, `Todo`, `In progress`, `Review`, `Done` |
| `Area` | Single select | `TOTP`, `Desktop`, `Web`, `Mobile`, `Packaging`, `Infra`, `Docs` |
| `Work type` | Single select | `Feature`, `Defect`, `Task`, `Spike` |
| `Severity` | Single select | `Blocker`, `Critical`, `Major`, `Minor`, `Trivial` |
| `Release` | Single select | `MVP`, `Post-MVP`, `Backlog` |
| `Target date` | Date | — |

`Work type` is used instead of `Type` because GitHub reserves the `Type` field
name for issue types. `Severity` uses the same values as
[the severity and release gates](../release/severity-and-gates.md). Issues also
carry the matching label (`severity:*`) so the issue list and the project stay
consistent.

## Views

| View | Layout | Filter / grouping | Purpose |
| --- | --- | --- | --- |
| `Board` | Board | Group by `Status` | Daily flow of work |
| `Open Defects by Severity` | Table | `is:open label:type:bug`; group by `Severity` in view settings | Release gate review |
| `Progress per Area` | Table | Group by `Area` in view settings | See which part of the repo is moving |
| `MVP Readiness` | Table | `label:"release:mvp"` | Everything required for the first functional release |
| `Blocked` | Table | `label:status:blocked` | Items waiting on an external decision or fix |
| `Throughput` | Roadmap | Use `Target date` in view settings | Trend over time / schedule |

The views exist in the project. Grouping, sorting, and date-field selection for
the roadmap can be adjusted from each view's settings in the GitHub UI.

## Labels

The repository uses this label palette:

- `area:totp`, `area:desktop`, `area:web`, `area:mobile`, `area:packaging`,
  `area:infra`, `area:docs`
- `type:feature`, `type:bug`, `type:task`, `type:spike`
- `severity:blocker`, `severity:critical`, `severity:major`,
  `severity:minor`, `severity:trivial`
- `release:mvp`, `release:post-mvp`
- `status:blocked`, `needs:triage`

## Triage

Triage is manual until the board is stable:

1. New issues enter with `needs:triage` and are not assigned a milestone or
   `Release` value yet.
2. At triage, set `Area`, `Work type`, `Severity`, `Release`, and
   `Target date` (if known), then remove `needs:triage`.
3. Add the issue to the project; it lands in `Backlog` or `Todo`.
4. Items that cannot progress get `status:blocked` with a comment explaining
   the blocker.
5. Release managers review `Open Defects by Severity` and `MVP Readiness`
   before cutting a tag (see [release checklist](../release/checklist.md)).

## Issue and PR conventions

- Defects use `.github/ISSUE_TEMPLATE/bug_report.yml` and record `Severity`
  and `Area`.
- Features/tasks use `.github/ISSUE_TEMPLATE/feature_request.yml`.
- Pull requests use `.github/PULL_REQUEST_TEMPLATE.md` and reference the issue
  it closes (`Closes #123`), list the acceptance-matrix IDs affected, and
  report test and quality-gate results.
- CI exposes one required check, `ci-gate`. Area jobs may be skipped by path
  filters; `ci-gate` accepts skipped jobs and fails on failures or
  cancellations.
