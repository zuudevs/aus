# Release acceptance matrix

This matrix defines what must be true before the first functional MVP release
of `aus`. Phase 1 covers repository and build foundations; Phase 2 covers vault
functionality. Status values:

- **Done**: implemented and verified locally and in remote CI.
- **Implemented**: implemented and locally verified; end-to-end remote
  verification pending (for example, the first release tag run).
- **Not started**: planned for Phase 2.
- **Out of scope**: explicitly deferred from the MVP.

Severity levels and release gates are defined in
[Severity and release gates](severity-and-gates.md). A release cannot proceed
while any open item has severity **Blocker**, or any **Critical** item lacks a
fix or written waiver.

## Phase 1 — Foundation

| ID | Area | Requirement | Verification | Status |
| --- | --- | --- | --- | --- |
| FND-01 | Build | Native TOTP, WASM TOTP, and desktop Debug/Release presets configure and build with Clang + Ninja | `workflow-totp-native-*`, `workflow-totp-wasm-*`, `workflow-desktop-*` | Done |
| FND-02 | Build | Desktop targets separate `aus_desktop_core` (no SDL) and `aus_desktop_ui` (SDL3); `Aus` is the composition root | Target dependency inspection; `desktop.core` test links core without SDL headers | Done |
| FND-03 | Build | `experimental/` sources are excluded from compilation | Build file review; builds contain no experimental objects | Done |
| FND-04 | Codegen | Design tokens generate deterministic C++ headers plus `tokens.css`/`tokens.ts` into the build tree | `tools/design_tokens/tests`; rerun produces byte-identical output | Done |
| FND-05 | Codegen | Font asset table and icon/primitive atlas generate from vendored assets with no network access | `tools/desktop_assets/tests`; desktop build generates `vars/font_assets.hpp` and `vars/atlas.hpp` | Done |
| FND-06 | Assets | Legacy committed `TOTP.wasm` and generated `version.js` are removed from source control and ignored by git | `git ls-files`; `.gitignore` | Done |
| FND-07 | Versioning | TOTP core, JS package, and desktop versions are validated; `VERSION`, `ABI_VERSION`, and generated headers exist | `python tools/version/check.py`; C++/JS version tests | Done |
| FND-08 | Versioning | Build fails on TOTP core / `@zuudevs/totp` version mismatch | CMake configure check; `test_check.py` | Done |
| FND-09 | Tests | TOTP C++ and JS conformance suites pass for native and WASM Debug/Release | CTest `totp.native`; `node --test` RFC/differential suite | Done |
| FND-10 | Quality | `format_check` and `tidy` targets pass for TOTP and desktop sources | `cmake --build --target format_check`; `--target tidy` | Done |
| FND-11 | CI | PR CI uses area path filters, exposes a single `ci-gate` check, and runs format, tidy, Python, TOTP, and desktop jobs | `.github/workflows/ci.yml` | Done |
| FND-12 | Packaging | Tag `totp-v*` builds/publishes npm package; tag `desktop-v*` builds/uploads release zip; tags are validated | `.github/workflows/package.yml`; `tools/version/check.py --tag` | Implemented; first tag run pending |
| FND-13 | Docs | README, architecture, versioning, ADR, acceptance matrix, severity gates, release checklist, project workflow, issue/PR templates exist in English | Documentation review | Done |

## Phase 2 — MVP functional scope

### Vault and security

| ID | Area | Requirement | Verification | Status |
| --- | --- | --- | --- | --- |
| VLT-01 | Vault | Create a local encrypted vault protected by a master password; no plaintext secret is written to disk | Inspect created files; automated check that secret bytes are absent from disk files | Implemented; manual UI check and remote CI pending |
| VLT-02 | Vault | Unlock with the correct password; wrong password fails with a clear error and leaves the vault unchanged | Unit + integration tests; manual UI check | Implemented; manual UI check and remote CI pending |
| VLT-03 | Vault | Key derivation uses a memory-hard KDF with a unique random salt per vault and stored parameters | KDF parameter inspection; vector tests; distinct-salt test | Implemented; manual UI check and remote CI pending |
| VLT-04 | Vault | Vault payload is protected with authenticated encryption; tampering or truncation is detected | Tamper tests (flip/truncate bytes) return authentication failure | Implemented; manual UI check and remote CI pending |
| VLT-05 | Vault | Locking (manual and inactivity auto-lock) clears derived keys and plaintext secrets from memory as far as practical and re-prompts on next access | Code review; lock/unlock behaviour tests | Implemented; manual UI check and remote CI pending |
| VLT-06 | Vault | Vault file format carries a format version; unsupported versions fail closed without data loss | Version header tests; future-version rejection test | Implemented; manual UI check and remote CI pending |

### Accounts

| ID | Area | Requirement | Verification | Status |
| --- | --- | --- | --- | --- |
| ACC-01 | Accounts | Add an account with issuer, label, Base32 secret (case-insensitive, spaces allowed), algorithm (SHA-1/SHA-256/SHA-512), digits (6–8), and period (≥1 s) | Application tests; UI flow tests; manual UI flow | Implemented; manual UI check and remote CI pending |
| ACC-02 | Accounts | Edit and delete accounts with atomic persistence; failures do not leave a partially written vault | Repository tests using fault injection; round-trip checks; UI flow tests | Implemented; manual UI check and remote CI pending |
| ACC-03 | Accounts | Invalid Base32 characters, bad padding, secret lengths outside 1–64 bytes, invalid digits, and non-positive periods are rejected with actionable messages | Validation tests covering each failure mode; UI inline-error tests | Implemented; manual UI check and remote CI pending |
| ACC-04 | Accounts | Search/filter accounts by issuer or label without revealing secrets | UI/application tests | Implemented; manual UI check and remote CI pending |

### TOTP behaviour

| ID | Area | Requirement | Verification | Status |
| --- | --- | --- | --- | --- |
| TOTP-01 | TOTP | Codes match RFC 6238/4226 reference vectors for SHA-1, SHA-256, and SHA-512 in the shared core | Existing C++/JS conformance suites plus desktop application tests | Implemented; remote CI and UI pending |
| TOTP-02 | TOTP | Displayed code refreshes at period boundaries and countdown reflects remaining time using a monotonic clock | Deterministic clock tests; UI countdown tests; manual countdown check | Implemented; manual UI check and remote CI pending |
| TOTP-03 | TOTP | Time-step boundaries handle 30 s and custom periods, including last valid second and rollover | Boundary tests around `period - 1`, `period`, and multi-period windows; UI rollover tests | Implemented; manual UI check and remote CI pending |
| TOTP-04 | TOTP | Copying a code uses the local clipboard and does not log or persist the code | Clipboard callback tests; manual UI check; log capture inspection | Implemented; manual UI check and log review pending |

### Encrypted backup (MVP scope)

| ID | Area | Requirement | Verification | Status |
| --- | --- | --- | --- | --- |
| BAK-01 | Backup | Export produces an encrypted backup file containing all vault data and accounts, protected by a user-supplied backup password with confirmation | Export tests; inspect backup bytes for plaintext secret/issuer/label absence; UI export flow test | Implemented; remote CI pending |
| BAK-02 | Backup | Import with the correct password restores all accounts and settings identically; wrong password or tampered backup is rejected without modifying the current vault | Round-trip and negative tests; UI error and replacement-confirmation tests | Implemented; remote CI pending |
| BAK-03 | Backup | Backup container is versioned, uses a unique random salt and nonce per export, and authenticates header + ciphertext | Export format tests; two-export uniqueness test; tamper tests | Implemented; remote CI pending |
| BAK-04 | Backup | Backup round-trip preserves algorithm, digits, period, issuer, label, and secrets for all supported combinations, including Unicode labels | Automated property/table tests | Implemented; remote CI pending |

### Desktop UX

| ID | Area | Requirement | Verification | Status |
| --- | --- | --- | --- | --- |
| UX-01 | Desktop | Release build launches on Windows x64 without error dialogs or console errors and exits cleanly | Manual smoke test on a clean Windows x64 machine | Not started; debug smoke test run locally |
| UX-02 | Desktop | Core flows (unlock, account list, add/edit/delete, backup export/import, lock) are usable with mouse and keyboard; visible focus; no clipped controls at 1280x1024 or the minimum supported window size | Keyboard/pointer and window-fit tests; manual UI checklist; keyboard-only walkthrough | Implemented; manual UI walkthrough pending |
| UX-03 | Desktop | Light and dark themes use design tokens; text contrast meets WCAG AA (4.5:1 normal, 3:1 large) | Contrast audit covering every painted text/background pair in both themes; visual review | Implemented; visual review pending |
| UX-04 | Desktop | Errors (wrong password, invalid secret, failed backup import) are shown inline without crashing or losing edit state | Inline-error and draft-preservation tests; manual failure-mode tests | Implemented; manual failure-mode checklist pending |
| UX-05 | Desktop | Secrets are masked by default; reveal is explicit; window title and tray/log output contain no secret values | UI masking tests; manual check; log/string inspection | Implemented; manual UI check and log review pending |

### Quality, security, and packaging

| ID | Area | Requirement | Verification | Status |
| --- | --- | --- | --- | --- |
| QLT-01 | CI | `ci-gate` passes on the release candidate commit for all relevant areas | GitHub Actions run | Not started |
| QLT-02 | Packaging | Release zip contains `Aus.exe`, required runtime DLLs, fonts, and atlas; extracted app runs standalone on a clean Windows x64 machine | Unzip inspection; clean-machine smoke test | Not started |
| QLT-03 | Supply chain | No generated binaries or version-generated files are committed; dependencies remain pinned in `vcpkg.json` | `git status`/`git ls-files`; review | Not started |
| QLT-04 | Testing | Unit/integration tests cover vault, accounts, backup, and TOTP application flows; Python tooling tests stay green | Test suite run | Implemented; remote CI pending |
| QLT-05 | Security | Secrets never appear in logs, crash reports, or temporary files; backup and vault writes are atomic (temp file + replace) | Code review; targeted tests; manual log review | Not started |
| QLT-06 | Performance | Any performance claim is backed by before/after measurements using the documented benchmark method | Benchmark report in PR/issue | Not started |
| QLT-07 | Docs | User-facing README documents vault creation, unlock, backup export/import, and recovery limitations | Documentation review | Done |

## Explicitly out of scope for MVP

| Area | Note |
| --- | --- |
| Server/sync and multi-device merge | Deferred; if added, only client-encrypted vault blobs may leave the device |
| QR code import | Deferred; manual Base32 entry only |
| Web and mobile applications | Deferred; `app/web` and `app/mobile` are reserved |
| Browser extension, auto-type | Deferred |
| Password recovery service | Not planned; backup password and master password are user-managed |
