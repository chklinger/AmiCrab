# Testing

Everything here runs from the source drawer with the tools named in
[BUILDING.md](BUILDING.md). Each kind of evidence is named for what it is: a
host test is not a test on an Amiga, and a test on an emulator does not
replace one on real hardware.

| Level | What runs | Where |
|---|---|---|
| Host unit tests | the portable core, strict C89, also with ASan/UBSan | macOS or Linux |
| m68k unit tests | the same suites plus Amiga glue, built with vbcc | any Amiga or emulator, AmigaOS 3.x, 68020+ |
| Package acceptance | the Workbench package | AmigaOS 3.x |

## 1. Host unit tests

```sh
make test           # everything below
make test-sanitize  # the C suites again with AddressSanitizer and
                    # UndefinedBehaviorSanitizer
```

`make test` runs, in this order:

- `version-check` (`tests/check_version.sh`): one version definition in
  `include/openclaw/oc_version.h`, `@VERSION@`/`@DATE@` placeholders in the
  package texts, no literal current version in the documentation, a
  changelog entry for the version, the installer and uninstaller file lists
  (including `AmiCrab.guide`), file names short enough for the native LhA,
  and structural rules of the chat window code.
- `catalog-check` (`scripts/catalog.py check`, `tests/test_catalog.py`):
  generated message ids current, German catalog complete, placeholders
  kept, binary catalog layout, broken translations rejected.
- The C suites `tests/test_*.c` (one program each in `build/host/`): JSON
  parsing and building, WebSocket framing and reassembly, Gateway handshake
  and device-auth signature, chat, history and session-tree projections,
  character sets, transcript layout, style and view, configuration, TLS
  glue, credentials, keystore, DRBG, PNG encoding, update manifest,
  installer script generation, and the decision rules of the chat window
  (send queue, worker events, sidebar and its actions, unread markers,
  activity, chat titles, node LED, pop-up menu, window box, settings).
  Allocation-failure paths are injected where the code allocates.
- `test-node-results`: every JSON builder and node result frame is dumped
  and re-parsed by `scripts/check-json-builders.mjs` and
  `scripts/check-node-results.mjs`; with an installed OpenClaw Gateway
  (`OPENCLAW_DIST`) also against its own validators. Every PNG the encoder
  produced is inflated again (`scripts/check-png-roundtrip.mjs`).
- `test-session-contract`: the sidebar's `sessions.*` requests, checked by
  `scripts/check-session-requests.mjs` (with `OPENCLAW_DIST`: required to
  pass the Gateway's compiled validators).
- `test-app-icon`: `AmiCrab.info` is rebuilt from `assets/icon/`, matches its
  pinned SHA-256 and its art reproduces the icon accepted on hardware.

## 2. m68k unit tests

```sh
make amiga-test
```

builds the m68k runners in `build/amiga/` (`test_update`, `test_install`,
`test_chat`, `test_session_archive`, `test_crypto`, `test_keystore`,
`test_worker_amiga`, `test_entropy_amiga`, `test_node_platform_amiga`, …;
see the `amiga-test` target). Copy them to an Amiga and run each from a
Shell with a stack of at least 65536 bytes; each prints its result and
exits with RC 0 on success. They need no network and no Gateway.
`test_node_platform_amiga` optionally takes a path for a screenshot file.

## 3. Package acceptance

On AmigaOS 3.x with the staged or released Workbench package:

1. Install with the Commodore Installer (double-click `Install`) into a
   drawer whose name contains a space, e.g. `Work:My Tools`; AmiCrab ends
   up in `Work:My Tools/AmiCrab`. Install again with
   `Execute Install-AmiCrab "Work:CLI Tools/Ami Crab"`.
2. Double-click `AmiCrab` in the installed drawer: the window
   "AmiCrab - an OpenClaw Companion for AmigaOS" opens.
3. **Project → About AmiCrab … → Open guide …** opens `AmiCrab.guide`; with
   German as preferred language in Prefs/Locale the window is German and
   the button opens `Help/deutsch/AmiCrab.guide`.
4. Install again into the same drawer: identity, credentials, node prefs
   and your own files stay unchanged; an `OpenClaw.guide` of an earlier
   version is removed.
5. `Execute Start-OpenClawNode` / `Stop-OpenClawNode` in the drawer start
   and stop the node; `Execute Uninstall-AmiCrab` removes only AmiCrab's
   files from that drawer.

On real hardware also check pairing, chat, session list, settings and
reconnect after a Gateway or network interruption.

## Rules

- A change that will be installed on hardware gets a new version number;
  bytes under an already published version never change.
- Report host, emulator and hardware evidence separately.
- Tests must never write identities, tokens or credentials into the
  repository or a package.
