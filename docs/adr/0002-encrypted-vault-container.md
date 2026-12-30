# ADR 0002: Encrypted vault container and storage model

- Status: Accepted
- Date: 2026-12-30
- Deciders: project maintainers

## Context

`aus` stores TOTP accounts locally and must protect their secrets at rest
without a server ([ADR 0001](0001-local-first.md)). The vault needs:

- password-based key derivation that is expensive to brute-force;
- authenticated encryption so wrong passwords, tampering, and truncation are
  detected before any payload is trusted;
- a versioned, fixed binary format that fails closed on unknown versions;
- bounded input handling so a corrupted header cannot trigger unbounded memory
  allocation;
- atomic replacement so an interrupted save cannot corrupt an existing vault;
- best-effort wiping of keys and plaintext secrets when the vault is locked.

## Decision

### Container format

Vault files use the `AUSV` magic; encrypted backups use the same layout with
the `AUSB` magic. All integer fields are unsigned little-endian. The header is
76 bytes and is followed by the ciphertext, including its 16-byte Poly1305 tag.

| Offset | Size | Field | Value |
| --- | --- | --- | --- |
| 0 | 4 | Magic | `AUSV` (vault) or `AUSB` (backup) |
| 4 | 2 | Format version | `1` |
| 6 | 2 | KDF id | `1` = Argon2id13 |
| 8 | 2 | Cipher id | `1` = XChaCha20-Poly1305 IETF |
| 10 | 2 | Reserved | `0` |
| 12 | 8 | Opslimit | Argon2id iterations parameter |
| 20 | 8 | Memlimit | Argon2id memory parameter in bytes |
| 28 | 16 | Salt | Random per vault or per backup export |
| 44 | 24 | Nonce | Fresh random nonce per encryption |
| 68 | 8 | Ciphertext length | Includes the 16-byte authentication tag |

The entire 76-byte header is passed as associated data (AAD) to
XChaCha20-Poly1305. Magic, version, algorithm ids, reserved value, and KDF
bounds are validated before key derivation; any valid-looking header change
fails authentication. Containers must be between the header size and 64 MiB.

### Key derivation and encryption

- Keys are derived with Argon2id13 using a 16-byte random salt stored in the
  header. The default parameters are libsodium's `INTERACTIVE` opslimit and
  memlimit constants. Headers are rejected before derivation unless
  opslimit is within libsodium bounds and at most 10, and memlimit is within
  libsodium bounds and at most 1 GiB.
- Each encryption uses a fresh 24-byte random nonce and a 32-byte key.
- Plaintext is a versioned JSON payload encoded with `yyjson` using a
  zeroing allocator. Payload version `1` contains `version`, `settings`
  (`auto_lock_seconds`), and `accounts` (id, issuer, label, base64 secret,
  algorithm, digits, period).
- Payload limits are enforced during codec handling: at most 10,000 accounts,
  4,096 bytes per text field, 64 bytes per secret, 6-8 digits, a non-zero
  period, and an auto-lock timeout of at most 7 days. Unknown payload and
  container versions fail closed.

### Storage and lifecycle

- The planned per-user vault path is `%LOCALAPPDATA%\Aus\vault.aus`. The core
  takes an explicit path so tests and future platform adapters control
  placement.
- Writes go to `<vault>.tmp` in the same directory and replace the destination
  with `MoveFileExW(MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)` on
  Windows (rename elsewhere). A failed write removes the temporary file and
  leaves the existing vault untouched. Tests can inject a failure after the
  temporary file is written.
- `VaultService` has three states: `Empty`, `Locked`, and `Unlocked`. A wrong
  password, tampered container, truncation, or unsupported version leaves the
  service locked and the vault file unchanged.
- Locking drops the derived key (`SecureBytes`, which uses `sodium_memzero`)
  and clears the in-memory account list, including each account's secret
  buffer. Unlocking requires the master password again.
- Auto-lock uses an injectable `std::chrono::steady_clock` source. A timeout of
  zero disables auto-lock. A backwards clock jump resets the idle baseline
  instead of locking immediately.
- Backup export requires an unlocked vault, a non-empty backup password, and a
  matching confirmation. Each export derives a key from the backup password
  with a new random salt and obtains a fresh nonce from `seal_container`,
  writing an `AUSB` container atomically. The backup password is independent of
  the master password.
- Backup import decrypts and validates the container and payload before any
  vault mutation. A valid import is committed through `VaultService::commit`,
  which re-encrypts the replacement data under the current vault key and
  replaces the vault file atomically; failures leave memory and disk unchanged.

### Threat model and limitations

- Protects secrets at rest against offline inspection or theft of the vault
  file, assuming a strong master password.
- Does not protect data while the vault is unlocked against malware, memory
  inspection, keyloggers, screen capture, or clipboard capture.
- There is no password recovery: losing the master password loses the data.
- AEAD detects tampering and truncation, but without a trusted monotonic
  counter an attacker with write access can replace the file with an older
  valid vault snapshot (rollback). This is accepted for the local-first MVP.
- Metadata visible in the header includes format version, KDF parameters,
  salt, nonce, and approximate payload size. The container kind is visible via
  its magic.
- Zeroization is best-effort in a general-purpose C++ runtime; copies outside
  `SecureBytes` (for example allocator internals or crash dumps) cannot be
  guaranteed to be wiped.

## Consequences

- Vault and backup formats share one audited codec and container implementation
  while remaining distinguishable by magic and kind validation.
- Changing the container or payload format requires a new version id and a
  migration path; version 1 readers reject unknown versions without modifying
  the file.
- KDF cost can be tuned per container by raising parameters within the
  validated limits, without changing the file format.
