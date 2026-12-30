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
- `app/desktop` requires `AUS_BUILD_TOTP=ON`. It links `TOTP` and SDL3,
  SDL3_ttf, and SDL3_image (from vcpkg).

## Desktop clean architecture

| Target | Source | Responsibility | Depends on |
| --- | --- | --- | --- |
| `aus_desktop_core` | `src/domain/`, `src/application/` (headers in `include/aus/desktop/`) | Domain types (`TotpAccount`, `TotpSettings`, `TotpAlgorithm`) and use cases (`generate_totp`) | TOTP C ABI only |
| `aus_desktop_ui` | `src/ui/` | SDL3 platform/window adaptor, rendering, themes, asset loading | `aus_desktop_core`, SDL3, generated `vars/*` headers |
| `Aus` | `src/main.cpp` | Composition root; calls `aus::desktop::ui::run()` | `aus_desktop_ui` |

Dependency rule: `core` never includes SDL headers or UI types. UI code calls
application use cases and translates results to presentation state. Platform
adapters stay in `ui`; future non-SDL adapters (other OS backends, tests, or
headless harnesses) can link `aus_desktop_core` directly.

`app/desktop/experimental/` holds older, incomplete prototypes and is not
compiled or installed. `app/web/`, `app/mobile/`, and `packages/` are reserved
for later platform targets and internal TypeScript packages.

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
- Live GitHub Project provisioning (documented in
  [GitHub Project setup](project/github-project.md)).
