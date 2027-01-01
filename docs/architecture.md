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
| `aus_desktop_ui` | `src/ui/` | Renderer-independent widget foundation (widget contract, interaction states/skins, arenas, draw list, input router) plus the SDL3 platform/window adaptor, rendering, themes, and asset loading | `aus_desktop_core`, SDL3, generated `vars/*` headers |
| `Aus` | `src/main.cpp` | Composition root; calls `aus::desktop::ui::run()` | `aus_desktop_ui` |

Dependency rule: `core` never includes SDL headers or UI types. UI code calls
application use cases and translates results to presentation state. Platform
adapters stay in `ui`; future non-SDL adapters (other OS backends, tests, or
headless harnesses) can link `aus_desktop_core` directly.

Within `aus_desktop_ui`, the widget foundation is renderer independent: its
headers use no SDL types, so widgets, skins, arenas, the draw list, and the
input router can be built and unit-tested headlessly. SDL3 is confined to the
platform adaptor and the `Renderer` implementation that executes the draw list;
SDL3 include directories are private to the target, which keeps any SDL leakage
into the widget layer a compile error.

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

## UI foundation

The desktop UI is built on a small, renderer-independent widget foundation in
`aus_desktop_ui` (`include/aus/desktop/ui/`, `src/ui/`). It defines the contract
the functional screens (issue #7) and the backup/auto-lock UI (issue #8) build
on; nothing here depends on SDL.

- `widget.hpp`: the abstract `Widget` contract (`measure`, `arrange`, `update`,
  `draw`) with three branches — `StaticWidget` (non-interactive leaf),
  `InteractiveWidget` (owns an `InteractionFlags` bitmask, a resolved
  `VisualState`, and a `StateSkins<VisualState>` table), and `Container`
  (owns and stacks child widgets). `Container::clear_children` recycles a
  screen-owned child pool between updates, and `HorizontalContainer` shares
  remaining row width among stretch children. Widgets carry stable `WidgetId`s
  and hold no heap resources.
- `skins.hpp`: `Skin` (colors plus border/corner geometry) and
  `StateSkins<StateEnum>`, a bounds-safe state-indexed lookup whose default
  state lives at index 0. The focus indicator is a separate `FocusRing` overlay,
  never baked into a state skin.
- `arenas.hpp`: `ResourceArena` (long-lived skins/text cache), `ScreenArena`
  (widget tree, reset on screen rebuild), and `FrameArena` (per-frame draw
  commands and scratch). `BumpArena::make` constructs heap-free types in place;
  `reset` rewinds without running destructors, which is safe because widget data
  owns no resources.
- `draw_list.hpp`: `DrawList` emits `DrawCommand`s (solid rect, icon, text) that
  reference generated `MaterialId` / `TextStyleId` handles; `DrawBatcher` groups
  consecutive same-state commands into `DrawBatch`es so a renderer issues one
  backend call per batch instead of one per widget. `renderer.hpp` declares the
  `Renderer` interface the SDL adapter implements.
- `input.hpp`: `InputRouter` routes pointer/keyboard events using stable ids,
  pointer capture, hover and focus state, and Tab focus traversal. It emits
  `UiAction`s through a bounded `CommandQueue` rather than per-widget callbacks.
- `resources.hpp`: `TextCache`, a bounded interning cache for UI text.

Tests in `app/desktop/tests/ui_core_tests.cpp` (CTest `desktop.ui`) cover flag
bitmasks, skin lookup and fallback, focus-ring geometry, arena allocate/reset
and lifetimes, draw-list emission and batching, container layout, state
resolution (hover/press/drag/disabled), pointer capture, focus/Tab, keyboard and
text routing, and the bounded text cache. The test target links `aus_desktop_ui`
but includes only the renderer-independent headers, so SDL leakage into the
widget layer fails the build.

### Desktop application layer

The functional UI builds on the foundation as a desktop application layer
(issue #7, delivered in three parts):

- `src/ui/sdl_renderer.*`: the SDL3 implementation of the `Renderer` interface.
  Filled and rounded rectangles are drawn with `SDL_RenderTexture9Grid` over the
  atlas's rounded-rect swatches (corners keep their radius while the centre
  stretches), text is rendered with SDL_ttf using per-`TextStyleId` font
  resolution and left/center/right alignment, and icons come from the
  `atlas.svg` sheet loaded once at startup through SDL3_image's `IMG_LoadSVG_IO`.
- `ui/color.hpp`: the single canonical `Color` type plus the `constexpr`
  `parse_hex_color` parser (`#RRGGBB`, `#RRGGBBAA`, with or without `#`;
  validated, returning `std::optional`). `ColorConverter<Target>` /
  `convert_into<Target>` is the conversion customization point; target layers
  specialize it next to their own API (the SDL specializations for `SDL_Color`
  and `SDL_FColor` live in `src/ui/sdl_color.hpp`), so `color.hpp` stays free of
  renderer dependencies.
- `ui/theme.*`: maps the generated light/dark `vars::kPalette` tokens to semantic
  roles (background, surface, primary, error, …) and exposes WCAG luminance and
  contrast-ratio helpers.
- `ui/widgets.*`: `Label`, `Button`, and `TextField` (masked single-line input
  with a placeholder), plus the composite `AccountRow` (issuer/label with
  UTF-8-safe truncation, grouped code, countdown material, Copy/Edit/Delete
  buttons) and the `countdown_material` frame mapper. Each keeps its text in a
  fixed internal buffer so widgets stay heap-free.
- `ui/app_model.*`: a headless `AppModel` that drives the vault and account
  flows — create / unlock / lock, the paged account list with issuer/label
  search, masked secrets with explicit reveal, TOTP codes refreshed from
  per-account `TotpRuntime` instances with a monotonic countdown ring,
  add/edit/delete screens whose invalid input keeps the draft and shows inline
  errors, the encrypted backup export/import flow, the auto-lock settings
  screen, the light/dark theme toggle, a generic focus-ring overlay,
  keyboard/mouse/wheel navigation, and inactivity auto-lock from any screen.
  Copying a code passes the raw code to an injected clipboard callback and is
  never logged or persisted. Auto-lock and lock clear session state. The backup
  flow asks the host for a file dialog through an injected launcher and consumes
  the result through `complete_file_dialog`; a generation guard ignores stale
  results after a lock, auto-lock, or navigation, and cancelling is not an
  error. It owns no SDL, so every flow is unit-testable without a window system.
- `src/ui/application.cpp`: the SDL host — window creation, the event loop that
  translates SDL events into `InputEvent`s (including wheel scrolling and Space),
  the per-frame pipeline (drain dialog results → auto-lock check → arrange →
  reset `FrameArena` → update → draw → batch → render → present), asset and
  vault path resolution, the clipboard adapter (`SDL_SetClipboardText` confined
  here, injected into `AppModel` as a callback), and the backup file-dialog
  adapter (`SDL_ShowSaveFileDialog` / `SDL_ShowOpenFileDialog` with an
  `.ausb` filter; the one in-flight request id is recorded in an atomic read
  by the callback — the model allows only one pending dialog — and results are
  parked on a mutex queue drained on the main thread, since the native callback
  may fire off-thread).

This completes the backup export/import UI, auto-lock settings, theme toggle,
and contrast polish (issue #8). The release checklist's manual failure-mode
walkthrough remains the only pending step for these flows.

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
  `assets/images/atlas.svg` plus `vars/atlas.hpp` with renderer-independent
  `MaterialId`s and source rectangles.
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
| Desktop UI foundation | `app/desktop/tests/ui_core_tests.cpp` | CTest `desktop.ui` |
| Desktop UI app layer | `app/desktop/tests/ui_app_tests.cpp` | CTest `desktop.ui.app` |
| SDL color conversion | `app/desktop/tests/sdl_color_tests.cpp` | CTest `desktop.ui.sdl_color` |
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
