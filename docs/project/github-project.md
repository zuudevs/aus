# GitHub Project setup

The delivery plan lives in a GitHub Project so that features, defects, and
release readiness can be tracked in one place. The declarative configuration
is stored in [`tools/github/project-config.json`](../../tools/github/project-config.json)
so the layout can be recreated or reviewed without relying on screenshots.

## Fields

| Field | Type | Options |
| --- | --- | --- |
| `Status` | Single select | `Backlog`, `Todo`, `In progress`, `Review`, `Done` |
| `Area` | Single select | `TOTP`, `Desktop`, `Web`, `Mobile`, `Packaging`, `Infra`, `Docs` |
| `Type` | Single select | `Feature`, `Defect`, `Task`, `Spike` |
| `Severity` | Single select | `Blocker`, `Critical`, `Major`, `Minor`, `Trivial` |
| `Release` | Single select | `MVP`, `Post-MVP`, `Backlog` |
| `Target date` | Date | — |

`Severity` uses the same values as
[the severity and release gates](../release/severity-and-gates.md). Issues
should also carry the matching label (`severity:*`) so the issue list and the
project stay consistent.

## Views

| View | Layout | Group / filter | Purpose |
| --- | --- | --- | --- |
| `Board` | Board | Group by `Status` | Daily flow of work |
| `Open Defects by Severity` | Table | `is:open type:Defect`, group by `Severity` | Release gate review |
| `Progress per Area` | Table | Group by `Area` | See which part of the repo is moving |
| `MVP Readiness` | Table | Filter `release:MVP` | Everything required for the first functional release |
| `Blocked` | Table | Filter `label:status:blocked` | Items waiting on an external decision or fix |
| `Throughput` | Roadmap | Group by `Target date` | Trend over time / schedule |

## Labels

The configuration lists the recommended label palette:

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
2. At triage, set `Area`, `Type`, `Severity`, `Release`, and `Target date` (if
   known), then remove `needs:triage`.
3. Add the issue to the project; it lands in `Backlog` or `Todo`.
4. Items that cannot progress get `status:blocked` with a comment explaining
   the blocker.
5. Release managers review `Open Defects by Severity` and `MVP Readiness`
   before cutting a tag (see [release checklist](../release/checklist.md)).

## Creating or recreating the project

The project is not provisioned from CI. Create it once in the
`zuudevs` organization/account and keep it updated from the repository's
Issues/PRs.

1. Ensure the GitHub CLI has project scope:

   ```powershell
   gh auth refresh -s project,read:project
   ```

2. Create the project titled `Aus Delivery` (private or public according to
   repository visibility), using the field and view definitions above from
   `tools/github/project-config.json`.

3. Add repository issues and pull requests: in the project, use
   **Add item → From repository** (or the issue sidebar **Projects** field).

4. Create the labels listed above in the repository settings
   (**Issues → Labels**) so templates and triage can apply them.

> The `gh` CLI in this workspace currently lacks `read:project`, so the live
> project has not been created automatically. The JSON file is the source of
> truth for its configuration.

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
