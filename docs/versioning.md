# Versioning

`aus` ships two independently versioned artifacts. The repository root and
`vcpkg.json` are not release artifacts.

| Artifact | Version file | Tag | Release workflow output |
| --- | --- | --- | --- |
| TOTP core (`libs/totp`) and `@zuudevs/totp` | `libs/totp/VERSION` | `totp-vX.Y.Z` | Native library, `totp.wasm`, npm tarball |
| Desktop app (`app/desktop`) | `app/desktop/VERSION` | `desktop-vX.Y.Z` | `Aus-<version>-windows-x64.zip` |

Both version files contain a SemVer `MAJOR.MINOR.PATCH` string with no `v`
prefix. `vcpkg.json` stays at `0.0.0`; internal TypeScript packages added under
`packages/` later must be `"private": true` with version `0.0.0`.

## TOTP core and `@zuudevs/totp`

- `libs/totp/VERSION` and `libs/totp/bindings/js/package.json` must always match
  (lockstep). CMake fails at configure time and `tools/version/check.py` fails
  in CI when they drift.
- `libs/totp/ABI_VERSION` is a separate positive integer describing the C ABI
  and the fixed `TOTPSlot` layout. Bump it for any incompatible change to
  exported function signatures, symbol names, `GetLinearMemorySize()`, or slot
  byte offsets. It does not have to change for compatible releases.
- Native shared library `SOVERSION` is taken from `ABI_VERSION`, so the
  library is installed as `totp.dll` on Windows and `libtotp.so.<ABI>` on ELF
  platforms.
- The JavaScript package version tracks `VERSION` exactly; the binding
  validates the ABI at runtime through `TOTP_ABI_VERSION` exported from
  `src/version.js`.

### Generated version files

CMake generates both headers into the build tree:

- `build/<preset>/libs/totp/include/totp/version.hpp`
- `build/<preset>/app/desktop/include/aus/desktop/version.hpp`

and two gitignored files for the JavaScript package:

- `libs/totp/bindings/js/src/version.js`
- `libs/totp/bindings/js/src/wasm/totp.wasm`

Never edit generated copies. Edit `VERSION`, `ABI_VERSION`, or the `*.in`
templates instead.

### C++ macros

`<totp/version.hpp>` provides:

```cpp
#define TOTP_VERSION_MAJOR 0
#define TOTP_VERSION_MINOR 1
#define TOTP_VERSION_PATCH 0
#define TOTP_VERSION_STRING "0.1.0"

#define TOTP_MAKE_VERSION(major, minor, patch) \
    (((major) << 16) | ((minor) << 8) | (patch))
#define TOTP_VERSION_CHECK(major, minor, patch) \
    TOTP_MAKE_VERSION((major), (minor), (patch))
#define TOTP_VERSION TOTP_MAKE_VERSION( \
    TOTP_VERSION_MAJOR, TOTP_VERSION_MINOR, TOTP_VERSION_PATCH)
#define TOTP_ABI_VERSION 1
```

Use `TOTP_VERSION_CHECK(...)` for compile-time minimum-version gates instead of
comparing raw version numbers. The old ad-hoc `#if TOTP >= 20261221` guards
were removed; features are always compiled in the current source tree.

The desktop header follows the same pattern with the `AUS_DESKTOP_` prefix:
`AUS_DESKTOP_VERSION_MAJOR/MINOR/PATCH`, `AUS_DESKTOP_VERSION_STRING`,
`AUS_DESKTOP_MAKE_VERSION`, `AUS_DESKTOP_VERSION_CHECK`, and
`AUS_DESKTOP_VERSION`.

## Release tags

- TOTP: `totp-v0.1.0` must match `libs/totp/VERSION`.
- Desktop: `desktop-v0.1.0` must match `app/desktop/VERSION`.

The tag check is enforced by `tools/version/check.py --tag <tag>` in the package
workflow before building. Pushing a matching tag builds artifacts, publishes the
npm package to GitHub Packages (TOTP), and attaches the artifacts to a GitHub
release. `workflow_dispatch` builds artifacts without publishing a release.

## How to cut a release

1. Decide which artifact changed: TOTP, desktop, or both.
2. Bump `libs/totp/VERSION` (and `ABI_VERSION` only for breaking ABI changes;
   update `package.json` to the same version) and/or `app/desktop/VERSION`.
3. Run `python tools/version/check.py` and the relevant workflow presets.
4. Merge through a green `ci-gate` pull request.
5. Tag the merge commit with the matching `totp-vX.Y.Z` or `desktop-vX.Y.Z` tag
   and push the tag. Follow the [release checklist](release/checklist.md).

## Enforcement points

- CMake configure: validates SemVer/ABI syntax and TOTP/package lockstep.
- `tools/version/check.py` (CI `python` job and package workflow): validates all
  version files and release tags; unit tests cover mismatch and malformed
  inputs.
- JS `tests/version.test.js`: validates the generated `TOTP_CORE_VERSION` and
  `TOTP_ABI_VERSION` and checks `package.json` equality.
- C++ tests (`totp_test.cpp`, `core_tests.cpp`): `static_assert` the version
  macro consistency and minimum versions.
