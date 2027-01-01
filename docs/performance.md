# Performance measurement policy

`aus` is intended to stay lightweight and responsive without sacrificing UI
behaviour or correctness. Performance work follows these rules:

1. **Correctness first.** A change must pass conformance and regression tests
   before performance is considered.
2. **Measure before and after.** Record a baseline on the same machine,
   toolchain, build type, and workload before changing code. Do not claim a
   speedup without before/after numbers.
3. **One change, one measurement.** Measure each independent change separately;
   do not bundle unrelated optimizations.
4. **Compare like with like.** Report build type (Debug/Release), compiler
   version, preset, workload size, warmup, iteration count, and the statistic
   used (median of samples, not the fastest sample).
5. **Prefer simple wins first.** Algorithmic and data-layout improvements come
   before low-level intrinsics; keep code readable and portable.
6. **No regression surprises.** If a change trades memory for speed or vice
   versa, state the trade-off and include the relevant measurement.

## Measurement contract

Every recorded measurement is a method document plus a result document
validated against the versioned contract in `contracts/measurement/v1/`.
Schema, canonical digest, comparability, unit, and statistics rules are
described in [the measurement contract](measurement-contract.md). The
validator is `tools/measurement/validate.py`, and `tools/measurement/tests`
runs as part of the Python tooling tests. A number that has not been produced
through a validated method and result pair is not evidence.

## Existing benchmark entry points

- TOTP JavaScript/WASM binding: `libs/totp/bindings/js/tests/bench.js`
  (run with `npm run bench` in that directory). It measures the public async
  and sync APIs through the WASM boundary, excludes module loading/init from
  timed regions, warms up each case, rotates case order, and reports medians.
  Tunables: `TOTP_BENCH_WARMUP`, `TOTP_BENCH_ITERATIONS`,
  `TOTP_BENCH_SAMPLES`.
- C++ TOTP core and desktop core do not yet have a dedicated benchmark harness.
  Add one (for example with Google Benchmark or a small deterministic harness)
  before making C++ performance claims.

No performance baseline or speedup is claimed in this repository yet; the
foundation refactor was verified for correctness and build health only.
