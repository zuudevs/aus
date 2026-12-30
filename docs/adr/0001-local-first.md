# ADR 0001: Local-first vault model

- Status: Accepted
- Date: 2026-12-30
- Deciders: project maintainers

## Context

`aus` is an authenticator. Users expect their TOTP secrets to remain under
their control, work without network connectivity, and stay usable if a hosted
service disappears. At the same time, future versions may want optional
synchronization between devices.

The desktop application is the first platform; web and mobile targets are
deferred but repository structure should leave room for them. The MVP must be
able to back up and restore a vault safely even with no server.

## Decision

1. The vault is stored locally as a client-encrypted container. Encryption,
   decryption, and TOTP generation happen on the client.
2. No server is required for any core flow: unlock, account management, TOTP
   generation, and encrypted backup export/import.
3. Encrypted backup export and import are in scope for the first functional
   release (MVP). Backups use authenticated encryption with a user-supplied
   password and a versioned container format.
4. Server-based sync, multi-device merge, and remote accounts are deferred. If
   sync is added later, the server may only receive and store the encrypted
   vault blob; it never receives plaintext secrets, derived keys, or TOTP codes.
   TOTP codes are always computed on the client.
5. QR code import and non-desktop platforms are deferred; structural
   placeholders (`app/web`, `app/mobile`, `packages`) may exist without shipping
   code.

## Consequences

- Positive: offline operation, small attack surface, no server trust
  requirement, user-controlled backups.
- Positive: the TOTP core remains usable as a native library and as WASM in the
  browser binding with identical semantics.
- Negative: users are responsible for protecting their master password and
  backup files; there is no password recovery service.
- Negative: cross-device synchronization needs an explicit future design for
  conflict resolution and key handling.
- The domain/application layer must not depend on network or UI frameworks, so
  a future sync or backup format can be added behind application interfaces.
