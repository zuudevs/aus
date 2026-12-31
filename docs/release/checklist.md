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
