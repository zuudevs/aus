# Release checklist

Use this checklist for every `totp-vX.Y.Z` or `desktop-vX.Y.Z` tag. Copy it
into the release pull request or tracking issue.

## Before tagging

- [ ] Release scope matches the [acceptance matrix](acceptance-matrix.md) for
      the artifact being released.
- [ ] Version bumped in the correct file:
  - TOTP: `libs/totp/VERSION` and `libs/totp/bindings/js/package.json` in
    lockstep; bump `libs/totp/ABI_VERSION` for breaking ABI/layout changes.
  - Desktop: `app/desktop/VERSION`.
- [ ] `python tools/version/check.py` passes locally.
- [ ] `python -m unittest discover -s tools -t . -p "test_*.py"` passes.
- [ ] Relevant workflow presets pass locally:
  - TOTP: `workflow-totp-native-debug-x64`,
    `workflow-totp-native-release-x64`, `workflow-totp-wasm-debug`,
    `workflow-totp-wasm-release`, and JS tests (`node --test`).
  - Desktop: `workflow-desktop-debug-x64`, `workflow-desktop-release-x64`,
    `format_check`, and `tidy`.
- [ ] Pull request to `main` has a green `ci-gate` check (the only required
      status check; skipped area jobs are acceptable).
- [ ] Severity gate reviewed ([severity-and-gates.md](severity-and-gates.md)):
  - no open **Blocker**;
  - every **Critical** closed or has a written waiver;
  - deferred **Major** items listed as known issues.
- [ ] If a performance claim is included, before/after measurements follow the
      [performance policy](../performance.md).
- [ ] Generated files and binaries are not staged (`git status`); `TOTP.wasm`,
      `totp.wasm`, `version.js`, `version.hpp`, build outputs, and token
      outputs remain untracked.

## Tag and publish

- [ ] Tag the merged commit:
  - `git tag totp-vX.Y.Z` and `git push origin totp-vX.Y.Z`, or
  - `git tag desktop-vX.Y.Z` and `git push origin desktop-vX.Y.Z`.
- [ ] `Package` workflow succeeds. It validates the tag against the version
      file before building.

## After the workflow

- [ ] TOTP: GitHub release contains the `.tgz`; npm package `@zuudevs/totp`
      version matches `libs/totp/VERSION`; tarball contains `src/totp.js`,
      `src/totp.d.ts`, `src/version.js`, and `src/wasm/totp.wasm`, and not
      `*.in` templates.
- [ ] Desktop: GitHub release contains
      `Aus-<version>-windows-x64.zip`; archive contains `Aus.exe`, required
      DLLs, `assets/fonts/`, and `assets/images/atlas.svg`; smoke test on a
      clean Windows x64 machine.
- [ ] Release notes mention known issues and any waivers.
- [ ] Update acceptance matrix statuses and close the release milestone in the
      GitHub Project.
