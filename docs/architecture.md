# Architecture

## Goals

- Keep the authentication core small, auditable, freestanding, and reusable
  across native and WebAssembly builds.
- Keep the desktop domain and application logic independent of SDL so it can be
  tested without a window system and reused by future platform adapters.
- Generate design tokens and asset tables deterministically in the build
  directory from files tracked in version control.
- Never require a server for core functionality (see
  [ADR 0001](adr/0001-local-first.md)).

## Build graph

```
CMakeLists.txt (options: AUS_BUILD_TOTP, AUS_DESKTOP_BUILD, AUS_BUILD_TESTS)
├── libs/totp/CMakeLists.txt          target: TOTP (wasm executable or native shared library)
└── app/desktop/CMakeLists.txt        targets: aus_desktop_core, aus_desktop_ui, Aus
```

- `libs/totp` has no third-party dependencies. `totp.cpp` implements Base32
  (RFC 4648), SHA-1/SHA-256/SHA-512 (FIPS 180-4), HMAC (RFC 2104), and TOTP
  (RFC 6238) over one fixed-layout `TOTPSlot` (184 bytes). The exported C ABI is
  `ProcessTOTP_SHA1`, `ProcessTOTP_SHA256`, `ProcessTOTP_SHA512`,
  `GetLinearMemoryPtr`, and `GetLinearMemorySize`.
- On a `wasm32`/`wasm64` toolchain target, `TOTP` is built as `totp.wasm` with
  no entry point and dynamic exports. The build copies it to
  `libs/totp/bindings/js/src/wasm/totp.wasm` for the JavaScript package.
- On native targets, `TOTP` is a shared library with `SOVERSION` set from
  `libs/totp/ABI_VERSION`, and installs `totp.hpp`, `totp/version.hpp`, and the
  library binary.
- `app/desktop` requires `AUS_BUILD_TOTP=ON`. `aus_desktop_core` links `TOTP`,
  `libsodium` (Argon2id, XChaCha20-Poly1305, random bytes, zeroization), and
  `yyjson` (vault payload JSON). `aus_desktop_ui` links SDL3, SDL3_ttf, and
  SDL3_image (from vcpkg).

## Desktop clean architecture

| Target | Source | Responsibility | Depends on |
| --- | --- | --- | --- |
| `aus_desktop_core` | `src/domain/`, `src/application/` (headers in `include/aus/desktop/`) | Domain types (`TotpAccount`, `TotpSettings`, `TotpAlgorithm`, `SecureBytes`, `VaultData`) and use cases (`generate_totp`, `TotpRuntime`, Base32, account service, vault crypto/codec/store/service, backup service) | TOTP C ABI, `libsodium`, `yyjson` |
| `aus_desktop_ui` | `src/ui/` | SDL3 platform/window adaptor, rendering, themes, asset loading | `aus_desktop_core`, SDL3, generated `vars/*` headers |
| `Aus` | `src/main.cpp` | Composition root; calls `aus::desktop::ui::run()` | `aus_desktop_ui` |

Dependency rule: `core` never includes SDL headers or UI types. UI code calls
application use cases and translates results to presentation state. Platform
adapters stay in `ui`; future non-SDL adapters (other OS backends, tests, or
headless harnesses) can link `aus_desktop_core` directly.

`app/desktop/experimental/` holds older, incomplete prototypes and is not
compiled or installed. `app/web/`, `app/mobile/`, and `packages/` are reserved
for later platform targets and internal TypeScript packages.

## Encrypted vault core

The vault is a versioned encrypted container documented in
[ADR 0002](adr/0002-encrypted-vault-container.md). `aus_desktop_core` is split
into:

- `domain/secure_bytes.*`: move-only byte buffer that wipes its storage with
  `sodium_memzero`; `TotpAccount::secret` and derived keys use it.
- `application/vault_crypto.*`: Argon2id13 key derivation with bounded header
  parameters, XChaCha20-Poly1305 sealing/opening, AAD over the 76-byte container
  header, and a fresh nonce per seal.
- `application/vault_codec.*`: versioned JSON payload serialization and
  parsing through `yyjson` with a zeroing allocator and structural limits.
- `application/file_vault_store.*`: file I/O, 64 MiB size cap, and atomic
  temp-file replacement with an injectable failure point for tests.
- `application/vault_service.*`: `Empty` / `Locked` / `Unlocked` state machine,
  master-password create/unlock, save, manual lock, and injectable-clock
  inactivity auto-lock.

Tests in `app/desktop/tests/vault_tests.cpp` (CTest `desktop.vault`) cover
container round-trips, wrong passwords, header/ciphertext tampering,
truncation, future versions, KDF bounds, atomic-write failures, unique salts
and nonces, codec validation, and auto-lock behavior.

## Accounts and TOTP runtime

- `application/base32.*` decodes case-insensitive Base32 secrets with ASCII
  spaces and optional matching RFC 4648 padding. It rejects invalid characters,
  bad padding, malformed lengths, non-zero trailing bits, and decoded lengths
  outside 1-64 bytes with messages that include the offending position.
- `application/account_service.*` validates non-blank UTF-8 issuer and label,
  SHA-1/SHA-256/SHA-512, 6-8 digits, period >= 1 s, and the decoded secret.
  Add, update, and delete clone the current `VaultData`, persist the complete
  candidate through `VaultService::commit`, and adopt it only after the atomic
  write succeeds, so failures leave memory and disk unchanged. Search returns
  `AccountSummary` values that never contain secrets.
- `application/generate_totp.*` wraps the shared TOTP C ABI (`libs/totp`) and
  wipes its `TOTPSlot` before returning. `application/totp_runtime.*` caches
  codes per time step and anchors the wall clock once per account/settings/
  secret combination while advancing countdown and rollover from the injected
  monotonic clock; forward wall jumps and account changes re-anchor
  deterministically.
- Tests in `app/desktop/tests/account_tests.cpp` (CTest `desktop.accounts`)
  cover Base32 validation, RFC 6238 vectors, account CRUD/search,
  fault-injected atomic persistence, lock behavior, and deterministic TOTP
  countdown and rollover boundaries.

## Encrypted backup

- `application/backup_service.*` exports the unlocked vault as a `AUSB`
  container encrypted with a separate backup password. Export requires the
  backup password to be non-empty and confirmed, uses a fresh random salt and
  nonce on every export, and validates the vault data before writing.
- `BackupService::read_bytes` / `read_file` decrypt and validate a backup
  without changing the current vault. `import_bytes` / `import_from_file`
  require an unlocked vault, fully decrypt and validate the backup first, then
  replace the vault data through `VaultService::commit`, which re-encrypts under
  the current master key and writes atomically. Wrong passwords, tampering,
  truncation, unsupported versions, invalid payloads, or write failures leave
  vault memory and disk unchanged.
- `vault_validation.*` (internal) centralizes UTF-8, text-field, TOTP settings,
  secret-length, and unique-ID validation shared by the account service and
  backup service.
- Tests in `app/desktop/tests/backup_tests.cpp` (CTest `desktop.backup`) cover
  password confirmation, independent backup passwords, fresh salts and nonces,
  plaintext-absence scans, round-trip field preservation including Unicode
  labels, wrong password/tamper/truncation rejections, transactional
  replacement with injected write failures, file import/export, and
  authenticated invalid payload rejection.

## Code generation pipeline

All generated files live under the build directory (except the two generated
JavaScript package inputs noted below) and are never edited by hand.

### Design tokens

Source: `design/tokens/*.yaml` (`colors`, `spacing`, `rounded`, `typography`,
`motion`).

Generator: `tools/design_tokens/generate.py`.

Outputs for desktop (`build/<preset>/app/desktop/generated/`):

- `include/vars/palette.hpp`, `spacing.hpp`, `rounded.hpp`, `typography.hpp`,
  `motion.hpp` — C++23 `constexpr` tables in `namespace vars`
- `web/tokens.css`, `web/tokens.ts` — web-ready custom properties and typed
  constants for the future web target

The generator validates color formats, pixel/millisecond values, and duplicate
C++ identifiers, and produces deterministic output. The desktop build uses
`add_custom_command` with explicit `OUTPUT`/`DEPENDS` so tokens regenerate only
when the YAML sources or generator change.

### Fonts and icon atlas

- `tools/desktop_assets/generate_fonts.py` scans `app/desktop/assets/fonts/*.ttf`
  following the `<Family>-<Style>.ttf` naming convention, emits
  `vars/font_assets.hpp`, and copies font files to
  `build/<preset>/app/desktop/assets/fonts/`.
- `tools/desktop_assets/generate_atlas.py` combines the vendored Material-style
  SVG icons in `app/desktop/assets/icons/`, rounded-rectangle swatches from
  `design/tokens/rounded.yaml`, and 60 timer-indicator frames into
  `assets/images/atlas.svg` plus `vars/atlas.hpp` with source rectangles for
  SDL rendering.
- Icons and fonts are vendored in the repository; the build never downloads
  assets. `app/desktop/tools/provide_fonts.py` is an optional maintainer tool,
  not part of the build.

## Versioning integration

Both CMake subdirectories read artifact version files and generate headers at
configure time:

- `libs/totp/VERSION` + `libs/totp/ABI_VERSION` →
  `totp/version.hpp` and `libs/totp/bindings/js/src/version.js`
- `app/desktop/VERSION` → `aus/desktop/version.hpp`

The TOTP configure step fails if `libs/totp/VERSION` and
`libs/totp/bindings/js/package.json` disagree. See [Versioning](versioning.md)
for the full policy.

## Testing layers

| Layer | Location | Runner |
| --- | --- | --- |
| TOTP C++ | `libs/totp/tests/totp_test.cpp` | CTest `totp.native` |
| TOTP JavaScript | `libs/totp/bindings/js/tests/` | `node --test` (RFC 4226/6238/4648 vectors, differential tests, version lock) |
| Desktop core | `app/desktop/tests/core_tests.cpp` | CTest `desktop.core` |
| Desktop vault | `app/desktop/tests/vault_tests.cpp` | CTest `desktop.vault` |
| Desktop accounts/TOTP | `app/desktop/tests/account_tests.cpp` | CTest `desktop.accounts` |
| Desktop backup | `app/desktop/tests/backup_tests.cpp` | CTest `desktop.backup` |
| Tooling | `tools/*/tests/` | `python -m unittest discover -s tools -t . -p "test_*.py"` |
| Formatting / static analysis | `format_check` and `tidy` targets | clang-format, clang-tidy |

## Continuous integration

`ci.yml` runs on pull requests and `workflow_dispatch`. A path-filter job
detects changed areas (`totp`, `desktop`, `python`) and fans out to scoped jobs.
`ci-gate` always runs, accepts skipped area jobs, and fails on any failure or
cancellation; it is the only required status check for branch protection.
Non-PR automation uses tag pushes or manual dispatch (`package.yml`).

## Deferred by design

- Server/sync and multi-device merge. If sync is added later, the server may
  only store client-encrypted vault blobs; TOTP codes are always computed on the
  client.
- QR code import, web/mobile applications, and browser extensions.
