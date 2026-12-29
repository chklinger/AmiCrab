# Development notes

AmiCrab is a native AmigaOS client for OpenClaw. It connects to a real
Gateway in two roles: as an operator UI (the ReAction chat program `AmiCrab`)
and as a paired background node (`OpenClawNode`, started and stopped through
`OpenClawStart`). The node serves bounded device, file, command and screenshot
operations; the chat program provides chat, sessions, cancellation,
iconification, pairing retry and persistent device-token authentication.

## Where to look

- [docs/BUILDING.md](docs/BUILDING.md): host tests, cross build, native amake build, packaging
- [docs/TESTING.md](docs/TESTING.md): what the tests cover and how to run them
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): programs, modules and protocols
- [docs/RELEASE.md](docs/RELEASE.md): versioning and release checklist
- [CHANGELOG.md](CHANGELOG.md): changes per version

## Day-to-day commands

```sh
make test              # version check, catalogs, unit tests, icon
make test-sanitize     # unit tests with ASan + UBSan
make amiga amiga-test  # m68k programs and unit-test runners (vbcc)
node scripts/gen-amake.mjs --check   # native amake files still match the Makefile
```

The current version is maintained only in `include/openclaw/oc_version.h`.
Package texts use the placeholders `@VERSION@` and `@DATE@`; documentation
names a version only where it explains history (changelog, update hints).
`make version-check` enforces both.

## Security notes

An enabled `wss://` profile requires the AmiSSL 5 runtime and an explicit
SHA-256 certificate fingerprint. The fingerprint is checked before the HTTP
upgrade or any OpenClaw credential is sent; a missing or different
fingerprint fails closed and never falls back to plaintext. Plain `ws://`
remains available for trusted LAN profiles.

`oc_connect_auth` signs the canonical v3 device-auth payload with the Ed25519
identity and emits the bounded `connect` request JSON for a decoded
challenge, with temporaries wiped and short buffers rejected.

The WebSocket layer is an incremental message reader: it reassembles
fragmented messages (control frames may arrive between fragments), accepts
16- and 64-bit lengths, streams payload bytes straight into caller storage so
a message may be far larger than the socket buffer, and reports a message
above its capacity as discarded while the connection stays usable. The chat
worker reassembles up to 256 KiB per message, the node up to 64 KiB.

`oc_keystore` persists the 32-byte identity seed in a checksummed, versioned
70-byte file written via a sibling `.tmp` file and a rename that never
replaces an existing identity (matching AmigaOS rename semantics on POSIX
hosts by re-checking the target before the rename). Load-or-create takes an
injected random source, refuses to create a file when randomness fails, and
wipes temporary seed buffers.

The online update trusts only a signed manifest
(`oc_update_manifest`: Ed25519 over every field, the key id and channel of
the build's one key, no unsigned fallback) and an archive with exactly the
signed size and SHA-256 whose table stays inside its drawer. Release
builds hold only the release key (its private half stays in the build
machine's Keychain, docs/RELEASE.md), internal test builds only a
disposable key under `build/`; the package stager refuses test builds. It never sends a credential and
follows redirects only for GitHub, only over https.

The package never contains an identity, a token, credentials or a Gateway
address. It does not include the licensed Commodore Installer; the Install
icon names just `Installer`, which Workbench finds through its command path
(`SYS:System/Installer` on AmigaOS 3.2, `C:Installer` on earlier or updated
systems).
