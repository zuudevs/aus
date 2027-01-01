# Measurement contract

Every performance, resource, or package-size number recorded for `aus` is a
pair of documents validated against the versioned contract in
`contracts/measurement/v1/`:

| Document | Schema | Purpose |
| --- | --- | --- |
| Method | `contracts/measurement/v1/method.schema.json` | Defines what is measured, how, on which build profiles, and which factors make two results comparable. |
| Result | `contracts/measurement/v1/result.schema.json` | One run: source and build provenance, machine environment, method reference, raw samples or artifact reference, and summary statistics. |

Both schemas use JSON Schema Draft 2020-12. Schema validation checks the
document shape; `tools/measurement/validate.py` adds the rules JSON Schema
cannot express (canonical digests, matching sample counts, statistics declared
by the method, cross-document checks).

## Versioning

There are three independent version layers:

1. **Schema version** — the directory `contracts/measurement/v1/`. An
   incompatible change to a schema creates `v2/` instead of editing `v1/`.
   Schema `$id` values are immutable URNs (`urn:aus:measurement:method:v1`,
   `urn:aus:measurement:result:v1`).
2. **Contract version** — `contract_version` inside each document. It is
   SemVer restricted to the schema's major line (`^1.MINOR.PATCH`). Minor
   changes may add optional fields with defaults; patch changes are editorial.
   A result is only cross-valid with a method of the same `contract_version`
   major line.
3. **Method version and digest** — each method has `id`, `version` (SemVer),
   and `digest`, the SHA-256 of the canonical JSON encoding of the whole
   method document. Change the procedure, workload parameters, warmup,
   iteration counts, exclusion policy, or comparability factors together with
   a new method version. Editing a method without bumping its version changes
   its digest and invalidates previously recorded results during validation.

Published method documents are append-only: add `id@2.0.0`, never rewrite
`id@1.0.0` and re-label it.

## Canonical JSON and digests

Canonical JSON follows RFC 8785 (JSON Canonicalization Scheme): UTF-8 with no
BOM, object keys sorted by UTF-16 code units, strings minimally escaped with
non-ASCII characters kept unescaped, and numbers serialized with ECMAScript
`Number::toString` formatting. That formatting makes numeric spellings
portable across languages: `1`, `1.0`, and `1e0` all encode as `1`; `-0.0`
encodes as `0`; `1e21` encodes as `1e+21`; `1e-7` encodes as `1e-7`. Numbers
must be finite and integers must fit the IEEE-754 safe integer range
(`|n| <= 2^53 - 1`); larger integers and non-finite values are rejected by
validation. Duplicate object keys and `NaN`/`Infinity` are rejected when
loading documents.

- `method.digest` = SHA-256 of the canonical method document.
- `comparability.key` = SHA-256 of the canonical `comparability.factors`
  object. Two results are comparable only when both `comparability.key` and
  the method reference match.

`tools/measurement/validate.py` implements this canonicalization; see
`tools/measurement/tests/test_validate.py` for the cross-language number and
UTF-16 key-order cases.

`comparability.factors` always includes every key listed in the method's
`comparability_factors`. Known factor names have canonical string forms that
are checked against the result fields:

| Factor | Derived from |
| --- | --- |
| `build.preset` | `build.preset` |
| `build.configuration` | `build.configuration` |
| `build.compiler` | `"<compiler.name> <compiler.version>"` |
| `build.flags_digest` | `build.flags_digest` |
| `environment.os`, `environment.os_version`, `environment.architecture` | matching environment fields |
| `environment.cpu_model`, `environment.power_plan`, `environment.renderer`, `environment.gpu_model` | matching environment fields |
| `environment.logical_cpus`, `environment.memory_bytes` | decimal integer string |
| `environment.display` | `"<width_px>x<height_px>@<scale_percent>"` |
| `environment.runner_class` | `environment.runner_class` |
| `method.version`, `method.digest` | `method` reference |
| `parameters` | canonical JSON of `method.parameters` |

Metadata that is not a comparability factor is still recorded (repository,
commit, `dirty`, optional `ref`/`tag`, flags digest, display, GPU) so a result
can be traced back to an exact checkout.

## Units and statistics

Units are fixed tokens: `ns`, `us`, `ms`, `s`, `bytes`, `KiB`, `MiB`,
`count`, `ops/s`, `frames/s`, `wakeups/s`, `percent`, `ratio`. Do not mix units
within a metric. Report memory in bytes or binary units explicitly, never as an
unlabelled "MB".

A result metric carries:

- `sample_count` — must equal the method's `execution.sample_count`;
- `statistics` — exactly the method's `reported_statistics` for that metric,
  one of `median`, `mean`, `min`, `max`, `p95`, `p99`, `stdev`;
- `samples` — raw per-sample values, or a `raw_samples` artifact with a SHA-256
  digest. Summary values without raw samples are rejected;
- optional `confidence_interval` (`level` in (0, 1), `lower <= upper`).

Statistic definitions are fixed so values can be recomputed by any reader:

| Statistic | Definition |
| --- | --- |
| `median` | Middle value of the sorted samples, or the mean of the two middle values for an even count. |
| `mean` | Arithmetic mean. |
| `min`, `max` | Smallest and largest sample. |
| `p95`, `p99` | Linear interpolation between closest ranks: position = `(n - 1) * p` over the sorted samples. |
| `stdev` | Sample standard deviation with `n - 1` denominator; `0` for a single sample. |

When samples are embedded, the validator recomputes every reported statistic
from them and rejects a mismatch outside 1e-9 relative or absolute tolerance.
When samples live only in a `raw_samples` artifact, the artifact digest pins
the raw data and the harness that emitted the result is responsible for the
same recomputation.

Timing methods use a monotonic clock. Wall-clock time is reserved for
calendar-time measurements. Timing methods should use at least 5–7 independent
samples and report the median as `primary_statistic`; `primary_statistic` must
be one of the reported statistics. Warmup and iteration counts live in the
method, not in prose.

Invalid runs are retained with `status: "invalid"` and at least one entry in
`status_reasons`; they may omit metrics. Valid runs carry at least one metric,
no reasons, and every required metric (a metric is required unless the method
sets `required: false`).

## Validation

Validate methods and results locally the same way CI does:

```sh
python tools/measurement/validate.py method path/to/method.json
python tools/measurement/validate.py result --method path/to/method.json \
  --require-clean path/to/result.json
```

`--require-clean` rejects results produced from a dirty checkout, which is the
check used for release evidence. Invalid results are checked without the flag
so failure evidence can still be recorded and validated.

## What is intentionally not in v1

- No thresholds or pass/fail limits. Regression gates are added only after a
  baseline exists on a named machine and build profile; see
  [performance policy](performance.md).
- No hostnames, usernames, or absolute paths. Artifacts use relative
  forward-slash paths and digests.
- No free-form summaries replacing raw data: every reported number must be
  reproducible from raw samples in the result or a referenced artifact.
