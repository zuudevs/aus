# aus

`aus` is a local-first authenticator workspace. It contains a freestanding
TOTP core library with native and WebAssembly targets, a JavaScript binding, and
the early Windows desktop application shell. Everything runs locally; nothing
is sent to a server.

The Phase 1 foundation is complete and verified in CI: build, versioning,
design-token code generation, tests, CI, and release packaging are in place.
Vault encryption, unlock, account management, encrypted backup import/export,
and the functional desktop UI are the Phase 2 milestone. See the
[acceptance matrix](docs/release/acceptance-matrix.md) for the MVP scope.

## Repository layout

| Path | Purpose |
| --- | --- |
| `libs/totp/` | TOTP core (Base32, SHA-1/256/512, HMAC, TOTP), C++ tests, `VERSION` and `ABI_VERSION` |
| `libs/totp/bindings/js/` | `@zuudevs/totp` JavaScript binding and conformance/benchmark tests |
| `app/desktop/` | Windows desktop application: `aus_desktop_core`, `aus_desktop_ui`, `Aus` executable |
| `app/web/`, `app/mobile/` | Reserved for future platform targets |
| `design/tokens/` | Source design tokens (colors, spacing, rounded, typography, motion) |
| `design/prototypes/` | Static desktop, web, and mobile prototypes (not part of the build) |
| `tools/` | Deterministic code generators and version validation scripts |
| `cmake/modules/` | CMake options, clang-format and clang-tidy integration |
| `docs/` | Architecture, versioning, ADRs, release policy, project workflow |

## Requirements

- Windows x64 for the desktop target
- CMake 4.4.4+, Ninja, Clang 23 (native and `wasm32-unknown-unknown`)
- `VCPKG_ROOT` pointing at a bootstrapped vcpkg checkout (desktop only)
- Node.js 24+ (JavaScript binding tests and benchmarks)
- Python 3.12+ with `pip install -r requirements.txt` (desktop code generation and tooling tests)

## Quick start

TOTP core and JavaScript binding:

```powershell
cmake --workflow --preset workflow-totp-native-debug-x64
cmake --workflow --preset workflow-totp-wasm-release
cd libs/totp/bindings/js
node --test tests/totp.test.js tests/version.test.js
```

Desktop (Debug or Release):

```powershell
python -m pip install -r requirements.txt
cmake --workflow --preset workflow-desktop-debug-x64
# run: build/desktop-debug-x64/app/desktop/Aus.exe
```

Tooling and version checks:

```powershell
python tools/version/check.py
python -m unittest discover -s tools -t . -p "test_*.py"
```

## Presets

| Configure/build/test preset | Purpose |
| --- | --- |
| `totp-native-debug-x64`, `totp-native-release-x64` | Native TOTP shared library and CTest suite |
| `totp-wasm-debug`, `totp-wasm-release` | `totp.wasm` for the JavaScript binding |
| `desktop-debug-x64`, `desktop-release-x64` | Desktop application, generated tokens/assets, CTest suite |

Each preset also has a `workflow-<preset>` workflow preset that configures,
builds, and (where applicable) runs tests in one command. `totp-native-*`
presets do not use vcpkg; desktop presets do. `experimental/` is excluded from
the build.

## Documentation

- [Architecture](docs/architecture.md)
- [Versioning](docs/versioning.md)
- [ADR 0001: local-first vault model](docs/adr/0001-local-first.md)
- [ADR 0002: encrypted vault container and storage model](docs/adr/0002-encrypted-vault-container.md)
- [Release acceptance matrix](docs/release/acceptance-matrix.md)
- [Severity and release gates](docs/release/severity-and-gates.md)
- [Release checklist](docs/release/checklist.md)
- [GitHub delivery project](docs/project/github-project.md)
- [Performance measurement policy](docs/performance.md)

## License

No license file has been added to this repository yet.
