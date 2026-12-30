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
  kept, binary catalog layout, broken translations rejected, and the
  underlined shortcut letters of the settings and chat window labels
  unique per window in every language.
- The C suites `tests/test_*.c` (one program each in `build/host/`): JSON
  parsing and building, WebSocket framing and reassembly, Gateway handshake
  and device-auth signature, chat, history and session-tree projections,
  character sets, transcript layout, style and view, configuration, TLS
  glue, credentials, keystore, DRBG, PNG encoding, update manifest,
  installer script generation, and the decision rules of the chat window
  (send queue, unsent messages across a restart per profile and chat
  (`test_chat_unsent`, #122), worker events, sidebar and its actions, unread markers,
  activity, chat titles, node LED, pop-up menu, window box, settings).
  Allocation-failure paths are injected where the code allocates.
- `test-node-results`: every JSON builder and node result frame is dumped
  and re-parsed by `scripts/check-json-builders.mjs` and
  `scripts/check-node-results.mjs`; with an installed OpenClaw Gateway
  (`OPENCLAW_DIST`) also against its own validators. Every PNG the encoder
  produced is inflated again (`scripts/check-png-roundtrip.mjs`).
- `test_chat_thumbs`: the figure marker (forged and cut markers
  are none, stripping for the clipboard), the preview cache's bounds and
  what it pushes out, drafts following their picture, image blocks of
  history pages (a picture-only message is shown, `[n images]`), the safe
  match with the history (consecutive picture-only messages, more or fewer
  candidates, unanswered and refused messages, another chat, no baseline,
  a chat started anew) and the figure lines of own, waiting and history
  entries; `test_transcript_layout` pins the figure rows (count, order,
  hit testing, incremental rewrap).
- `test_secret_field`: the masked Gateway token field (only mask
  characters in the gadget; typing in insert and replace mode, deletes,
  clear, paste into an empty or over the whole field; fail closed: a
  partial paste such as `*X` over `bc` of `abcd` is refused, never stored
  as `abXd`; text that came past the hook is taken over only whole, else
  wiped; in-place edits wipe what they leave; capacity).
- `test_chat_icons`: the attachment row's pixel art (three
  distinct 30 x 12 icons in exactly the four Workbench colours, using
  their width and height, the pressed state the complement in every
  pixel), the image height per screen (12 rows on hires PAL/NTSC so the
  16-pixel row stays, rows repeated on square pixels up to the row's
  room, 18 on an 800 x 600 RTG screen), the planar Intuition image data
  at 12, 18 and 24 rows for Workbench pens and for deep/RTG pens, the shortcut letter of a label,
  and the hover hints (target under the pointer, show, restore, a real
  status wins and is not hidden again, texts per button and state);
  `test_shot` pins the hotkeys window's row states.
- `test_image_decode`: zlib (stored, fixed, dynamic, checks, refusals),
  PNG of every colour type and depth with all filters against the formula
  they were made from, and libjpeg-made JPEGs (4:2:0 with restart
  markers, 4:2:2, 4:4:4, gray) against libjpeg's own decoding within 6
  levels; progressive, arithmetic, interlaced, truncated, corrupt, too
  large, no memory and cancelled are refused. Fixtures:
  `tests/gen_image_fixtures.py` (committed output `tests/image_fixtures.h`).
- `test_media_fetch`: only `media://inbound/` sources and safe message ids,
  the request with percent-encoding and without the token, the header
  line, and responses in pieces of 1 to 4096 bytes: sized and chunked
  bodies, redirects and every status but 200, other types and encodings,
  bounds and malformed answers.
- `test-attach-wire`: the `chat.send` frames that carry a screenshot, built
  by `test_chat_attach` exactly as the worker writes them (header, payload
  streamed in wire-buffer pieces and masked piece by piece), are unmasked
  and parsed by `scripts/check-attach-wire.mjs`: the attachment's base64
  must decode to exactly the PNG bytes, and the PNG must be a valid image of
  the announced size. With `OPENCLAW_DIST` the params must also pass the
  installed Gateway's own `chat.send` validator and attachment normalizer.
  Files are mixed in: each must be `"type":"file"` with its type,
  plain name, `"origin":"file"`, `sizeBytes` and exactly its bytes. With
  `OPENCLAW_DIST` the frames also go through the Gateway's own attachment
  parser (as `chat.send` calls it) in a fresh scratch state under /tmp,
  removed afterwards: every file must be stored with its name, type, size
  and bytes.
- `test_chat_file`: reading a file to attach against a fake file system
  (only regular files, size before memory, bounded pieces, a file that
  shrinks or grows while read is refused, nothing left open or held) and
  the status text after a drop or a requester choice (file names only);
  the requester's box for small AGA, interlaced, NTSC and RTG screens and
  for a size the user left it at, always fully on the screen.
- `test_chat_split`: the movable dividers: where a bar is grabbed,
  the pointer while hovering, the guide's erase/draw pairs during a drag,
  the least sizes and a room too small for them, one commit on release, a
  click without a move, the double-click reset (only for two clicks on one
  bar, not after a drag or a cancel), cancel and a lost drag, the weight
  pairs against layout.gadget's measured arithmetic (weights clamped to
  100, floor for the first pane; the chosen pair lands on the guide's
  pixel, at most 1 off on usual rooms), the least sizes on 800 x 600, a
  640 x 256 and a lores 320 x 256 AGA screen, and the per-resolution
  store's text (tolerant reading, eight entries, most recent first).
- `test_shot`: the screenshot flow. Since 0.9.37 it also covers the
  requester's three answers (Capture once with its options and no
  default changed, Apply ending without any capture step, Cancel), the
  settings item (requester at the limit or without a chat, Capture
  ignored there), each hotkey capturing its own mode with no delay and
  nothing hidden whatever the saved defaults or a one-off before, the key
  plan (rectangle first, a key equal to an earlier one or empty left
  off, the global switch) and the same-key rule.
- `test_config`: among the settings file rules, the three hotkey lines
  (`HOTKEY=` stays the rectangle's, `HOTKEYSCREEN=`, `HOTKEYWINDOW=`, an
  empty value switches one key off, a 0.9.36 file keeps its key) and
  Apply's line merge (only the first `SHOT=`, `SHOTDELAY=`, `SHOTHIDE=`
  replaced or appended, every other line byte for byte, bounded).
- `test-session-contract`: the sidebar's `sessions.*` requests, checked by
  `scripts/check-session-requests.mjs` (with `OPENCLAW_DIST`: required to
  pass the Gateway's compiled validators).
- `test-app-icon`: `AmiCrab.info` is rebuilt from `assets/icon/`, matches its
  pinned SHA-256 and its art reproduces the icon accepted on hardware.
- `test-release` (`tests/test_release_promotion.mjs`, `node --test`): the
  release trust key, Keychain release signing and the promotion of one
  signed archive + manifest (`scripts/release-sign.mjs`,
  `scripts/release-key.mjs`, `scripts/promote-release.mjs`,
  `tools/release-signer`). The login Keychain is never opened: the
  orchestration runs against a fake signer holding a fixture seed, the
  real Swift helper (macOS with `swiftc`) only against a disposable
  keychain file in a temporary directory, always on a copy of
  `oc_update_keys.h`. Checked: `init` creates the key once and enters only
  its public half, again a no-op, never a new key for a tree that trusts
  one, never another key, test keys from `build/` and all-zero refused;
  the trusted header compiles and `oc_update_trust_get` returns exactly
  that key; no release key file is accepted any more; `release` signs,
  checks and bundles a set that promotes and that AmiCrab's own
  `update-check` accepts, and fails closed without a trusted key, without
  or with another Keychain key, with wrong names, a bad signature, a
  changed stage or a helper that does not answer; the helper installs
  once, refuses other bytes, a second `init`, a wrong expected key and an
  oversized message, answers only a public key or a signature and leaves
  the user's keychain search list unchanged; bundle, verify and promote to
  three destinations with byte-identical results; refused: the QA
  test-build mark, an AmiCrab without the key, the test channel,
  build ≠ 0, another version, a changed archive, manifest or stage byte,
  a tampered set, reuse of a version's archive or manifest, a newer or
  unverifiable manifest at the destination, a missing destination; an
  older manifest is replaced and its archive kept.

- Online update: `test_update_manifest` (a valid manifest signed
  in the test with a fixed disposable seed; every single changed byte
  refused; another key, the other channel, a build without a key;
  malformed input: paths with `..`, a volume, a leading `/`, empty parts,
  duplicates, sizes, upper-case digests, CR, blanks, control bytes, text
  after the signature, the 8 KiB bound; versions and builds),
  `test_update_net` (URLs, user information refused, drawers, the three
  sources, redirects: GitHub only, https only, its hosts only, at most
  five; the exact credential-free request; the response parser:
  lengths, chunked, redirects, refusals, the hard limit),
  `test_lha` (level 0/1/2 headers, drawer headers, an Amiga comment after
  the name, every kind of escaping name, outside the drawer, duplicates,
  missing files, size mismatch, checksum, truncation, unknown methods and
  levels, the entry limit; `OC_LHA_REAL=<archive>` lists a real archive),
  `test_update_online` (the online file list, space, staging name, the LhA
  command line and its refusals, the restart record and the start-up
  decision, the settings file, the schedule, ignore and the
  never-downgrade rule) and `test_update` (also the online
  scope, the named record with its `S` mark, an unwritable mark undone,
  an interrupted swap rolled back with its uploads removed, a hostile
  record confined to the list, and mutual exclusion with the node's
  `app.update`). `build/host/update-check MANIFEST PUBHEX CHANNEL
  [ARCHIVE]` verifies a manifest and archive with the same C code (the
  cross-check of `scripts/update-manifest.mjs`).

### Gateway terminal (since 1.0.17)

`make test` also runs `test_term_screen` (the VT100/xterm screen: wrap,
scrollback and view, UTF-8 with split, wide, combining and invalid input,
cursor and erase, insert/delete, scroll regions, SGR with 16/256/direct
and colon colours, alternate screen, DEC graphics, tabs, title, dropped
OSC 52/DCS/APC/PM, the only replies DA and DSR, resize, damage for blit
scrolling, clipboard text, and 20 000 rounds of random bytes, sequences
and sizes that must keep every invariant), `test_term_input` (raw keys,
xterm sequences in normal and application mode with modifiers, the keys
that stay with the window, keymap text to UTF-8, filtered and bracketed
paste in pieces, ANSI colours on four Workbench pens and on 16 obtained
pens with the contrast rule), `test_term_proto` (request builders and
escaping, frame decoding with in-place data, token-free hello-ok, the
session link: lifecycle, refusal, exit, orphans, generations, independent
windows, lost connection without replay, pending bound, UTF-8 kept whole
in input chunks; the grant marker; since 1.0.18 the owner: the agent of
a session key read like the Gateway reads it, `agentId` in
`terminal.open`, windows of different agents and one without an agent on
one connection against the Gateway's real multi-agent refusal, a PTY
reported for another agent closed and refused), and `test-term-wire`: the
requests dumped by `test_term_proto` are re-parsed by Node and, with
`OPENCLAW_DIST=<installed openclaw>/dist`, validated by that Gateway's own
`terminal.*` and `device.scopes.*` parameter validators. Since 1.0.18 it
also checks that Gateway's method policy (all `terminal.*` need
`operator.admin`). It also resolves the owner of every dumped
`terminal.open` with the Gateway's own `createTerminalLaunchPolicy` under
multi-agent fixture configs (no default, default `main`, default `ops`).
Every open that names an agent must get exactly that agent; the open
without `agentId` must still get the `has no explicit owner` refusal.
Since 1.0.19 `test_term_screen` also covers the scrollback as a history
taken on demand through a counting test store: `openclaw status`-like
output with wrapped lines whose first line is still there far beyond 256
lines (and costs its text, not a row of cells), rollover at the capacity
with reused blocks, the reader's place while output arrives, a new
capacity while reading, the resize round trip with colours and blank
ends, the alternate screen, ED 2/RIS (kept) and ED 3 (released), two
screens, low memory down to none (lines reused, then lost, then growing
again), a pointer table that cannot grow, every byte given back, and a
fuzz run with a random memory budget. `test_term_input` checks the WCAG
contrast rule (cyan and white on grey made readable, every colour pair
readable or the best the palette has, bold, reverse, conceal) and the
Workbench, Light and Dark schemes on four pens and on a deep screen;
`test_config` the `TERMLINES=`/`TERMCOLOURS=` lines (defaults, lenient
parsing, round trip, the merge that keeps every other line). Since 1.0.20
`test_config` also checks the quit save of the window box: only `WINDOW=`
changes in each file, so the `ENV:` text keeps a used terminal choice and
the `ENVARC:` text the saved one; `test_app_options` the seven Settings
pages of `AUTOPREFS=`. `test_config_save` runs the Companion.prefs save
(`oc_config_save.c`) over an in-memory ENV:/ENVARC: pair with each step's
failure injected: Use never reads or touches ENVARC:; when ENV: fails after
ENVARC: was written, Save and both partial saves put ENVARC: back byte for
byte (removed again when it did not exist, never created by a partial
save); a `SetVar` that leaves ENV: half written or gone and a partial
ENVARC: write are put back as well; a failing put-back (of either file) is
reported as `ROLLBACK_FAILED`; an unreadable or oversized ENVARC:, and for
Use and Save alike an unreadable, oversized or transiently unreadable
ENV:, stop the save before any write or removal (a missing ENV: is
allowed). Its fake read has the real read's limit (a file of
capacity - 1 bytes is oversized), and a text that limit would refuse is
never written.
All of this is offline; nothing connects to a Gateway. `test_credstore`
covers `oc_credstore_rotate` (compare and swap) and `test_connect_auth` the
admin scope set signed in the v3 payload.

The windows themselves were proven on isolated FS-UAE systems (PAL
640x256 with four colours and a 16-bit Picasso96 screen) against a fixture
Gateway with a real local PTY; that internal proof is not part of the
release source. Since 1.0.18 that fixture has several agents (`main`,
`ops`, default `main`) with the owner rule of the installed Gateway, and
the chat runs in a session of `ops`: every PTY must belong to `ops`.
Since 1.0.19 a second internal proof drives the scrollback and colours
on the same two systems: 700 status-like records read back to their
first line, the reader's place, `Settings > Scrollback` and `Colours` by
real menu picks, resize, alternate screen, a second window, low memory,
ED 3, the settings in `ENV:`/`ENVARC:` and a restart; the contrast of
every test word is measured on the grabbed pixels. Since 1.0.20 that proof
expects the menu to change one window only (a second window opens with
the saved defaults, the files keep them) and a third internal proof drives
the Settings window's `Terminal` page by real clicks: two windows with
their own menu choices, Cancel, Use (`ENV:` only, kept over a restart of
AmiCrab, `ENVARC:` unchanged after quitting), a third window with the new
defaults while the first two keep theirs, `Restore defaults` in one window
only, Save, and a restart with the saved defaults. `TERMLOG=<file>` (proof hook, see ARCHITECTURE.md) logs the
windows' states and visible text for such proofs.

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

### Mandatory before every release: new installation and update

Both tests are required; neither replaces the other, and host or unit
tests replace neither (#129: a first pairing of the node failed although
every update with an existing pairing worked).

1. **Clean new installation.** Install into a drawer that holds no
   earlier installation, with no `OpenClaw.identity`, no credentials
   (`credentials.occr`, `*.credentials`), no `gateway-token`/`*.bind`
   and no node or chat prefs, and with no entry for this device on the
   Gateway. Type the Gateway details and token in Settings.
   - **Chat:** the first login waits for approval; after the owner
     approved it, the chat connects and a message goes out.
   - **Node:** `Start-OpenClawNode`; the node appears for approval with
     the token typed (not an empty one), is approved and shows as
     connected on the Gateway.
   - **Reconnection:** restart the Amiga (or AmiCrab and the node);
     both connect again with the stored pairing, without a new approval.
2. **Update with existing pairings.** Install the package over an
   installation of the previous release that has a paired chat and node:
   identity, credentials, prefs and the Gateway entries stay; chat and
   node connect without a new pairing, also after a restart.

Record for each test the package, the machine or emulator, and the
result of chat, node and reconnection separately.

## Rules

- A change that will be installed on hardware gets a new version number;
  bytes under an already published version never change.
- Report host, emulator and hardware evidence separately.
- Tests must never write identities, tokens or credentials into the
  repository or a package.
