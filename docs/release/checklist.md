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

## Desktop UI manual walkthrough

Run on a Windows x64 desktop build (`build/desktop-debug-x64/app/desktop/Aus.exe`)
before tagging a desktop release. Each failure mode must show an inline error
(or stay put on cancel) without crashing, losing the draft, or modifying the
vault.

- [ ] Unlock with a wrong master password shows a clear error and leaves the
      vault unchanged.
- [ ] Add/edit with an invalid Base32 secret shows an inline error and keeps the
      typed draft.
- [ ] Export backup with an empty password, or with a mismatched confirmation,
      shows an inline error and writes no file.
- [ ] Export backup to an unwritable destination shows an inline error.
- [ ] Import backup with a wrong password shows an inline error and leaves the
      current vault unchanged.
- [ ] Import backup with a corrupt or tampered file shows an inline error and
      leaves the current vault unchanged.
- [ ] Cancelling the export or import file dialog returns to the backup menu
      with no error.
- [ ] Cancelling the import replacement confirmation leaves the vault unchanged.
- [ ] Auto-locking (or locking) while a file dialog is open discards the dialog
      result; the late result does not reopen the flow.
- [ ] Keyboard-only walkthrough: Tab / Shift+Tab / Enter / Space / Escape reach
      and activate every control on the list, add/edit, delete, backup, import
      confirmation, and auto-lock screens; the focus ring is always visible.
- [ ] The theme toggle preserves the search query, filtered results, and any
      open draft.
- [ ] No control is clipped and the focus ring is visible at 640x480 (minimum)
      and 1280x1024.
- [ ] Window title, tray, and log output contain no secret values.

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

## MVP readiness evidence

Recorded on 2027-01-01 for the desktop MVP candidate `ecd8257` (merged PR #16;
its tree is identical to the CI-tested PR head `d84f386`). Local runs used
Windows x64 with Clang 23.1.2, CMake 4.4.4, Ninja 1.13.1, and Python 3.14.5:

- `python tools/version/check.py` — `versions ok: totp=0.1.0 (ABI 1),
  desktop=0.1.0`.
- `python -m unittest discover -s tools -t . -p "test_*.py"` — 39 tests passed.
- `ctest --preset desktop-debug-x64 --output-on-failure` and
  `ctest --preset desktop-release-x64 --output-on-failure` — 8/8 tests passed
  in both presets (both builds produced by the `workflow-desktop-*-x64`
  workflow presets).
- `format_check` and `tidy` targets passed; `git diff --check` is clean.
- Debug smoke test: `build/desktop-debug-x64/app/desktop/Aus.exe` launched,
  stayed running, and produced no console output.

CI evidence (QLT-01): GitHub Actions
[run 53022379565](https://github.com/zuudevs/aus/actions/runs/53022379565) on
PR #16 (`d84f386`) passed `ci-gate`, `Desktop (desktop-debug-x64)`,
`Desktop (desktop-release-x64)`, `Format (clang-format)`, `Tidy (clang-tidy)`,
and `Tooling and versions (Python)`; TOTP jobs were skipped by the path filter
because TOTP sources were unchanged. `CI` runs on `pull_request` and
`workflow_dispatch`, so dispatch `CI` on `main` after this PR merges to record a
green `ci-gate` on the merged candidate commit.

Packaging evidence (QLT-02): `package.yml` (`package-desktop`) checks that
`Aus.exe`, `totp.dll`, `SDL3.dll`, `yyjson.dll`, `assets/fonts`, and
`assets/images/atlas.svg` exist in the release build output, stages `Aus.exe`,
`*.dll`, and `assets/`, creates `Aus-<version>-windows-x64.zip`, and attaches
it to the `desktop-v*` release. The first tag run and clean-machine smoke test
remain pending.

Supply-chain evidence (QLT-03): `git ls-files` lists 179 files and contains no
`*.wasm`, `*.exe`, `*.dll`, `*.lib`, `*.pdb`, `*.zip`, generated `version.js`
or `version.hpp`, generated token outputs, or build outputs; `.gitignore` and
`libs/totp/bindings/js/.gitignore` ignore those generated paths. `vcpkg.json`
declares the five desktop dependencies (`libsodium`, `sdl3`, `sdl3-image`,
`sdl3-ttf`, `yyjson`) with no ad hoc downloads, and CI/packaging pin the vcpkg
registry snapshot to release tag `2026.10.16` in
`.github/actions/setup-toolchains/action.yml`. Port versions are not pinned by
an individual `builtin-baseline` in `vcpkg.json`; record a follow-up if per-port
manifest pinning is required.

Security review (QLT-05): log output is limited to SDL startup failures and a
generic vault-path message (no secrets, passwords, codes, or account fields);
there is no crash-report uploader; `SDL_SetClipboardText` is called only in
`application.cpp` through the injected clipboard callback; vault and backup
writes go through `FileVaultStore::write_atomic` (`<path>.tmp` +
`MoveFileExW(MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`, temp file
removed on failure), and the temporary file holds only encrypted container
bytes. Tests cover clipboard callback behavior, masked-secret drawing,
plaintext-absence scans of backup bytes, and fault-injected atomic-write
failures. Manual runtime log review is covered by the walkthrough above.

Performance (QLT-06): no performance claim is made in README, docs, PRs, or
release notes; [performance.md](../performance.md) states that no baseline or
speedup is claimed yet.
