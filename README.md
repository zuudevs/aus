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

## Using the desktop app

`Aus` stores everything in a single encrypted vault file under the per-user
application data directory. There is no account, server, or sync step.

- **Create or unlock the vault.** On first run, set a master password (entered
  twice). On later runs, unlock with that master password. The master password
  is the only key to the vault; it is never written to disk and cannot be
  recovered or reset.
- **Manage accounts.** Add an account with its issuer, label, Base32 secret,
  algorithm (SHA-1/SHA-256/SHA-512), digits (6–8), and period. Edit or delete
  accounts from the list, search by issuer or label, and copy a code to the
  clipboard. Secrets are masked by default.
- **Export a backup.** Open **Backup → Export backup**, choose a file, and set
  a backup password (entered twice). The backup is a separate encrypted
  container that holds all accounts and settings; it is protected by the backup
  password, not the master password.
- **Import a backup.** Open **Backup → Import backup**, choose a file, and enter
  the backup password. Aus decrypts and validates the backup before asking you
  to confirm that it will replace the current accounts and settings. A wrong
  password, corrupt file, or cancellation leaves the current vault untouched.
  Importing requires an unlocked vault and keeps the vault's master password.
- **Auto-lock.** Open **Auto-lock** to choose how long the vault stays unlocked
  after inactivity (1, 5, 15, or 30 minutes, or Never). The setting is stored in
  the vault and persists across sessions.
- **Theme.** The header button toggles between the light and dark themes; both
  meet WCAG AA text contrast.

### Recovery limitations

- Forgetting the **master password** means the vault and all its accounts are
  permanently unrecoverable. There is no recovery service, backdoor, or reset.
- Forgetting the **backup password** means that backup file is permanently
  unrecoverable.
- A backup can only restore into an unlocked vault and replaces the current
  accounts and settings; it does not change the master password.
- Keep at least one backup in a safe location. Backup files are only as safe as
  the backup password protecting them.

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
- [Measurement contract](docs/measurement-contract.md)

## License

No license file has been added to this repository yet.
