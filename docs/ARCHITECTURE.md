# AmiCrab - Architecture

This document describes the native AmigaOS 3.x/m68k client in this source
tree: its three programs, the process and worker model, the Gateway
protocol, files and preferences, and a map of every module in `src/`. Every
statement is derived from the sources in `src/` and `include/openclaw/`;
where this text and the code disagree, the code wins. Version numbers below
mark when a behaviour was introduced.

## Components

| Component | Binary / file | Role |
|---|---|---|
| Chat application | `AmiCrab` with its tool icon `AmiCrab.info` (`src/openclaw_app.c`; named `OpenClaw` up to 0.9.21) | Workbench-launchable ReAction GUI: transcript, composer, session sidebar, Settings window, pairing, menus, clipboard. Sets a 64 KiB minimum stack itself (`__stack`) for starts without the icon. |
| Background node | `OpenClawNode` (`src/openclaw_node.c`) | Headless Gateway node serving the `node.invoke` command surface (files, shell, screenshots, hash, self-update). Logs to `T:OpenClawNode.log`. Never creates an identity. |
| Launcher | `OpenClawStart` (`src/openclaw_start.c`) | Detached process starter/controller: `START`, `STOP`, `STATUS`, `RESTART [DELAY=s] [CONFIRM=s UPDATEDIR=drawer]`, and (0.9.22) `SETUP [DRAWER=] [EXEC=SAFE|TRUSTED]`, which writes the drawer-specific scripts (`oc_install`), sets the package protection bits and sets the trust mode in `OpenClawNode.prefs` without touching its other lines. Starts the node via `CreateNewProc()` with NIL: streams, no console task, `pr_WindowPtr = -1`, a CLI structure, and a 64 KiB stack; refuses a second instance; `STOP` sends CTRL-C. `RESTART` drives the post-`app.update` swap and rollback watchdog. |
| Drawer scripts | `Start-OpenClawNode`, `Stop-OpenClawNode`, `Uninstall-AmiCrab`, generated per installation by `OpenClawStart SETUP` (`src/oc_install.c`) | Shell wrappers around `OpenClawStart` with the quoted absolute paths of the chosen drawer; the uninstaller removes only the files AmiCrab installs or creates there. Not package files. |
| Installer | `packaging/workbench/Install` (Commodore Installer script), `Install-AmiCrab` (plain AmigaDOS copy script) | Fresh install and update: the Commodore Installer creates `AmiCrab` in the drawer the user picks (proposed `SYS:Tools`) or updates a picked installation in place; the Shell installer takes the full drawer (default `SYS:Tools/AmiCrab`). Any volume, spaces allowed; both run `OpenClawStart SETUP`. Asks for the node trust mode at Average/Expert level, offers a no-write simulation (pretend mode), preserves identity, credentials, tokens, and `OpenClawNode.prefs`. The licensed `Installer` executable is not shipped; `SYS:System/Installer` is used. |

The portable core (strict C89, no allocation in the protocol paths) is shared
between the chat application, the node, and the host test suite. Ed25519 and
SHA-512 primitives come from vendored Monocypher (built separately as C99,
see `src/oc_identity.c`).

## Process and worker model

The GUI never blocks on the network. All Gateway I/O runs in a separately
created Amiga worker process (`oc_worker` defines a portable
controller/worker protocol: exactly one STARTED event, any number of
PROGRESS events, one terminal event; `oc_worker_amiga` implements it with a
64 KiB worker stack, `OC_AMIGA_WORKER_STACK_SIZE`). One worker command runs
at a time, but since the responsive-send change a `chat.send` command ends with
the Gateway's acknowledgement (bounded by `OC_CHAT_OUTBOX_ACK_TIMEOUT_S`,
60 s), so commands stay short. Jobs are cancellable (Cancel button / CTRL-C
semantics inside the worker).

Sending (`oc_chat_outbox`, portable and host-tested): the window keeps every
message from Senden until its run ended, as a FIFO per chat (4 per chat, 8 in
total, 4 KiB UTF-8 each, fixed storage). States: QUEUED ("Du (wartet)"),
SENDING, WAITING ("Nachricht angekommen - warte auf Antwort"), UNCERTAIN (no
ACK in time, link lost, or no run activity for
`OC_CHAT_OUTBOX_REPLY_TIMEOUT_S` = 600 s), HELD (never written, Gateway
unreachable three times). Since #122 a chat's next message
goes out as soon as no message of that chat is SENDING and no older one is
still unwritten, also while its earlier reply runs (WAITING) or an earlier
message is UNCERTAIN, as in the WebChat: messages are written one at a time
and in order, and the Gateway decides when it handles them. An UNCERTAIN
message is never resent; a late ACK/event resolves it or the user releases
it with Abbrechen (chat.abort for that run, then forgotten). The worker tracks the
runs it wrote in `oc_chat_run_table` and routes their events from any chat
(`oc_chat_decode_event_any`), idle or during another command, as
`OC_CHAT_AMIGA_STAGE_RUN`; a late ACK is matched by its still-unanswered
request id on the same connection (ids restart per connection, so pending ids
are dropped when it closes). Only the open chat's run draws live text.
Abbrechen is scoped to the open chat and only stops (#122): the oldest
acknowledged run (chat.abort; a second press while that abort is under way
does nothing), else the running SEND, else the oldest UNCERTAIN message
(release). It never returns a message to the composer and never touches the
draft. `Edit > Unsent message to input` (`OC_APP_MENU_UNSENT_TO_INPUT`; before
#122 this was Abbrechen on a HELD message) returns the open chat's oldest
HELD message to the composer only when the composer is empty (line breaks
alone count as empty) and its attachments fit the draft (never more than
four, never merged, #82), and only drops it from the queue once the composer
was read back holding exactly that text; with text in the composer it
refuses (`MSG_UNSENT_KEPT_INPUT`), and an unreadable composer, a failed
conversion or text that did not arrive intact keep the message held
(`MSG_UNSENT_KEPT_ERROR`, composer as before). Nothing is sent
automatically.

Unsent messages across a restart (`src/oc_chat_unsent.c`, declared in
`oc_chat_send.h`, host-tested in `tests/test_chat_unsent.c`): at exit every
message the Gateway has not confirmed (QUEUED, HELD, SENDING, UNCERTAIN
without any receipt) is written with its attachments to one of 24 files
`T:AmiCrabUnsent.<n>`, through `T:AmiCrabUnsent.<n>.tmp` and a rename to a
name that does not exist, with a SHA-256 over the record. The save runs when
the quit is asked for, before anything is shut down; when it fails (no
memory, all 24 names in use, T: full or not writable) the window stays open
with `MSG_UNSENT_SAVE_FAILED` and Quit retries (a watchdog's quit wish at
most every 10 s). Each record is claimed by one process through an
exclusive lock on `T:AmiCrabUnsent.<n>.own`, taken before it is read or
written: a second AmiCrab leaves records the first holds alone (it keeps
working and saves its own messages under other names), so no message is
restored, and sent, twice. New messages get their FIFO order only under the
order lock `T:AmiCrabUnsent.order.own` (while another AmiCrab saves, the
save fails and Quit retries), so two messages never share one order. Two
records of one order count as one message (a crash twin) only when both
checksums hold and chat, text and attachments are the same; a damaged
record is never removed and never removes an intact one, and its "may have
been written" still makes the intact message `maybe_written`. Limits: the
records live in RAM (T:) until restored, sent, taken or a reboot; at most
24 records of 4 attachments each; checking a twin streams it without
allocating; damaged records stay on T: until a reboot. Before a restored message is written, its record
is rewritten as maybe written or removed; when neither works the message is
not written (`MSG_UNSENT_RECORD_STUCK`). Each record carries the
profile scope (`oc_app_last_chat_scope`) and is restored only into the same
profile, at start and after a profile switch, as a HELD message of its chat
(`restored`; one that may have been written also `maybe_written`), with its
attachments as their own QUEUED group (`oc_chat_attach_restore`, never a
draft). An automatic retry after a reconnect never sends a restored
message; the chat's Senden does. A `maybe_written` message is never sent
again and holds no queue. Records that do not fit stay on disk for the next
start; another profile's records are never touched. A restored message's
file is removed as soon as the message leaves the outbox and rewritten as
maybe written when it is being sent, so a crash never offers it again as
unsent. A profile switch with only QUEUED/HELD messages parks them under the
old profile (`oc_chat_unsent_park`) instead of refusing the switch. T: keeps
private text off durable storage, as for the composer draft; the files hold
no token or credential, and only counts are logged.

The chat GUI feeds real input events (RAWKEY, MOUSEMOVE, paired with
`timer.device` EClock reads) into a fail-closed entropy collector
(`oc_entropy`: rolling 32-byte SHA-256 pool, 256-bit readiness target,
stuck-source detection). A missing device identity is created only after
256 bits have been credited; collector output is mixed into every job's
DRBG (`oc_drbg`, a SHA-256 hash-chain generator for WebSocket keys and
masks). The node never creates an identity; it loads the one the chat
created and exits with a logged error if it is missing or corrupt.

The node is a single long-running process started detached by
`OpenClawStart`/`Start-OpenClawNode`. It reconnects with capped exponential
backoff (2 s doubling to a 60 s cap, `NODE_BACKOFF_MIN_S`/`NODE_BACKOFF_MAX_S`;
a rejected login raises the floor to 15 s, `NODE_REJECTED_BACKOFF_S`), ends
the WebSocket with close code 1001 on CTRL-C, keeps `node.invoke` idempotency
records across reconnects, and logs status lines (without message content) to
`T:OpenClawNode.log` (bounded at 32 KiB, not truncated at start).

Device name (0.9.13): the node announces `DEVICENAME=` from its own
`<program drawer>/OpenClawNode.prefs` as `client.displayName` and re-reads
only that key before every login and on CTRL-F. The chat sends CTRL-F to the
`OpenClaw Node` process after it saved a changed name, but only when the
node's published status reports version 0.9.13 or newer. If the announced
label changed, the node's worker marks a re-login as pending
(`oc_device_name_follow`). It ends the session with close code 1000
(`OC_NODE_SESSION_RELOGIN`) only while idle: requests are served
synchronously, so this requires no partial WebSocket frame or message
buffered and no request or answer for 5 s (`OC_DEVICE_NAME_RELOGIN_QUIET_MS`).
It then logs in again at once with the same identity and credential, without
backoff. Starting the login clears the pending flag, so one change produces
at most one re-login. A change back to the old name before the node was idle
cancels it. An unreadable prefs file never renames the node.

Endpoint, TLS pin, trust mode, identity and credentials are not re-read;
they still apply at the next start. CTRL-F is only a hint: a stray signal,
or one meant for a node from another drawer, finds no change.

## Gateway protocol

Transport: WebSocket over TCP (`ws://`) or TLS (`wss://`), HTTP Upgrade on
path `/openclaw` (`oc_http` builds and validates RFC 6455 upgrades including
`Sec-WebSocket-Accept`, rejecting header injection). Gateway protocol version
4 is requested (`minProtocol:4, maxProtocol:4` in both the chat's and the
node's `connect` request). Client IDs: `openclaw-amiga` (chat) and the node
client ID in `oc_node_connect.c`; both are first-party IDs known to the
Gateway.

Connect sequence (`oc_connection` state machine enforces
challenge-before-connect and detects gaps in the outer event sequence):

1. TCP connect (timed, nonblocking) and, for WSS, the TLS handshake with
   certificate-pin check (see below), then the HTTP WebSocket Upgrade.
2. The Gateway sends a `connect.challenge` event (nonce + timestamp).
3. `oc_connect_auth` signs the canonical **v3 device-auth payload** with the
   Ed25519 identity (`oc_build_device_auth_payload_v3`) and emits the bounded
   `connect` request (role, client info, token). Temporaries are wiped;
   short buffers are rejected.
4. The Gateway answers `hello-ok`. On first pairing the request carries the
   **bootstrap token**; the Gateway returns a durable **device token** which
   is persisted (`deviceToken` in the hello-ok auth object) and used from
   then on. The one-shot bootstrap input file is not retained by the node.
   The node extracts only `type` and `auth` from hello-ok with the
   token-free validating lookup `oc_json_find_member` (nesting ≤ 32,
   duplicate keys rejected), then tokenizes the small auth object alone
   (128 tokens), so arbitrarily large Gateway presence/health snapshots
   cannot break the login (0.8.5 fix).

Requests used by the chat (`oc_gateway.c` / `oc_chat.c` builders):

- `chat.send` — send a message (chat text capacity 32 KiB,
  `OC_CHAT_TEXT_CAPACITY`; longer text is refused as too long).
- `chat.abort` — the Cancel button.
- `chat.history` — paged: newest page first with `maxBytes` 32 KiB
  (`OC_CHAT_HISTORY_PAGE_BYTES`), up to 200 entries per page
  (`OC_CHAT_HISTORY_PAGE_ENTRIES`), older pages fetched by
  `offset`/`nextOffset` when the reader scrolls to the top. Pages merge by
  the Gateway's `__openclaw.seq`, so shifted offsets never duplicate or
  reorder messages. A page that overflows the token workspace or message
  buffer is re-requested with the byte bound halved down to 4 KiB
  (`OC_CHAT_HISTORY_MIN_PAGE_BYTES`), then as a single message, then
  replaced by a visible placeholder.
- `sessions.list` — requested in pages of 64 rows with `offset`; the decoder
  reads `hasMore`, `nextOffset`, `totalCount`. The roster appends later
  pages without duplicates up to 256 sessions
  (`OC_SESSION_TREE_MAX_SESSIONS`).
- `sessions.list` with `"archived":true` — the sidebar's `Archive` view
  (archived sessions only, own roster and paging).
- `sessions.create` — the sidebar's `+` (no `parentSessionKey`: an
  independent root) and the context menu's `New child chat`
  (`parentSessionKey` = the right-clicked chat).
- `sessions.patch` — the "Rename" button (persists `label`), and
  archive/restore (`archived` true/false, see "Sidebar archive" below).
- `sessions.messages.subscribe` — live updates while the window is idle;
  `session.message` / `sessions.changed` events and seq gaps trigger a
  bounded tail refresh.

The chat window shares one worker-owned authenticated WebSocket across sends,
history, session operations and live updates. Profile changes close it; a
transport loss triggers reconnect with backoff. A send that may already have
reached the Gateway is never automatically replayed. The local node publishes
its own authenticated status independently through a public Exec port.

During a running turn the Gateway streams `agent` events; commentary arrives
as item `progressText` and the terminal answer as a `chat` event. After the
terminal event the client reloads the canonical newest history page. When no
text delta arrived, the authoritative text is decoded from the terminal
event's `message.content` (0.3.4 fix; the legacy `(Leere Antwort)` string
still exists as the last-resort placeholder).

### node.invoke and the trust model

The node registers exactly these fourteen commands
(`OC_NODE_COMMANDS_JSON` in `src/oc_node_connect.c`): `device.info`,
`device.status`, `fs.listDir`, `fs.readFile`, `fs.writeFile`, `fs.mkdir`,
`fs.rename`, `fs.delete`, `system.which`, `system.run.prepare`,
`system.run`, `screen.snapshot`, `fs.hash`, `app.update`
(caps: `file`, `system`, `screen`).

`oc_node_invoke` is a bounded dispatcher: every identifiable request gets
exactly one `node.invoke.result` (also for malformed params, unknown
commands, rejected paths, oversized requests, busy slots, internal
failures). Platform errors carry the AmigaDOS `IoErr` code and `Fault()`
text plus a wire code (NOT_FOUND, ALREADY_EXISTS, PERMISSION_DENIED,
FAILED_PRECONDITION, INVALID_REQUEST, UNAVAILABLE). Absolute AmigaDOS paths
are validated (`oc_amiga_path`): a volume or assign must be named
explicitly, no parent-directory traversal.

Trust mode (`EXEC=` line in `PROGDIR:OpenClawNode.prefs`, overridable by the
node's last CLI argument):

- **SAFE** (default): `system.run.prepare` reports `ask:off` only for
  command lines that read and return on their own, judged on the whole
  line: `C:Version` without arguments, and `C:List` with any arguments
  except the `TO` keyword (writes a file) and a lone `?` (waits for console
  input). Only the absolute `C:` names count (a bare `list` is looked up in
  the resident list and the current directory first); `;|&><` backquote
  `$`, `*` and control characters disqualify the line; words are split at
  blanks, `=` and `"`, so `TO=file` and `"TO"` are refused too.
  Interactive programs (TextEdit, MultiView, ...) are not on the list: they
  would block the node until closed. Everything else is `ask:always` and
  needs an approval (`approved`/`approvalDecision` or the Gateway's
  `approvalSource`). `fs.rename`, `fs.delete`, and overwriting
  `fs.writeFile` require `"approved":true` (overwrite additionally
  `"overwrite":true`). When several approval fields are present, a deny in
  any of them wins. A caller-supplied approval is not enough for a
  sensitive mutation (#13/#16/#17): `app.update`, and any
  `fs.writeFile` (also a new file), `fs.mkdir`, `fs.rename` (either side)
  or `fs.delete` in a system command or startup location (`C:`, `S:`, `L:`,
  `LIBS:`, `DEVS:`, `ENV:`, `ENVARC:`, `REXX:`, `LOCALE:`, `FONTS:`,
  `KEYMAPS:`, `PRINTERS:`, `CLASSES:`, `STORAGE:`, or a top-level `C`, `S`,
  `L`, `Libs`, `Devs`, `WBStartup`, `Expansion`, `Prefs`, `Rexxc`,
  `Classes`, `Locale`, `Fonts`, `Keymaps`, `Storage` drawer of any volume;
  these hold code or resources that programs load on their own: BOOPSI
  classes, locale drivers and catalogs, fonts, keymaps, printer drivers,
  parked drivers) or on an installed program of the node (`AmiCrab`,
  `OpenClawNode`, `OpenClawStart`, the node scripts, with `.info`). These
  need a trusted approval (`oc_ni_dispatcher_set_trusted_approval`); the
  Amiga node registers none yet, so SAFE refuses them. Use TRUSTED or
  `system.run` with a Gateway exec approval. Assigns or links reaching these
  places under other names are not recognised.
- **TRUSTED**: `system.run.prepare` reports `{security:full, ask:off}` for
  every command, so a Gateway with policy `full/off` forwards `system.run`
  sanitized and without approval fields. Rename/delete/append need no
  `approved`; overwriting still needs `"overwrite":true`. An explicit deny
  (`approved:false`) and the `systemRunPlan` binding stay in force.
- Both modes: `fs.*` refuses paths whose last component starts with the
  name of the installation's own state (`OpenClaw.identity`,
  `OpenClaw.token`, `gateway-token`, `OpenClawChat.credentials`,
  `credentials.occr`, `OpenClawNode.prefs`, `OpenClawUpdate.pending`,
  `AmiCrabUpdate.`, `Companion.prefs`), case-insensitive and including
  `.tmp`/`.old`/`.bak` siblings. The check is on the name, so it holds for
  `PROGDIR:`, assigns and volume names alike. The node also protects the
  paths it was started with (identity, credentials, token file, its prefs)
  and the chat's `IDENTITY=`/`CREDENTIALS=`/`TOKENFILE=` ToolTypes of
  `PROGDIR:AmiCrab`: the same name in any drawer, `name.*` siblings, names
  FFS cuts to them, and for `fs.rename`/`fs.delete` the drawers above. A
  path that cannot be registered closes `fs.*` (fail closed). Paths given
  to the chat only on its command line are not known to the node.
- Both modes: a frame, payload, params object, `systemRunPlan` or manifest
  entry that repeats a key, or spells an identifier-like key with
  backslash-u escapes, is refused as malformed, so a reader that keeps the
  last duplicate cannot see another request than the node.
- Both modes: a string in a request (path, data, command line, bin,
  `paramsJSON`, and the Gateway frame's own fields such as `nonce` and
  `id`) whose escapes decode to U+0000 is refused as `INVALID_REQUEST` (or
  the frame is dropped), never silently shortened at the NUL (#56).

#### Result payloads and their limits (#48, #57)

The kind of a successful `payloadJSON` is fixed per command, never guessed
from its first byte:

- **Structured JSON, sent whole or not at all:** `device.info` and
  `device.status` (a JSON object built by the platform), `fs.hash`,
  `system.which`, `system.run.prepare`, a sized `fs.writeFile` answer
  (`{bytes,size}`), the `app.update` report and the base64 form of
  `fs.readFile`. `maxOutputBytes` does not cut them. One that does not fit
  the result frame is answered `UNAVAILABLE` "result too large for this
  node"; a platform answer for `device.info`/`device.status` that is not a
  JSON object is answered `UNAVAILABLE` "<command>: malformed platform
  result; not sent" instead of being passed on as broken JSON.
- **Text, cut to fit and flagged:** `fs.readFile` (text), `system.run`
  stdout and the text-only `screen.snapshot` fallback go out as a JSON
  string (`{"value":...,"truncated":...}`, for runs
  `{"exitCode",...,"stdout":...,"truncated":...}`), even when the text
  starts with `{`. The text is cut to `maxOutputBytes` (default and maximum
  `OC_NI_OUTPUT_MAX`, 8 KiB) before the last UTF-8 character that would be
  split, then to what fits the frame once escaped twice, again only between
  whole escapes and characters. A NUL byte in the text is sent as `\u0000`.
  Platforms are given more room than the cap, so a character a platform
  split at its own buffer end is never sent. Bytes that were not valid
  UTF-8 to begin with are passed on unchanged. A base64 read is cut at the
  byte (`bytes` is the count encoded).
- **fs.listDir, cut only between entries.** Two shapes:
  - complete: the plain JSON array of names, e.g. `["a.txt","b"]`;
  - truncated: `{"entries":[...],"truncated":true}`. The drawer had more
    entries than fit `maxOutputBytes` (the array itself, `[`..`]`, counted)
    or the result frame; `entries` holds the first whole names in
    directory order. A truncated listing cannot prove that a name is
    absent; callers (`scripts/remote-update.mjs` and the node Gateway
    proof server) accept both shapes and refuse to judge absence from a
    truncated one.
  The platform's array is checked before it is sent: exactly `[` string
  (`,` string)* `]` with valid escapes. Anything else is answered
  `UNAVAILABLE` "fs.listDir: malformed platform result; not sent", so a
  broken listing is told apart from one that is merely too large ("result
  too large for this node", only when not even an empty truncated listing
  fits the frame).

Every executed command, every mutation, and every refusal is one line in
`T:OpenClawNode.log` with its mode, e.g.
`Run: system.run [TRUSTED] avail: exit 0`.

`system.run` never waits without a bound (#14 C-H2). The limit is the
params' `timeoutMs`, otherwise 120 s, clamped to 1 s to 60 min, and it ends
at the latest 6.25 s (break grace 3 s, two polls, 2 s cleanup, sending) before
the request's own `timeoutMs`, which is how long the Gateway waits for the
answer. A request whose `timeoutMs` leaves less than 1 s for the command is
refused before the mode and approval checks, so nothing starts and nobody
is asked. Otherwise the limit applies after those checks, unchanged.

The command line is one script line (`oc_ni_run_line_ok`, checked by the
dispatcher - also for `system.run.prepare` - and again natively): no control
characters (C0 except tab, DEL, and bytes 0x80-0x9F, which AmigaDOS reads
as Latin-1 C1 controls such as CSI), no leading `.` (an Execute directive)
and no trailing `+` (it would feed the next script line to the command). It
runs as a small script in a background shell, so the node keeps answering
pings meanwhile, takes a `node.invoke.cancel` for it and answers other
requests `UNAVAILABLE` "busy". On expiry, cancel, node shutdown or a lost
connection the node sends CTRL-C and CTRL-D to that shell and waits at most
3 s more; the result then says `timedOut:true` (`exitCode` null unless
known), a cancel answers `ABORTED`. The run is timed by the E-clock of
timer.device (opened for the run only), so setting the system clock does
not shorten or stretch it; times are milliseconds throughout (C-M1).

The node frees the run's start string and deletes its files only on
evidence that the shell ended: it was seen (or wrote its return code),
cannot be found any more, and its output file can be locked exclusively
(the shell closes it on exit). A shell that is never seen is no such
evidence. Without it the command is reported as not confirmed - never as a
success, `exitCode` null, with an `error` text - and everything it may still
use stays allocated and on disk; a later run frees it once the evidence is
there. Stopping the node (CTRL-C) is bounded as well. An idempotent replay
of a run that timed out, was cancelled or was not confirmed answers
`TIMEOUT`, `ABORTED` or `UNAVAILABLE` instead of a plain success.

The shell is found only through its CLI standard output, the node's handle
for the output file. A shell that ended has closed that handle, and its
memory may then be another shell's handle, so a match alone counts for
nothing (M1): the node compares the handle's `fh_Type`/`fh_Arg1` taken
while it still owned it, takes the candidate under Forbid (only
`FindCliProc`/`MaxCli`, no I/O), and only afterwards tries an exclusive lock
on the output file outside Forbid. Only "object in use" makes the candidate
the shell; a granted lock means the output was closed (the match is stale or
the shell is leaving), and every other error (file or `T:` gone) is no
evidence either way: nothing is adopted, signalled or freed on it. The break
is sent only after a fresh candidate and a held output, and only if, checked
again under the same Forbid as `Signal`, the candidate is still the same
process at the same CLI number with the same handle and identity. The same
rules hold while polling, while confirming the end and when a later run
reaps a kept set - also one known only by its return code, without a
process. The decision logic (`oc_ni_run_supervise` and its probe) is
portable and host-tested against a simulated CLI table. If `T:` cannot be
looked at when a run is named, that error is the answer, not "in use".

Remaining risks: between the held output and the re-check a shell can still
end and a new one appear with the same process address, CLI number, handle
address and handle identity - all four reused within one poll; such a shell
would get CTRL-C/CTRL-D. A seen shell whose output state cannot be read is
waited for until the limit and grace and never broken. Never seen runs
(L2) keep their start string (64 bytes) and `T:` set until the node stops
(the files until reboot); eight unconfirmed runs are tracked, every further
one is just left. The native behaviour of these checks is cross-compiled
but not yet run on an Amiga.

### Self-update (`app.update`)

`app.update` takes `{version, files:[{name, sha256, size}], restart,
confirmSeconds}` (`oc_update`, max 10 files, names ≤ 32 chars). Only the
package files may be named (0.9.22): `AmiCrab`, `AmiCrab.info`,
`OpenClawNode`, `OpenClawStart`, `README.txt`. The drawer-specific scripts
are generated by the installers and are not sent; `scripts/remote-update.mjs`
takes the drawer from `device.info` (`installDir`) and refuses nodes older
than 0.9.22. Identity, credentials, tokens, and
`OpenClawNode.prefs` are deliberately absent from that list and are never
replaced. Each uploaded `<name>.new` is verified (size and SHA-256) before
anything changes; `OpenClawUpdate.pending` records the plan; then file by
file `<name>` → `<name>.bak`, `<name>.new` → `<name>`. A failing rename
rolls back every completed swap in reverse order. The node answers the
request first, then starts `OpenClawStart RESTART` detached: it CTRL-Cs the
old node, starts the new one, and waits up to `confirmSeconds` (default 120)
for the new node to delete the pending record after its first Gateway
connection; otherwise the `.bak` files are restored and the previous node is
restarted. The restart repeats the node's own start arguments verbatim and
in place (#97, `oc_update_node_arguments`): when they cannot be repeated
(the quoted line exceeds 1023 bytes, the whole restart command exceeds
1536, or an argument holds `"`, `*` or a control byte), the node logs this
at its start and refuses every `app.update` with `restart` before a single
file changes (UNAVAILABLE, "nothing was changed"); an update without restart
and the running node are unaffected. After a confirmed update, a chat window that was open is stopped
with CTRL-C and relaunched from the install drawer; an unsent composer draft
survives through `T:OpenClawComposer.draft`. Uploads arrive via
`fs.writeFile` with `offset` (strict append: the file must exist at exactly
that size, else IoErr 219 / FAILED_PRECONDITION; 32 KiB chunks) and are
verified with `fs.hash` (streaming SHA-256). `scripts/remote-update.mjs`
drives the whole flow through `openclaw nodes invoke`.

### Online update

AmiCrab's own update, independent of the Gateway, the node and its trust
mode. Platform-free and host-tested: `oc_update_manifest` (the signed
manifest), `oc_update_keys` (which key a build trusts), `oc_update_prefs`
(schedule, source, ignore), `oc_update_net` (sources, URL rules,
redirects, request, response parser), `oc_lha` (LhA table and its check),
`oc_update_online` (plan, staging names, record, start-up decision) and
`oc_update` (the swap, shared with `app.update`). Native:
`oc_update_online_amiga` (the worker process with its own socket layer
`oc_socket_update_amiga`, like the picture loader), `oc_update_req_amiga`
(the window), `oc_app_update_amiga` (the controller the chat window
drives), `OpenClawStart UPDATEWATCH`/`UPDATEROLLBACK` (the watchdog).

- **Manifest** `AmiCrab-Update.txt`: strict text (fixed key order, LF,
  printable ISO-8859-1, at most 8 KiB, every key once): format line,
  `channel`, `key` (first 8 bytes of SHA-256 of the public key),
  `version`, `build`, `date`, `tag`, `archive`, `archive-size`,
  `archive-sha256`, `drawer`, `files` + `file <path> <size> <sha256>`,
  `notes` + `note <text>`, `signature` (Ed25519, RFC 8032, vendored
  Monocypher) over `AmiCrab-Update-Signature-1\n` and every byte before
  the signature line. Key id and channel are compared before the
  signature; there is no unsigned path.
- **Keys.** A release build trusts only `OC_UPDATE_RELEASE_KEY_BYTES` and
  the channel `release`; with `OC_UPDATE_RELEASE_KEY_PRESENT 0` (this
  tree) it refuses every manifest and opens no connection. A test build
  (`-DOC_UPDATE_TEST_BUILD`, made by the internal QA rules) compiles only a
  generated disposable key (`build/…/oc_update_test_key.h`) and the
  channel `test`, carries `AmiCrab-Update-Test-Build`, and
  `stage-workbench-package.sh` refuses it. The release key's private half
  stays in the build machine's login Keychain and is used only by the
  native helper `tools/release-signer`; its public half enters the tree
  only through `scripts/release-sign.mjs init`. Signing
  (`release-sign.mjs release`) and promotion
  (`scripts/promote-release.mjs`) fail closed without it or with another
  key.
- **One package for every source.** The manifest names no host, URL or
  drawer, so one signed archive and one manifest serve GitHub, a LAN web
  server and a drawer alike; `promote-release.mjs` freezes the pair in a
  release set and copies exactly those bytes to each destination.
- **Versions** are `a.b.c` plus `build` (`OC_APP_BUILD`, 0 for a
  release); an offer must be strictly newer than the running program.
- **Sources.** GitHub: `https://github.com/chklinger/AmiCrab/releases/latest/download/AmiCrab-Update.txt`,
  the archive from `.../releases/download/<tag>/<archive>`; redirects only
  https, only to `github.com`, `objects.githubusercontent.com`,
  `release-assets.githubusercontent.com`,
  `github-releases.githubusercontent.com`, at most five; TLS with
  AmiSSL's CA store and host name check
  (`oc_amiga_socket_enable_tls_verified`). LAN: a drawer URL, never a
  redirect, `https` only with a CA-verified certificate. Drawer: an
  AmigaDOS path read with dos.library. Requests carry Host, User-Agent,
  Accept, `Accept-Encoding: identity`, `Connection: close` and nothing
  else; URLs with user information are refused.
- **Install** (worker): no other record (`AmiCrabUpdate.pending`,
  `OpenClawUpdate.pending`); the online file list (`oc_update_scope_kind`,
  scope ONLINE: the programs, readme, guides, German catalog, licence
  texts; never `AmiCrab.info`); LhA found; free space for archive +
  contents + 128 KiB; a fresh `AmiCrabUpdate.<hex>` drawer in the install
  drawer (same volume: renames, no copies); download with progress
  events; size and SHA-256; `oc_lha_list` + `oc_lha_check`; LhA
  `-I -Qa -N x` into `<stage>/x`; every unpacked object must be in the
  table; every manifest file's digest; `<name>.new`; `oc_update_apply_ex`
  with the record `AmiCrabUpdate.pending` (`<new> <old>`, `R`/`N` lines,
  `S` after the complete swap; an unwritable `S` undoes the swap). The
  staging drawer is removed in every case.
- **Restart.** The window publishes the port `AmiCrab.update.restart`,
  starts `OpenClawStart UPDATEWATCH` (the `.bak` copy when the update
  replaced it) with its own arguments and quits; the port goes last in
  `main()`. The watchdog waits for the port to go, starts the new AmiCrab
  (process `AmiCrab`), and waits up to 90 s for the record to be deleted;
  the new AmiCrab deletes it at its start when it is that version
  (`oc_update_startup_action`). Otherwise it stops it, rolls back
  (`oc_update_rollback_named`, scope ONLINE), writes
  `AmiCrabUpdate.result`, and starts the previous AmiCrab, which shows it.
  (review3) The step machine is `oc_update_watch_next`. (review4) CTRL-C
  goes only to the AmiCrab the watchdog launched, known by its process
  and the seglist in `pr_SegList[3]` (`oc_launch_detached_child`),
  checked under Forbid at every 0.2 s step and never trusted again once
  not found; one found by task or command name alone is never
  signalled. Such an AmiCrab running past 60 s + `CONFIRM` (clamped to
  10..3600 s) ends the watch as NOT UNDONE, nothing launched or swapped;
  `STOP` reports TIMEOUT / STOPPED / NOT_SENT, so a note says "got" or
  "ignored CTRL-C" only when it was sent. Before a rollback any other
  AmiCrab gets the 60 s exit window to end (a proven exit).
  The note (`oc_update_watch_note`, ≤159 bytes: the reader buffer of 1.0.18
  and later; older readers were not checked) is one tagged line, `UNDONE:` / `UNDO FAILED:` /
  `NOT UNDONE:`, with the cause (`oc_update_watch_cause`: not started,
  ended, no confirmation in time, another AmiCrab ran on), written before
  the previous AmiCrab starts and also when the watchdog gives up before
  any launch. The chat picks the headline from the tag
  (`oc_update_note_headline`; an untagged older note counts as undone).
  At every start a record without `S` (an interrupted swap) or a record
  while the previous version runs is rolled back, offline.
- **Proof hook** `UPDATELOG=`: one line per step, `<log>.geo` with the
  update window's buttons.

## TLS (WSS)

`oc_socket_amiga.c` implements WSS through **AmiSSL 5.27**
(`amisslmaster.library`, built against the AmiSSL 5.27 SDK / OpenSSL 3 API).
Properties, all enforced in code:

- TLS 1.2 minimum (`SSL_CTX_set_min_proto_version(TLS1_2_VERSION)`).
- Chain verification is disabled (`SSL_VERIFY_NONE`); **trust comes solely
  from a mandatory SHA-256 fingerprint pin** of the endpoint certificate
  (`oc_tls`: 64 hex digits, optionally colon-separated after every byte;
  canonicalized to uppercase hex). The handshake still proves possession of
  the pinned certificate's private key.
- The peer certificate is hashed and compared **before** the HTTP upgrade or
  any OpenClaw credential is transmitted. Missing AmiSSL, a failed
  handshake, a missing certificate, or a pin mismatch fails closed; there is
  **no plaintext fallback** (node: `Error: ungueltige TLS-Einstellung; kein
  Rueckfall auf WS`).
- A profile with `TLS=1` and no valid fingerprint is refused
  (`Error: TLS=1 needs a valid SHA-256 fingerprint`).

Plain `ws://` remains available for trusted LAN profiles.

## Identity, credentials, and other files

All relative to the install drawer (`PROGDIR:`; chosen at installation,
proposed `SYS:Tools/AmiCrab`):

| File | Format | Purpose |
|---|---|---|
| `OpenClaw.identity` | `oc_keystore`: fixed 70 bytes — magic `OCID`, version 1, length byte, 32-byte Ed25519 seed, SHA-256 checksum | The one device identity per Amiga, shared by chat and node. Written via a `.tmp` sibling and a rename that never replaces an existing identity; load-or-create refuses to create a file when randomness fails; seed buffers are wiped. |
| `OpenClawChat.credentials` | `oc_credstore` v2: fixed 432 bytes — magic `OCCR`, version 2, token kind (bootstrap/device), gateway id (≤128), token (≤192), transport (`ws` or `wss:<64 hex pin>`), SHA-256 checksum. v1 (360 bytes, no transport, AmiCrab up to 1.0.20) is still read and never written or changed; it is used only through its adoption `OpenClawChat.credentials.adp` and, where needed, the owner's confirmation `.adc` (#117, below). | The chat's credential, bound to the gateway id `host:port` **and** the transport and pin it was paired over, in one checksummed record (#5): every user of the token (chat, terminal, media fetch, node) loads it with `oc_credstore_load_for`, which refuses another transport or pin and every v1 record. A token typed in Settings for exactly the current connection re-pairs: the connection logs in with it from memory and only after the Gateway accepted it is the new record written (`oc_credstore_install`: gateway id, transport and device token in one record; the previous one kept as `.old`), then the start token is consumed. A token left in the token file because its removal failed (repeatedly, or the program stopped) is therefore harmless: it is read only while no usable record exists, the Gateway refuses it once spent, and it never displaces a working record. While the Gateway owner's approval is awaited the token is checked again before every retry, and the record is installed (and the token consumed) in one hold of the chat's file lock and the token lock only if the token is still the one pending and the record file unchanged (`oc_pairing`, `oc_credstore_install_if`); Neu koppeln or a new token typed meanwhile therefore never brings the forgotten pairing back nor is overwritten, and a replaced token is never sent again (the retry logs in with the new one). Without such a token nothing is sent and the record stays, so switching back works. Gateway profile slots 2–5 append `.2`…`.5` to the base name (slot 1 keeps the 0.6.x name). |
| `OpenClawChat.credentials.terminal` | three text lines: header, gateway id, SHA-256 (hex) | Since 1.0.17: the stored chat token was approved for `operator.admin` (terminal). No secret; void when the credential changes (`oc_term_grant`). |
| `OpenClaw.token` | old one-line format: a raw token, read by older versions as such; now written only by the installer (and by an older version after a rollback) | Migrated on the next access: its lines are joined to `OpenClaw.token.bind` (duplicates skipped), then `OpenClaw.token.bak` and `OpenClaw.token` are removed (#4/#5). An older AmiCrab therefore finds no token file instead of another Gateway's `BIND` line. |
| `OpenClaw.token.bind` | text, one `BIND <binding> <token>` line per connection (`oc_token_file`); binding `host:port#ws` or `host:port#wss:<64 hex pin>`; unbound lines (from the old file) are taken only for a first pairing and bound to their slot's binding at the next start | The chat's bootstrap tokens as typed into Settings (per-profile suffix before `.bind`); a pairing removes exactly the token it used. Read and written only through `oc_token_store` (public semaphore `OpenClaw.tokens` shared with the node, published with `AddSemaphore` (Exec V36+) after a single `FindSemaphore` under `Forbid`, memory allocated outside it; bounded waits: window 0.5 s once per Save/Neu koppeln/start binding (`oc_token_store_batch`; busy: every step fails at once, the typed token goes back to the field), worker 1 s, node 5 s; atomic `.tmp`/`.bak` rewrite, `.bak` recovery, removal deletes `.bak` first, an unknown existence fails closed, an older writer's `.tmp` without its file is never read and removed by the next change). |
| `credentials.occr` | `oc_credstore` record (v2 as above) | The node's credential (gateway id `local-gateway` from the launcher argument, so endpoint moves keep the pairing; transport and pin are bound like the chat's: another one, or a v1 record, makes the node stop unless a token for exactly this connection is in `gateway-token.bind`, which Settings writes whenever the node's record is not bound to the active profile's transport; the node logs in with that token from memory and installs its record only after the Gateway issued a device token, as the chat does). |
| `gateway-token`, `gateway-token.bind` | as `OpenClaw.token` and `OpenClaw.token.bind` | The node's one-shot bootstrap token, bound to the connection (address, port, transport, pin) it was typed for; the node takes only that one (or an unbound installer token) on first pairing: chosen at start, checked again under the shared lock before every login, and once the Gateway issued a device token the record installed and exactly that token removed in one hold of the lock (`oc_pairing`), only if both are unchanged; other entries stay. A paired node drops only its own connection's pending token. |
| `OpenClawNode.prefs` | `KEY=VALUE` lines | Node settings: `EXEC=SAFE|TRUSTED`, `HOST=`, `PORT=`, `TLS=`, `TLSFINGERPRINT=`, `DEVICENAME=`. Rewritten atomically with unknown keys preserved; the node reads it at start, and a running 0.9.13+ node also re-reads `DEVICENAME=` (only that key) before each login and on CTRL-F. (review4 #10) Shared by three programs: the chat (Settings), `OpenClawStart SETUP` and the node. Every read with its `.bak` recovery and every read-modify-write runs under the public semaphore `OpenClawNode.prefs lock` (`oc_update_amiga_prefs_lock`: allocated in MEMF_PUBLIC memory before Forbid, published only if a second FindSemaphore under Forbid finds none (else freed after Permit), never removed; AttemptSemaphore for at most 5 s) through `oc_update_read_file` / `oc_update_edit_file`: the merge is made from the text read under the lock, so neither writer puts a stale copy over the other's change, and no recovery restores `.bak` between a writer's two renames. Each writer has its own temporary (`.tmp` chat, `.setup.tmp` SETUP). Existence is strict there (`oc_update_ops.probe`: only "object/dir not found" is absent, any other `Lock` failure is "cannot be told"; the plain `exists` of other callers is unchanged): an uncertain file or `.bak` is never taken for "none", never recovered over, and counts as present during the replace. Busy, uncertain, a `.bak` that cannot be put back, or an existing but unreadable/oversized file fail closed: nothing is written, the chat shows `MSG_PREFS_SAVED_NODE_FAILED`, SETUP says why, the node does not start (startup) or keeps its label (re-read). Lock order: the chat's own file lock may be held when the prefs lock is taken; nothing is taken under the prefs lock. A write- or delete-protected file is never replaced; its other bits carry over (archive bit cleared). |
| `OpenClawUpdate.pending` | text record (≤1 KiB) | Update-in-progress marker used by the `RESTART` watchdog. |

**Credential migration (v1 → v2, #5, #117).** A pairing made by AmiCrab or OpenClawNode up to 1.0.20 is a version-1 record without transport. It is never rewritten: an earlier version, also after an online-update rollback (which restores only program files), keeps reading it unchanged. Instead the start adopts it (`oc_credstore_adopt`): `<record>.adp` (476 bytes, `OCCA` v2, checksummed) holds the candidate transports (1–4) and is valid only for exactly that record image (SHA-256) and gateway id. The candidates come only from the stored configuration as 1.0.20 read it (`oc_cred_adopt.h`), taken before Settings, the command line or any connection: for the chat ENV:/ENVARC: `Companion.prefs` (both: ENV: is used until the next boot, so a `Use` without `Save` leaves two histories), with 1.0.20's defaults for missing lines and the last of doubled ones; a file 1.0.20 refused (`oc_config_v20_accepts`: also a bad HISTORY/LIVE/REMEMBERWIN/colour/style/WINDOW line) or no file at all means the icon's ToolTypes (`GATEWAY_ID`, `TLS`, `TLSFINGERPRINT`) on the base file, as does an unconfigured profile; credential file n belonged to profile n (and to the slot a later `GATEWAYn.FILES` names). For the node, `OpenClawNode.prefs` exactly as the node reads it (missing `TLS=` is WS, last line wins, an invalid line stops it), adopted by the chat's start and by the node's own start, whichever comes first. If the automatic candidates of the record's file and gateway id agree on one transport, the adoption is active and the record is used over it at once. Otherwise (they disagree, or only another stored profile of the same gateway id names one) it is pending: nothing is sent with it, and the chat's start asks once (`MSG_ADOPT_ASK`, only when the connection set now is one of the candidates); "Keep pairing" writes `<record>.adc` (300 bytes, `OCCK`, bound to the record image and the `.adp` image) and the record is used over exactly that transport. TLS without a valid pin is never a candidate (no WS fallback); a version-2 record is never touched. A decision is taken once: an existing `.adp` or `.adc` - also a damaged, unreadable or stale one - is never replaced or widened, so later settings changes or a different start-up result never move the token to another transport or gateway. Both are written as a temp (`.adt`, `.act`) moved into place without replacing, only while the record is still exactly the image read; a failure leaves the record and nothing half-written. Every version-1 record gets its decision at first sight - active, pending, or `none` (count 0: nothing stored names it, so a profile added later never adopts it). While one stays undecided (its decision could not be written, or a settings file was busy), a Settings `Use`/`Save` retries first and, if a record is still open, writes nothing at all (`MSG_ADOPT_SAVE_BLOCKED`; chat slots and the node's record): `Companion.prefs` and `OpenClawNode.prefs` are the only evidence of the connections it was used over. Missing, version-2, damaged and decided records never hold a save back; the next start decides from the unchanged files. The first promote, rotate or install writes version 2 and drops both; `Neu koppeln` (forget) and the uninstaller remove them. Records without a decision, or declined, are reported as before (`MSG_ERR_PAIRED_TRANSPORT`, `MSG_PAIR_TRANSPORT`, the node logs and stops); a new start token for the current connection or `Neu koppeln` pairs them, the record kept as `.old`. Fixtures: real 1.0.20 files and 1.0.20 parser results with synthetic data (`tests/gen_cred117_fixtures.sh`, `tests/test_cred_adopt.c`).


Volatile files: `T:OpenClawNode.log` (node status/audit log, bounded 32 KiB),
`T:OpenClawComposer.draft` (composer draft across an update restart),
`T:OpenClaw-Run-<n>.sh/.out/.rc` (one `system.run`: script, output, return
code; removed once the shell is known to have ended, otherwise left to it
and cleared by a later run; an existing set's number is never reused).

## Preferences

Durable GUI settings live in the AmigaDOS environment variable
`OpenClaw/Companion.prefs` (`ENV:` via Use, `ENV:` + `ENVARC:` via
Save). ENV: is written with `SetVar` so nested names work with real ENV
handlers; since 1.0.20 Save writes ENVARC: first through the atomic sibling
replacement (complete `.tmp`, old file kept as `.bak` until the rename) and
then ENV:. The complete old texts of both are read before (Use: of ENV:
only; it never reads or touches ENVARC:). A failed write is checked by
reading the file back: when it changed (a partial ENVARC: write, or a
`SetVar` that left ENV: partly written or gone), it gets its old text
again or is removed when there was none; when ENV: fails after ENVARC:
was written, ENVARC: is put back too. So a failed Save or Use leaves both
as they were. Only when a put-back fails too does the save report
`OC_CONFIG_AMIGA_ROLLBACK_FAILED`; the window then says so in the status
line (`MSG_PREFS_ROLLBACK_FAILED`) and logs `SETTINGS_ROLLBACK_FAILED` to
SHOTLOG=. An existing ENVARC: that cannot be read (oversized, read error)
is never overwritten, since it could not be put back; likewise an ENV:
that exists but cannot be read (oversized, a read error, also a
transient one) stops Use and Save before any write, so a following
`SetVar` failure can never remove an intact ENV:. A missing file is fine:
the save's read (`read_file_strict_locked`) reports "missing" only when
AmigaDOS says object or drawer not found, any other failed open is a read
error (loading still falls back to ENVARC: on any failed open). No text
longer than the read takes back is written. Partial saves (Screenshot options Apply,
the window box on quit) merge their lines into each file that exists,
both texts before either is written, never create ENVARC: from ENV:, and
put back the same way. The transaction is portable (`oc_config_save.c`,
host-tested with injected faults); it keeps its texts in static buffers
and is not reentrant. `oc_config_amiga` gives it the file, `SetVar` and
`DeleteVar` calls and holds the program's file lock over the whole save,
so no worker reads either file between snapshot, writes and put-back
(`tests/check_file_locks.py` checks every call). Every file open of
`oc_config_amiga` takes that lock itself. The parser keeps
the default for a bad `HISTORY`, `LIVE`, `REMEMBERWIN`, `WINDOW`, colour or
style line instead of rejecting the file (like `SCREEN`, `SHOT*`,
`TERM*`); a partial save replaces the first line of a key and drops later
exact duplicates, so the value written is the one read. The serialized keys (`oc_config.c`)
are `FORMAT`, `ACTIVE`, per-profile `GATEWAY`/`NAME`/`HOST`/`PORT`/`TLS`/
`TLSFINGERPRINT`, `SESSION`, `HISTORY`, `LIVE`, `REMEMBERWIN`, `WINDOW`,
and the transcript style keys `USERCOLOR`/`USERBOLD`/`USERITALIC`/
`USERSYSTEMCOLOR` plus the `ASSISTANT*` equivalents.

Precedence: compiled defaults < icon ToolTypes < `Companion.prefs` < CLI
arguments. Recognized ToolTypes: `GATEWAY`, `PORT`, `TLS`,
`TLSFINGERPRINT`, `SESSION`, `GATEWAY_ID`, `IDENTITY`, `CREDENTIALS`,
`TOKENFILE`, `HISTORY`. Without a settings file the ToolTypes seed the
Settings model and the first Save persists them; nothing is
written without an explicit action. Up to **five gateway profiles**
(`OC_CONFIG_PROFILES_MAX`), one of them the default; each profile has its
own credential/token files (slot suffix scheme above). The suffix belongs
to the profile, not to its position: removing a profile leaves the files of
the ones behind it where they are, and a profile whose file slot differs
from its position saves it as `GATEWAYn.FILES` (a file without that key
keeps the positional names). Pending one-shot tokens are bound to the
Gateway they were typed for (`oc_token_file`, below), so a slot taken by
another profile or a profile with a new address never hands on an old
token, also after a reboot into the `ENVARC:` list; Use deletes none,
Save keeps only each used slot's own Gateway entry and removes the token
files of unused slots. A typed token is written only once the list naming
its slot was written, otherwise it stays in the field for the next try.
The stored pairing stays on disk, bound to its Gateway. Saving or using a profile also synchronizes
the node's endpoint and pin into `OpenClawNode.prefs` (applied at the
node's next start); before a Gateway is entered only the link mode and the
device name are written there.

## Reconnect behavior (0.8.9)

- Chat, inside one job: up to 3 connect attempts
  (`CHAT_CONNECT_ATTEMPTS`) for network failures only; a failed TLS
  handshake, pin mismatch, or upgrade timeout is not retried within the job.
  A silent peer ends the upgrade wait after 30 s (`Gateway antwortet nicht
  (Zeitlimit)`).
- Chat, at startup / between jobs: when a NAVIGATE/SESSIONS/HISTORY job
  fails with nothing loaded, the window timer schedules the next attempt at
  10, 20, 40, then every 60 seconds (`OC_CHAT_TIMER_RECONNECT_FIRST_TICKS`
  = 10 s, doubled for the first three failures, capped at
  `OC_CHAT_TIMER_RECONNECT_MAX_TICKS` = 60 s; `oc_chat_reconnect_delay`). The error is shown once
  (`No connection; retrying in %s s`); success resets the backoff.
  Only missing AmiSSL and an invalid or mismatched pin are final (not
  retried). After first authentication, the persistent worker handles
  idle reconnection and re-subscribes to the selected chat.
- Node: 2→60 s exponential backoff as described above.

## Sidebar archive and context menu (0.9.9)

Gateway contract, verified against the installed OpenClaw 2026.12.14
(bundled validators `validateSessionsPatchParams`/`ListParams`/
`CreateParams` and the `sessions.patch` archive handler; local files only):

- `sessions.list` accepts `archived: true | false | "all"`; rows carry
  `sessionId`, `lifecycleRevision`, `archived`, `status`, `hasActiveRun`,
  `hasActiveSubagentRun`, `isMain`, `childSessions` (compact rows keep them;
  `childSessions` lists only children of the requested archive state).
- `sessions.patch` accepts `archived`, `expectedSessionId`,
  `expectedLifecycleRevision`, `expectedArchived` (closed schema: an older
  Gateway without these fields rejects the request instead of ignoring
  them). It changes exactly the named key; it does **not** cascade to
  children, never deletes, refuses an agent's main session ("Cannot archive
  an agent's main session") and a session with running/queued work ("still
  active"), and refuses a changed incarnation.

Client (`oc_session_archive`, `oc_chat` builders, worker job
`OC_CHAT_AMIGA_JOB_ARCHIVE`, window):

- `-` targets the listbrowser's selected row, `Wiederherstellen` and
  `New child chat` the right-clicked row; the target (key, sessionId,
  lifecycleRevision) is copied from that roster row before anything is
  sent and passed to the worker in dedicated fields (`patch_*`,
  `create_parent`), never through the open chat's `session_key`.
- `oc_session_archive_prepare` refuses locally, with a reason and without a
  request: the reserved main session (`main`, `agent:<id>:main`, `isMain`,
  `global`, `unknown`), running/queued rows and chats with messages still in
  the window's outbox, rows without `sessionId`, and archiving a chat with
  active children (Gateway `childSessions` without subagent runs, or loaded
  rows naming it as parent, also through a subagent run). Since the Gateway
  does not cascade, archiving only the parent would leave its active
  children hidden in the tree, and archiving them too would change chats the
  user did not target. Restoring a chat whose parent is in the archived
  list is refused until the parent is restored.
- `-` asks for confirmation in an EasyRequest naming the chat and stating
  that only it is archived and nothing is deleted. The requester is not
  modal (A-30 #29, B-W19 #42): `BuildEasyRequestArgs` opens it, the event
  loop waits for its window's signal and reads it with `SysReqHandler`, so
  the worker keeps being answered while it is open. A "yes" is checked again
  at that moment (`oc_sa_confirm_archive`: the gate, `oc_sa_prepare` for the
  same key, the same `sessionId` and `lifecycleRevision`, and the same
  connection: host, port, transport, pin, Gateway id, identity, credential
  and token files, plus a counter the window raises on every connection,
  pairing or Gateway change). A second `-` shows the open question;
  closing, iconifying or hiding the window, `Use`/`Save` of the settings,
  `Re-pair` and a Gateway change drop it unanswered. A stale signal of a
  dropped question answers nothing; its pending signal bit is cleared.
- The context menu ends after 30 s by a timer.device request of its own,
  also when it never became active (B-W10 #33; INTUITICKS only reach the
  active window), and any signal the window waits for besides the chat and
  LED timers (worker, CTRL-C, terminal, hotkeys, file requester, update,
  settings, archive question) cancels it.
- The worker sends the patch once (mutations are not retried on a fresh
  connection). Only `COMPLETED` (the Gateway's ok response) removes the row
  from its roster (`oc_session_roster_remove`, which also shifts the paging
  window); then the source list's first page is read again on the same
  connection. A refusal, failure, or cancellation leaves every list as it
  was and marks it for a reload. Archiving the open chat opens the main
  chat afterwards.
- Active and archived rosters, paging, and search text are separate
  (`oc_sidebar_lists` in `oc_sidebar_amiga`, the archive roster allocated on
  first use); results are merged
  by the list the worker read (`turn.sessions_view`), never by the view
  shown when they arrive. Disclosure state exists only for the active tree;
  the archive view is flat (`oc_session_tree_build_flat`) so archived
  children of active or unloaded parents stay visible. Unread markers follow
  the key in both views and are never cleared by archiving.
- Context menu: AmigaOS 3.2 ReAction has no pop-up menu class. The window
  sets `WFLG_RMBTRAP` only while the pointer is over the tree (the menu bar
  keeps the right button elsewhere); a right press there opens a small
  borderless Intuition window at the pointer whose title names the target.
  `listbrowser.gadget` cannot map a point to a row, so every session row is
  drawn by the render hook, which records the row's drawn top/height and the
  `LISTBROWSER_Top` it was drawn under. A click resolves to a row only when
  exactly one visible row (current node order, hidden children skipped,
  within `LISTBROWSER_VPropVisible`) was drawn there under the current Top
  and all such rows agree on one pitch; otherwise nothing is targeted.
  The menu is modal but never holds up the worker: it waits on its own port
  and on the worker port and CTRL-C. Either of these cancels it at once,
  before its own input is read, and is set again (`SetSignal`) so the event
  loop's next `Wait()` dispatches it; one already pending keeps the menu
  from opening. Nothing is dispatched inside the menu, and the target fixed
  before it opened is dropped (`CONTEXT_INTERRUPTED` in SIDEBARLOG=), so no
  action ever hits a row the worker's news may have changed. Other signals
  stay pending until the menu closes (Escape, a click elsewhere,
  deactivation, or the 30 s timeout).
- Older Gateways: an archived list or patch that the Gateway rejects shows
  its error (`Archive not available`, `Archiving failed: ...`);
  deletion is never used as a substitute.

## Sidebar activity symbol

A 7x7 one-bit hourglass before a session name (after the row's indentation)
while a run of that chat is
confirmed to execute (`oc_chat_activity.c`, window side; worker side in
`oc_chat_amiga.c`). Evidence is keyed on the session key, never on a row.

- **Own runs** come from the outbox: only `WAITING` counts (acknowledged, not
  in doubt). `QUEUED`, `SENDING`, `UNCERTAIN`, `HELD` never show it.
- **Other clients' runs.** The client connects with `caps:[]`, so the Gateway
  fans every `chat` and `agent` event out to it. `observe_activity` runs on
  every received frame (idle and during commands) next to `observe_reply`,
  classifies it with `oc_chat_decode_run_signal` (ACTIVE: chat delta, agent
  lifecycle start, assistant/item/thinking/tool/plan; END: chat
  final/aborted/error, agent lifecycle end; a lifecycle error decides
  nothing because the Gateway may retry), skips runs in the worker's own
  run table, rate-limits ACTIVE per run (`oc_chat_activity_gate`,
  `OC_CHAT_RUN_ACTIVITY_INTERVAL_S`) and reports `OC_CHAT_AMIGA_STAGE_ACTIVITY`
  with key + run id. `close_link` resets the gate and reports detail 0: all
  foreign facts are unknown.
- **Roster.** `sessions.list` rows with `hasActiveRun:true` and status
  `running` get `OC_CHAT_SESSION_RUNNING` and become run-less facts. The
  worker numbers every activity report and every own-run end
  (`turn.activity_seq`) and stamps the count when a list request is sent
  (`sessions_activity_seq`). A RUNNING row adds or confirms (refreshes) the
  chat's facts; a row with `OC_CHAT_SESSION_IDLE` (`hasActiveRun:false`, or
  no `hasActiveRun` and a status other than running/queued) clears facts
  seen up to the stamp; a queued or ambiguous row changes nothing. An end
  numbered above the stamp keeps a running row from showing.
- **Linked children.** `hasActiveSubagentRun:true` (the Gateway's live
  aggregate over the row's child links: live, queued, or
  paused-for-continuation subagent runs from the subagent registry, never a
  persisted status; kept in `rowMode:"compact"`, omitted when false) sets
  `OC_CHAT_SESSION_CHILDREN_ACTIVE`, independent of the row's own
  RUNNING/IDLE. The tracker keeps it as a separate run-less *children
  fact* of the parent: the parent's own END, own ACTIVE, and IDLE rows do
  not touch it; only a roster row without the flag, stamped at or after the
  fact, removes it. Subagent keys are still never stored. The gate passes a
  subagent run's first ACTIVE and its END (never its ongoing activity);
  the window turns the start into one roster check while no children fact
  is known (a parent that yields right after spawning) and any END into a
  check while one is known (the last helper finished). Otherwise the
  regular 45 s check confirms or ends it; `OC_CHAT_SESSION_ACTIVE` (archive
  guard) is unchanged.
- **Silence is not an end.** The Gateway sends tool details only to clients
  registered for tool events; this client sees a tool call as one `item`
  at its start and one at its end. When a fact had no evidence for
  `OC_CHAT_ACTIVITY_CHECK_S` (45 s), the window raises
  `turn.activity_check_seq`; the idle worker then reads the active
  roster's first page on its connection (`idle_activity_check`, no
  command: no status, busy state, Abbrechen, tree rebuild or focus change;
  a posted command interrupts it and it runs again when idle) and hands it
  over as `STAGE_ACTIVITY` detail `ROSTER` (or `CHECK_FAILED`, which leaves
  the facts). After a reconnect one check runs at once, so runs that are
  still active show again. Own runs: the worker reports their tool,
  lifecycle, thinking and assistant frames as run activity, so the outbox
  reply timeout no longer fires during a long tool.
- **Expiry.** Last resort only: `OC_CHAT_ACTIVITY_STALE_S` (15 min) without
  any event and without a confirming roster (checks failing, chat beyond
  the first roster page). Connection loss and session end hide foreign
  facts (unknown, not shown as running); another Gateway resets. A ring of
  recent ends ignores late ACTIVE frames.
- **Drawing.** The render hook (`oc_sidebar_amiga.c`) draws the glyph at the left edge of the
  column bounds (listbrowser has already indented them for the row's
  level) in `TEXTPEN`/`FILLTEXTPEN`, vertically centred and clipped, then
  fits the (bold or plain) name with `TextFit` into the width left after
  the glyph and a 4 px gap, so only the name is cut on the right. It is static (no animation, no periodic redraw). `activity_sync`
  runs after every worker event and timer tick; it returns at once unless a
  fact or the outbox's WAITING set changed (`oc_sidebar_marks_sync_due`,
  which remembers that set between syncs). If any row's symbol changed,
  refresh the existing list gadget once without detaching its nodes.
  Selection, scrolling and folding remain intact; the render hook also
  refreshes the right-click geometry. ACTIVITYLOG counts gadget redraws.
- **Limits.** A chat beyond the roster's first page (64 rows, newest first)
  cannot be confirmed by a check and keeps an unconfirmed silent fact at
  most 15 minutes. Runs the Gateway publishes only to subscribers (not
  Control-UI-visible, e.g. hidden heartbeat runs) are seen only through a
  roster. While disconnected nothing foreign is shown. Delta frames the Gateway drops
  for a slow client only delay the refresh; ends are not dropped. Events of
  a frame larger than the worker's message buffer are lost (expiry covers
  it).

## Unread markers

The session sidebar draws a chat in bold when a visible reply arrived there
and has not been shown yet (`oc_chat_unread.c`, window side; worker side in
`oc_chat_amiga.c` `observe_reply`).

**Source of truth.** Verified in the Gateway source of this checkout
(`src/gateway/server-broadcast.ts`, `server-chat.ts`,
`server-chat-transcript-publication.ts`):

- `chat` events (`delta`/`final`/`aborted`/`error`) are fanned out to every
  operator connection with read access, for every session, **unless** the
  client declares the `session-scoped-events` cap (then only subscribed
  sessions). The Amiga connects with `caps:[]`, so it receives `chat` events
  of all sessions, including other clients' and channels' runs. The deployed
  2026.12.14 bundle contains the same cap gate; its exact branch was not
  extracted from the minified build, so the behaviour on a given Gateway
  should be confirmed live.
- A terminal `final` carries `message` only when the run has display content
  and is not silent (`NO_REPLY`), so "final with text" is a visible reply.
- `session.message` goes only to `sessions.messages.subscribe` subscribers
  (the open chat), and `sessions.changed` is metadata. Neither marks a chat.
- A run's terminal event is held while that run's transcript write is
  pending (`holdTerminal`), so a `chat.history` request sent after the final
  arrives normally contains the reply.

**Marking.** The worker counts every `chat` `final` with text (any chat,
tracked or foreign) in `turn.unread_seq` as soon as the frame arrives, in
the command wait loop, the send probe, and the idle loop. It hands the event
to the window as `OC_CHAT_AMIGA_STAGE_UNREAD` (key, seq, tracked) through the
existing acknowledged progress message, before any `STAGE_RUN` end of the
same run. The window does not mark the open chat while its history is shown
(`oc_sidebar_marks.open_shown`) and the reply appears there anyway: its own tracked run's
reply is drawn directly, and other clients' replies are merged by the idle
live view. In every other case the chat is marked: another chat, the open
chat while it is still loading or being replaced by a new thread, or the open
chat with live updates off. Send ACKs, deltas, agent items, aborts, errors,
silent finals, history pages, `sessions.changed`, and `session.message` never
mark a chat. Subagent run keys are never sidebar rows and are not stored.

**Clearing.** `run_history_page` records `page_unread_seq` (and
`page_session_key`) when it writes a `chat.history` request. A marker is
cleared only when the newest page of the open chat is shown successfully (the
NAVIGATE/HISTORY result in `show_history` or a merged idle `TAIL` in
`show_tail`), the page belongs to that chat, and the page's request was
written after the marking reply arrived (`mark seq <= page_unread_seq`).
A click, a failed or cancelled load, an older page, a page for another key,
or a reply that arrives between the request and its answer leaves the chat
bold. That last case also sets the worker's stale-tail flag, so the next idle
refresh shows the reply and then clears the marker.

**Rendering.** listbrowser.gadget (NDK 3.2) has no per-node text style. A
marked session row gets `LBNCA_RenderHook` (`LB_DRAW`, `struct LBDrawMsg`) and
`LBNCA_HookHeight` (window font height). The hook fills the bounds in
`BACKGROUNDPEN`/`FILLPEN` and draws the title with `FSF_BOLD` soft style in
`TEXTPEN`/`FILLTEXTPEN`, fitted with `TextFit`. Unmarked rows keep the gadget's
own rendering. A marker change rebuilds only the rows (nodes cannot change
while attached) and restores `LISTBROWSER_Top`. It does not touch the title
field, so a rename in progress is not overwritten, and it does not touch the
composer, so the 0.9.7 post-send focus handling is unchanged.

**Limits.**

- Only replies received on a live connection are marked. Replies produced
  while the Amiga was off, the chat program was closed, or the link was down
  (between drop and re-authentication) are not marked after the reconnect.
  The Gateway has no per-client read state for this client to query.
- Incoming user messages without a reply (for example a Telegram message the
  agent has not answered yet) are not marked; only replies are. A final with
  only non-text content (canvas-only) or an error with partial text is not
  marked. A frame above the 256 KiB reassembly limit is dropped and not
  marked.
- A Gateway that scopes this client's events, or a future client cap
  `session-scoped-events`, limits marking to the subscribed open chat.
- At most `OC_CHAT_UNREAD_CAPACITY` (32) chats are marked. Beyond that, the
  oldest marker is dropped (counted as `evicted`).
- Markers are not persisted. A saved marker could not be reconciled with
  reads on other clients, and a restart cannot learn what arrived meanwhile,
  so a stale bold row after a restart would mislead more than help. A
  Gateway change (Settings) forgets all markers.
- Each new reply in an unmarked chat rebuilds the sidebar rows once.

## Screenshots

A screenshot is captured on the Amiga, reviewed, attached to one chat's
draft and sent with that chat's next message. The Gateway is not involved
before `Send`, and the node is not needed.

**Parts.** Each has one job and its own file:

| Part | Module | What it owns |
|---|---|---|
| Order of a capture, options, geometry | `oc_shot` (portable) | The flow: which step comes next (options, countdown, active window, hiding, pick, capture, review) and how it ends. No system call. |
| Ownership of pictures, request bytes | `oc_chat_attach` (portable) | Every PNG from the review's Attach until its message was written; the streamed `chat.send` payload. |
| Capture | `oc_screen_grab_amiga` | Screen or rectangle to PNG in memory, preview, cancellation. Shared with the node's `screen.snapshot`. |
| Hotkeys | `oc_shot_cx_amiga` | The Commodities broker and its three key filters (one per mode). |
| Windows | `oc_shot_req_amiga` | The options (controls only since 0.9.40: Capture, Save, Cancel, "Show hotkeys ..."), the hotkeys window and the review ReAction windows. |
| Hotkey rows | `oc_shot` (`oc_shot_key_state_of`) | What the hotkeys window says about each key: live, own key, no key, all off, invalid, same key, off in Exchange, unavailable. |
| Attachment row icons | `oc_chat_icons` (portable), `oc_chat_icons_amiga` | The camera, pages and trash can as 30 x 12 four-colour Workbench art (larger since 1.0.16), mapped to the screen's DrawInfo pens as Chip RAM Intuition Images (released and pressed = complement) for button.gadget; rows repeated for square pixels (DisplayInfo resolution) as far as the attachment row has room; the buttons have a least width of 44 pixels. |
| Hover hints | `oc_chat_hint` (portable) | Which button the pointer rests on; the hint is drawn over the status line without replacing the kept status, restored on leaving, and a real status wins. |
| Pick | `oc_shot_pick_amiga` | Front screen, active window, rectangle/window pick. |
| Controller | `oc_shot_amiga` | Carries the flow out with the parts above and a worker process. |
| Transport | `oc_chat_amiga` (`write_chat_send`), `oc_ws_amiga` (`oc_amiga_ws_send_stream`) | The request on the chat worker's connection. |
| Previews in the transcript | `oc_chat_thumbs` (portable) | Each review preview from Attach on, which shown message it belongs to, the safe match with the history, the memory bound. |
| Figure lines | `oc_transcript_figure` (portable), `oc_transcript_layout` | The marker of a picture in the shown text, the picture's rows in the wrap. |
| Drawing previews | `oc_chat_thumb_amiga` | Render copies (pens or RGB) of exactly the previews the shown text names; drawing one row band of one. |

`openclaw_app.c` only connects them to the window: ten small host
callbacks (`shot_*`), the screenshot row (`attach_sync`), and four hooks in
Senden, the outbox pump, Abbrechen and the event loop.

**Flow.** `oc_shot_flow` is a state machine the controller drives: it
returns the next step and is told its result. The order is fixed in one
function (`advance`): delay, then the active window's box (hotkey and
window mode; read before the chat window leaves, which would change it),
then hiding with a redraw pause, then the pick with a redraw pause, then
the capture, then the review. The button starts with the options
requester. Since 0.9.37 a hotkey brings the mode of its key in
`oc_shot_trigger.mode`; `oc_shot_hotkey_options` makes its options from
that alone (no delay, nothing hidden), so neither the saved defaults nor
a one-off Capture reach it, and it gets to the capture without any step
that touches the chat window.

**Defaults and one-off options.** Since 0.9.37 the requester closes with an
`oc_shot_choice`: `CAPTURE` runs the flow with the requester's options
once, `APPLY` ends the flow as `OC_SHOT_END_APPLIED` without any capture
step, `CANCEL` ends it as cancelled. Only APPLY reaches `host.remember`;
the controller's `options` (the requester's start values) change there
and nowhere else. `shot_remember` writes through
`oc_config_amiga_save_shot_defaults`, which applies
`oc_config_set_shot_defaults` (host-tested) to the existing ENV: and
ENVARC: texts: the first `SHOT=`, `SHOTDELAY=` and `SHOTHIDE=` lines are
replaced (later exact duplicates dropped) or appended, every other line is copied byte for byte, and
`AmiCrabLayout.prefs` and the composer draft are not opened. The menu
item `Screenshot options` starts the flow with `OC_SHOT_ORIGIN_SETTINGS`:
the requester opens also when the draft is full or no chat is open, with
`capture_allowed` 0 (Capture ghosted, a CAPTURE ignored). The button and
the hotkeys keep the refusal cue at the limit.

**Nothing of AmiCrab changes before the picture exists.** The broker's
message starts the capture process at once. `oc_shot_flow_visible` says
when the window may show that a capture is under way (options, countdown,
review); the controls and the status line follow only that, never the
capture itself, because a status text or a ghosted button would be in the
picture. Only the review brings the window back (`RA_OpenWindow`, also
from the icon), to the front and active.

**Feedback that cannot reach the picture.** With `request.freeze` the
capture (`job_freeze` in `oc_screen_grab_amiga`) first copies the captured
area into a bitmap that is a friend of the screen's (one `BltBitMap`) and
reads every row from that copy; without memory for it, or above
`OC_SCREEN_GRAB_FREEZE_MAX`, it reads the live screen as before. The node
does not ask for it. Once the copy exists the worker reports
`SHOT_STAGE_FROZEN`, and the window task opens the notice
(`oc_shot_notice_*` in `oc_shot_cue_amiga`: a borderless window on the
front screen, not activated, no IDCMP). It is closed before the review
opens, at every end of a flow, by the watchdog, and before any capture
starts. A countdown shows the seconds in it from its first event
(`SHOT_STAGE_COUNTDOWN`) and the worker asks for it to be taken away
(`SHOT_STAGE_CLEAR`) `OC_SHOT_NOTICE_CLEAR_TICKS` before the wait ends, so
the redraw time comes out of the delay. When no copy can be made the
capture calls `request.live` before its first row: the worker reports
`SHOT_STAGE_LIVE` (a cue, not "taken"), waits `OC_SHOT_CUE_TICKS`, has it
cleared and waits the redraw time; only then the live screen is read.
For a pick, `oc_shot_cue_*` sets a sprite crosshair (`SetPointer`, data
from `oc_shot_cross_row`, hot spot in the centre) on the pick window and
draws the hint into it after saving the pixels below (`ClipBlit` into a
friend bitmap); `oc_shot_cue_hide_hint` blits them back at the first press
and on every way out (`close_window` of the pick). The pick window covers
the screen and takes the input, so a press on the hint is a press on the
pick.

**Front order.** `WindowToFront()` and `ActivateWindow()` are carried out
by Intuition later, in the order they were requested. `shot_show` requests
them for the chat window; the options and review windows therefore request
them for themselves after `RA_OpenWindow()` (`open_window` in
`oc_shot_req_amiga`), so they end up above the chat window they lie in,
whatever the machine's speed.

**Recovery.** `host.show` reports whether the window is on a screen; when
it cannot be reopened the window is iconified so that an icon remains.
`oc_shot_amiga_tick` (every pass of the event loop, with the window timer
armed while a worker runs) gives up a worker that is overdue
(`oc_shot_work_overdue`, 45 s beyond its own wait): it is asked to stop,
the window is shown, and status line and transcript say so. A worker that
never answers keeps the flow occupied (its storage cannot be reused); a
further trigger then repeats the message.

**Worker.** Everything that takes time runs in a process of its own
(`oc_worker_amiga`, started per step): the countdown and the redraw pauses
(short `Delay()` steps that look at the cancel flag) and the capture with
its PNG encoding. The window's event loop adds `oc_shot_amiga_sigmask()`
to its `Wait()` and calls `oc_shot_amiga_handle()`; the chat stays usable
throughout. A terminal event is only noted; the flow goes on once the
process has exited, and a process that dies without a last word ends the
capture as failed.

**Capture.** `oc_screen_grab_amiga` reads rows straight into the streaming
PNG encoder: bitplanes directly on native screens, `ReadPixelLine8` on
8-bit RTG screens, `ReadPixelArray` (cybergraphics.library) on deeper ones,
written as a palette image when 256 colours suffice. A rectangle is clipped
to the screen; the preview (at most 160x120 RGB) is taken from the same
rows. The screen is read while it is displayed, nothing is frozen. Another
program's screen is only read through its public-screen lock; a window's
box is read under `LockIBase` or the screen's LayerInfo lock, and a pointer
read under `LockIBase` is afterwards only compared. AmiCrab's own private
screen is read directly (the window keeps it open). With a private screen
of another program in front, the default public screen is read and the
status says so.

**Pick.** A borderless window over the whole front screen with
`LAYERS_NOBACKFILL`: it draws nothing but the dragged frame (complement
mode), so the screen stays visible and unchanged below it. Escape, the
right button or losing the input cancels. A window is picked by a click:
the frame closes first, then `WhichLayer` names the window under the
point.

**Hotkeys.** One broker `AmiCrab` (`NBU_UNIQUE | NBU_NOTIFY`) with one
filter → sender + translate(NULL) per mode (since 0.9.37): a key is reported to
the broker's port with the sender id `1 + mode` and taken out of the input
stream; nothing else is. The filters are built in `oc_shot_hotkey_order`
(rectangle, whose `HOTKEY=` key is the 0.9.36 one, then whole screen,
then window). A description `ParseIX` refuses stays off on its own; one
that names the same key as an earlier one (`oc_shot_hotkey_same`, or an
equal `InputXpression`) gets no filter. `oc_shot_cx_keys_text` reports
either. An empty description switches only that key off. `CXCMD_DISABLE`/`ENABLE` switch the
broker, `CXCMD_KILL` deletes it (AmiCrab keeps running), `CXCMD_UNIQUE` and
`CXCMD_APPEAR` bring the window to the front. A second AmiCrab gets
`CBERR_DUP` and runs without hotkeys. Settings validate each description
with `ParseIX` and refuse two that are the same key. Closing deletes the broker with its objects, replies every
message left on the port, deletes the port and closes the library. Whether
another commodity filters the same key cannot be known.

**Ownership.** `oc_chat_attach` holds at most four pictures (2 MiB each,
4 MiB together). A picture is a chat's DRAFT (at most one per chat, shown
and sent only while that chat is open) or QUEUED with an outbox message
(`oc_chat_outbox_entry.attachment` names it by id). `oc_chat_attach_sync`,
called after every event, frees each QUEUED picture that no message in a
never-written state (QUEUED, SENDING, HELD) names any more: so a picture
outlives exactly the time its bytes may still be written, a written
message (acknowledged, refused or uncertain) gives it up and is never
written again, and a message that could not be written keeps it for the
retry. A held message that returns to the composer returns its picture to
the draft. Another Gateway drops every draft picture. The table writes
nothing to disk; at exit the window saves the pictures of unsent messages
with them (#122, see Sending) and then frees everything after the chat
worker has ended; draft pictures are not saved.

**Files.** `oc_chat_attach` also holds files (kind FILE): a
regular file's bytes (1 byte to 4 MiB, within the same 8 MiB budget and
four attachments per message), its shown name (the last path part only,
Amiga charset), the UTF-8 wire name and a MIME type by extension. Files
follow exactly the ownership above. They arrive by Workbench drag & drop
(the window is an AppWindow on the Workbench screen; window.class hands
each AppMessage to `app_message_hook`, which copies the paths; they are
read after `RA_HandleInput`) or from `File...`: the ASL file requester
(multi-select) runs on a DOS process of its own (`oc_chat_pick_amiga`) and
answers with one message, so the window keeps serving the worker while it
is open. Its window belongs to ASL on that process and is never touched by
AmiCrab: when it is hidden behind the chat window, `File...` (enabled while
it is open; no second one) and every quit move AmiCrab's own window back
(`WindowToBack`, `reveal_pick`) and bring it forward again after the answer.
A quit while it is open is deferred without blocking (`quit_allowed`,
`quit_after_pick`); AmiCrab quits once the answer arrives, without reading
what was chosen; `finish_session` still waits as a last guard. The box is
`oc_chat_file_req_geometry` (portable): sized for the screen or the size
the user left the last one at (`fr_Width`/`fr_Height`, in memory only),
clamped fully onto the screen. `oc_chat_file_load` (portable,
dos.library behind `oc_chat_file_io`) reads only regular files: Lock,
Examine, OpenFromLock, the size checked before AllocVec, 32 KiB Reads, and
one extra Read that must return 0. `chat.send` carries a file as
`{"type":"file","mimeType","fileName","origin":"file","sizeBytes",
"content"}`; the installed Gateway (2026.12.14) accepts non-image
attachments on `chat.send` (`acceptNonImage`), stores them as inbound
media and appends `[media attached: media://inbound/...]` to the message.

**Previews in the transcript.** The review's preview (at most 160x120 RGB,
already made by the capture) is not freed with the capture any more:
`shot_attach` hands it to `oc_chat_thumbs` under the picture's id. While
the picture is a draft or a queued message's, the preview follows it
(`oc_chat_thumbs_keep_drafts` in `attach_sync`); from the moment its
message is written (`pump_outbox`, `oc_chat_thumbs_sending`, with the
newest history seq the window knew for that chat) it outlives the PNG,
and `send_done` records the result (acknowledged, unanswered, refused; a
message of which not a byte left is a draft again). At most eight
previews (450 KiB) are kept; a refused one goes first, then the least
recently shown written one; a draft or a message being written never
goes. Another Gateway and the exit free them all.

The shown text carries a picture as a *figure line*
(`oc_transcript_figure.h`): the bytes 0x1E, `<id>:<height>`, 0x1F, then
the visible label `[Screenshot]`. The two control bytes cannot come from
anyone else: `oc_utf8_to_amiga` turns every C0 control but tab, LF and CR
into `?`, and every local entry is scrubbed (`oc_figure_scrub`). The
wrap (`oc_transcript_layout`) wraps the label and adds the picture's rows
(length 0, `figure` counting from 1, start at the line's end so starts
stay ordered) from the marker's height and the font height: the rows are a
function of the text and the font, so a changed picture is a changed text
and the incremental rewrap, `oc_tv_plan`, `ScrollRaster` and the render
hook need nothing new. `paint_figure_row` draws the row's band of the
picture through the window's callback first and then the background right
of and below it. `oc_ct_contents` writes the figure for the own entry
(`oc_ct_append_own_figure`), for a waiting or held message (its outbox
attachment id) and, through `oc_history_render_decorated`, for a history
message whose preview `oc_chat_thumbs_for_item` names; other history
messages with images show `[Image]` (`[n images]`). The clipboard and the
proof get the text through `oc_figure_strip`.

**Matching the history.** The installed Gateway's `chat.history` keeps a
user message's caption as a content string (`""` without one) and its
pictures as media facts under `__openclaw` (`media` [{`url`,
`contentType`, `kind`, `fileName`, `sizeBytes`, `width`, `height`}],
`mediaImageLayout.slots`), together with the `chat.send` key
(`__openclaw.idempotencyKey`); other histories carry image blocks without
data. `oc_chat_decode_history_page` counts per entry the image blocks or
the image media facts, whichever names more (never both added), takes the
first size named, and keeps the key (at most 63 bytes; a longer one is
present but matches nothing). After every merge of the open chat
(`show_history`, `show_tail`, `show_older`) `oc_chat_thumbs_match` first
ties each written preview that knows its key (recorded in `pump_outbox`)
to the user message of that chat with exactly that key. A message with a
key is never a candidate of the following rule, which remains for
histories without keys: it ties written previews of that chat to history
messages that are the
user's, carry images, are newer than the preview's baseline, are not held
by another preview and have the same trimmed text and (when named) the
same picture size. Previews with the same text and size form a group in
writing order: as many candidates as previews pair in order; fewer
candidates pair the oldest previews only when every message of the group
was acknowledged; more candidates, an unanswered message in a short group,
or a message sent while another chat was open (no baseline) match
nothing. `oc_chat_thumbs_for_item` checks text, images and size again at
every build, so a chat started anew with the same key shows no old
picture (a key match is checked by the key again). The own entry and the
matched history message are the same
bytes, so the refresh after a reply leaves the screen as it was.

**Drawing.** `oc_chat_thumb_amiga_prepare` runs on the window's task after
every new text and when the window opens: it keeps one copy per figure of
the shown text that the open chat has a preview for, pens (FindColor among
the screen's 2^depth pens, nothing allocated) or, on a screen deeper than
8 bits, RGB for `WritePixelArray` with its own cybergraphics.library base
(never the capture's per-call one). The render hook may run on another
task: drawing only attempts the copies' semaphore and draws nothing while
they change; it reads neither the cache nor the text's owner. The line
bitmap for `WritePixelLine8` is allocated per band.

**Loading history pictures.** A history message whose first image media
fact is a `media://inbound/<id>` source (id of letters, digits, `.`, `_`,
`-`; not `.`/`..`) of `image/png` or `image/jpeg`, and that has a safe
`__openclaw.id`, keeps both in its item (`oc_chat_history_entry`). While
`oc_chat_thumbs_wants` says it has no preview and no attempt failed, the
decoration writes a *pending* figure line (`0x1E ?<seq> 0x1F [Image]`,
label only, no rows). After every pass of the event loop `media_pump`
asks the painter for pending lines in view and one page around it
(`oc_transcript_amiga_pending`, nearest first) and, when the media
worker is idle and one more preview fits without pushing out a shown one
(`oc_chat_thumbs_room`, against the clock of the last build), starts
`oc_media_amiga` for the first. The worker (own process, below the
window's priority, own bsdsocket connection to the configured host/port
with TLS and pin) reads the chat's credential file under the file lock,
takes only a device token, sends `oc_media_fetch_request` and the
`Authorization: Bearer` line (wiped after sending), parses the answer
with `oc_media_fetch_feed` (200 only, no redirect, `image/png`/`image/jpeg`,
identity, sized or chunked, at most 1 MiB, 20 s/60 s) and decodes it with
`oc_image_decode_preview` (zlib `oc_inflate` with a 32 KiB window and
PNG rows, or baseline JPEG with a point inverse DCT for exactly the
sampled pixels), into at most 160x120 like the capture's preview.
`media_done` adopts the preview only when Gateway, host, port, chat,
seq, message id and source are still the same (`oc_chat_thumbs_adopt_loaded`,
ids from `OC_CHAT_THUMBS_REMOTE_ID`), else frees it; a failure is
remembered (16 per chat/message/source hashes) and the plain mark stays.
The route's `variant=thumbnail` answers WebP and is therefore not used.

**Request.** `chat.send` with one attachment, as the installed Gateway's
`ChatSendParamsSchema` and attachment normalizer take it:

```json
{"type":"req","id":"7","method":"chat.send","params":{
  "sessionKey":"agent:main:main","message":"","idempotencyKey":"amiga-...",
  "attachments":[{"type":"image","mimeType":"image/png",
    "fileName":"amicrab-screenshot-1.png","width":640,"height":256,
    "content":"<padded standard base64 of the PNG>"}]}}
```

The worker builds only the head (up to `"content":"`) in its JSON buffer.
`oc_chat_attach_stream` yields head, base64 text and tail in pieces of the
wire buffer; `oc_amiga_ws_send_stream` writes one masked frame (the 64-bit
length form above 65535 bytes) and masks each piece at its offset. The PNG
is never held a second time. The message may be empty. The replay rule is
the outbox's: from the first byte on the message counts as written.

## Gateway terminal (since 1.0.17)

The terminal icon of the attachment row and `Project > Gateway terminal
...` open a terminal window (`oc_term_amiga.c`) on the chat's screen. Its
shell is the Gateway host's operator PTY: `terminal.open` without
`sessionKey`/`catalog` (a connection-owned PTY on the Gateway host, never
a node). Since 1.0.18 it names its owner with `agentId` (see *Owner*
below). The windows share one worker process with a
WebSocket of its own (`oc_ws_term_amiga.c`: a renamed copy of the socket
and WebSocket layers, so its bsdsocket and AmiSSL bases never touch the
chat worker's) and the chat's profile, identity and credential file.

Wire (`oc_term_proto.c`, checked against the installed Gateway's own
validators by `make test-term-wire OPENCLAW_DIST=...`):

| Request / event | Params / payload | Use |
|---|---|---|
| `terminal.open` | `{agentId?, cols, rows}` -> `{sessionId, agentId, shell, cwd, confined}` | one per window generation |
| `terminal.input` | `{sessionId, data}` (UTF-8, control characters escaped; at most 1 KiB per request, a UTF-8 sequence never split, 4 in flight per window) | keys, paste, DA/DSR answers |
| `terminal.resize` | `{sessionId, cols, rows}` | window resized |
| `terminal.close` | `{sessionId}` | window closed, orphaned open, quit |
| `terminal.data` / `terminal.exit` | `{sessionId, seq, data}` / `{sessionId, exitCode?, signal?, reason?, error?}` | output, end |
| `device.scopes.requestUpgrade` | `{scopes: [read, write, admin]}` -> `{requestId}` | first terminal of a device |
| `device.scopes.waitUpgrade` | `{requestId}` -> `{status, deviceToken?, scopes?}` | the owner's decision |

Owner (since 1.0.18). The installed Gateway (2026.12.14,
`resolveTerminalLaunch`) puts a PTY in the workspace of `agentId`. Without
it, the Gateway uses its only agent or the one its config marks as default.
With several agents and no default it refuses with `Multiple agents are
configured, but this operation has no explicit owner`
(`AGENT_SELECTION_REQUIRED`); 1.0.17 always got that refusal on such
Gateways. `oc_term_amiga_open` reads the owner from the chat's
`session_key` (`oc_term_agent_of_session`: `agent:<id>:<rest>` as
`parseAgentSessionKey` reads it, the id by the Gateway's strict rule
`[a-z0-9][a-z0-9_-]{0,63}`, lower case). It stores the owner in the window's
slot for the window's whole life; `oc_term_want.agent_id` carries it into
each `terminal.open`. So windows of different agents share the one
connection. A key without an agent (`main`, `amiga-...`) sends no
`agentId`. The Gateway then decides, and its refusal is shown as
`MSG_TERM_OWNER_REQUIRED`. A malformed agent part opens no window
(`OC_TERM_OPEN_NO_AGENT`, `MSG_TERM_NO_AGENT`). Nothing defaults to `main`.
If an opened PTY is reported for another agent than the one named, the
link closes it at once and reports `OC_TERM_CODE_WRONG_AGENT`
(`MSG_TERM_WRONG_AGENT`); it never takes input. `sessionKey` is never sent
because it would tie the PTY to that session's lifecycle checks.
`TERMLOG` logs `agent=` on `open` (requested) and `state-open` (reported).

Access. Every terminal method needs `operator.admin`; the chat connects
with `operator.read,operator.write` only (`OC_DEVICE_SCOPES_*`). A
connect that asks a paired device's token for more than it was approved
for is refused, and `hello-ok` reports only the scopes asked for, so the
terminal asks for admin only when `oc_term_grant` says the stored token
was approved for it: a marker `<credentials>.terminal` (header, gateway
id, SHA-256 of label, gateway id and token; no secret). Without it the
terminal logs in with the chat's scopes and files the live upgrade
(`requestUpgrade`, then `waitUpgrade`, which blocks until the owner
decides). The window shows the `openclaw devices approve <requestId>`
command. An approval replaces the device's operator token on the Gateway
(the old one stops working); the worker stores the returned token with
`oc_credstore_rotate` (compare and swap against the token it logged in
with, the commit of `oc_credstore_promote`) under the program's file
lock, writes the marker and logs in again with
`operator.read,operator.write,operator.admin` (`oc_connect_auth_build_request_scoped`,
the same list signed in the v3 payload). The chat's open connection is not
dropped by a manual approval; its next login loads the new token and still
asks for read/write only. A refused admin login voids the marker and the
terminal asks again. A rejected or expired request, a refused upgrade
(role ceiling, narrowed token), a Gateway without the methods, an open
refused by the Gateway (`terminal is disabled`, local terminals disabled,
sandboxed or unknown agent, session limit) and a broken connection end
the waiting windows with a note in the window. Refusals are classified by
`oc_term_link_refusal` (B-W16): the error or details code first
(`AGENT_SELECTION_REQUIRED` -> `MSG_TERM_OWNER_REQUIRED`); the 2026.12.14
Gateway sends only `UNAVAILABLE` "terminal is disabled" (exact, or with a
`; ` hint) and `INVALID_REQUEST` "... this operation has no explicit
owner ...", so these texts count only with that code; everything else
shows the Gateway's text (`MSG_TERM_REFUSED`). A grant marker that cannot
be written after an approval is said in the window
(`MSG_TERM_GRANT_NOT_SAVED`, TERMLOG counter `grants-unsaved=`); the
next terminal then asks again.

Sessions (`oc_term_link.c`, host-tested): every window is a slot (4) with
a generation; per connection a pending table (24) matches answers by id
(`t<n>`). A slot asks for one session per generation; a session whose
window is gone is closed, also when its open answer arrives later
(orphan queue). On a lost connection every opening or open session is
reported lost and every request forgotten; queued input is dropped, never
sent on a later connection. The worker closes the connection 2 s after
the last window closed; quitting waits up to 3 s for the closes to be
answered.

Data path (`term_shared`, MEMF_PUBLIC, one SignalSemaphore): per slot an
input ring (4 KiB, written by the window, all or nothing per key/paste
chunk) and an output ring (32 KiB, written by the worker, 2 KiB kept free
for its own notes). PTY output that does not fit stays in the WebSocket
message and the worker stops reading the socket until the window caught
up (bounded, the Gateway's own flow control pauses the PTY). The worker
wakes the window per 2 KiB or 3 ticks and when the socket goes quiet; the
window takes 4 KiB per round and comes back at once only for a full
chunk, so a shell printing line by line neither floods the window nor
starves the worker.

Screen (`oc_term_screen.c`, host-tested with fuzz runs): a ring of
`rows_max` lines of `stride` cells (4 bytes: Latin-1 character, attribute,
colour pair) for the normal screen, an alternate screen and one scratch
line, allocated when the window opens; incremental UTF-8 decoder;
VT100/xterm subset (see `oc_term_screen.h`); damage as dirty rows plus
whole-screen scrolls, which the window blits with `ScrollRaster`.

Scrollback (since 1.0.19): a history of at most `TERMLINES` lines (256,
1000, 5000, 10000; default 1000) outside the screen ring. A line that
leaves the top of the normal screen is stored on its own without its
blank end (8 bytes of header, 4 per cell kept, rounded to 8 cells), in a
table of line pointers that starts at 64 entries and doubles up to the
capacity. Nothing is allocated before output arrives. Once full, the
oldest line makes way and its block is reused when it is large enough.
The memory comes through an `oc_term_store` (allocate/release callbacks);
on the Amiga each window has an exec memory pool (`CreatePool`, 16 KiB
puddles) that refuses while less than 512 KiB would remain free in total,
256 KiB of fast memory, or, without fast memory, 512 KiB of chip memory.
A refused line takes the memory of the oldest one instead
(`history_limited`), so the history only gets shorter; with no history at
all the line is not kept (`history_lost`). The view offset counts back from
the newest line and grows with each new line while the user reads back.
A row of the history is laid out in the scratch line when drawn. A resize
moves lines into the history and back. The alternate screen never adds to
it, ED 2 and RIS keep it, ED 3 and `Clear scrollback` release it. A new
capacity drops the oldest lines at once. The pool is deleted with the
window.

Colours (`oc_term_pens.c`, since 1.0.19 by WCAG contrast ratio): screens up
to 16 colours use their own pens by nearest RGB; deeper/RTG screens obtain
shared pens (`ObtainBestPen`, released on close): the scheme's text and
background, the 16 ANSI colours as text already lightened or darkened
until they reach 3:1 on that background (`oc_term_pens_readable_rgb`), and
the 16 as backgrounds unchanged (34 entries). A table of all entry pairs
gives the pen each foreground is drawn in on each background: itself when
it reaches 3:1, else the nearest entry that does, else the one of most
contrast; the scheme's own text/background pair is always kept. Schemes
(`TERMCOLOURS`): Workbench (the screen's `TEXTPEN`/`BACKGROUNDPEN`), Light
(black on white, or the lightest pen with the most contrasting text pen
on a classic screen), Dark (light grey on black, or the darkest pen). The
defaults (`TERMLINES`, `TERMCOLOURS`) are the Settings window's Terminal
page (since 1.0.20; `OC_PREFS_PAGE_TERMINAL`, two `radiobutton.gadget`
groups), saved with the rest of the model on Save (ENV: and ENVARC:) or
Use (ENV: only); `adopt_prefs` hands them to `oc_term_amiga_set_defaults`,
which only stores them for windows opened later and for Restore defaults.
Each window copies them when it opens (`term_window.lines`, `.scheme`)
and keeps its own; its `Settings` menu (check marks from its own values)
and `Restore defaults` change that window only (`apply_window`, TERMLOG
`prefs why=menu|restore`) and never the model or a file. Quitting writes
only `WINDOW=` into each settings file that exists
(`oc_config_amiga_save_window_box`, `oc_config_set_window_box`), so a Use
is never copied into ENVARC:. Keys (`oc_term_keys.c`):
named keys to xterm sequences, keymap text (`MapRawKey`) to UTF-8, paste
filtered and optionally bracketed.

Proof hooks: `TERMLOG=<file>` logs window opens, states, resizes and
closes and, on CTRL-E or when a session ends, the visible text of every
window; `<file>.geo` holds the windows' boxes in screen coordinates.
Neither ever contains a token.

## Chat window modules

`src/openclaw_app.c` owns the opened window, its gadget pointers, the event
loop and the chat state; the object tree and the screen are built and
kept by their own modules. Self-contained parts of the window live in their own modules,
each split into platform-free rules (host-tested, also built for AmigaOS by
`make amiga-test`) and, where the part owns system resources, an Amiga part
that owns them. The window embeds their state structs (no globals; only
the sidebar's archive roster is allocated, on first use) and keeps the
window and gadgets: the LED gets them with every drawing call, the pop-up
its parent window per call, the sidebar its list gadget once and the
window with every call that changes it, and the transcript is told
whenever the window opens, iconifies or reopens. The window also keeps the
status line: the modules only say when their text should be shown.

Rules that decide something for the window's own state (the transcript
contents, the worker events, the sidebar actions, an input message)
return a plan, a verdict or a text, and the window carries it out in the
order the inline code had; there are no callback tables between window
and modules, and the window's state struct stays private to
`openclaw_app.c` (the modules get the facts they need as values).
State that outlives one event but is not a system resource lives with the
rules that change it, as a small struct the window embeds by value: the
sidebar's navigation (`oc_sa_nav`), the rows' marks (`oc_sidebar_marks`),
the view's follow state with the scroll input gathered between checks
(`oc_tv_follow`), the transcript's paging state (`oc_chat_transcript`),
the worker's life as the window sees it (`oc_ce_life`: session running,
command posted, a failed session, link state, the history refresh after a
reply, jobs started), and the automatic reconnect and connection-test
limit (`oc_chat_retry`, `oc_chat_test_limit`). Where an answer depends on
whether a worker process finished, the rule says so (`OC_CE_ASK_WORKER`)
and the window asks `oc_amiga_worker_finished` only then, since asking may
end a lost worker locally.
The window changes it only through their steps, which return what it has to
do next (redraw rows, write a proof marker, arm the timer, post a job).
The only callbacks are the existing ones of system classes and of the
pop-up's proof hook.

| Module | Rules (host) | Amiga part owns | Window keeps |
|---|---|---|---|
| Node LED | `oc_node_led.c`: pen/label per colour and blink phase, change detection, announcement window, poll interval, script command | `oc_node_led_amiga.c`: LED timer (own port and timer.device request), three palette pens (released on the screen they came from), node status reads, start/stop/notify of the node scripts, NODELOG= marker | the LED button, the Gateway endpoint the node must match, `need_identity`, the status line (quiet while a chat command runs) |
| Pop-up menu | `oc_popup.c`: placement, entry under the pointer, input state machine (buttons, keys, deactivation, 30 s timeout, interruption by the caller's signals), which signals of one wakeup interrupt the menu and are handed back (`oc_popup_wake_split`), right-click row resolution on the session tree | `oc_popup_amiga.c`: the modal borderless window and the screen's DrawInfo, both only for the duration of one `oc_popup_amiga_run` call; drawing of frame, title and entries; waiting on its port and the interrupt signals, re-posting those it consumed | the entries and their actions, the SIDEBARLOG= geometry (through the `shown` callback); the clicked row comes from `oc_sidebar_amiga_hit`, which feeds the tree nodes and drawn-row records into `oc_popup_hit_*` |
| Session sidebar | `oc_sidebar.c`: the active and archive lists (merge by the list the worker read, staleness, archive loading, archive/restore results, Gateway change), main key, local rename, titles, disclosure memory, row flags/texts, the "Load more" and empty-archive rows, row height, activity symbol placement; `oc_sidebar_actions.c`: what each action does (mutation gate, opening a chat or deferring it, tree releases, "Load more", the view switch and its status, `-` and its archive check with the outbox, patch texts and result, the context menu's entry and choice, the rename title, the search text), and the navigation state `oc_sa_nav` (shown view and the list a SESSIONS job reads, the deferred first page, "Load more" and AUTOMORE pages, each view's search, the ARCHIVE target, the deferred chat switch, the right-button trap and context press); `oc_sidebar.c` also coordinates the rows' marks in `oc_sidebar_marks` (unread markers and whether the open chat is shown, foreign run facts with the outbox's remembered WAITING set, automatic title watches, the quiet roster check they share, when the timer is needed, the reset for another Gateway) | `oc_sidebar_amiga.c`: the listbrowser nodes and their titles (rebuilt detached, freed after the window object), the archive roster (`AllocVec` on first opening), the render hook (bold, activity symbol, drawn-row records; may run on input.device's task), the row-height rebuild flag, the in-place symbol sync, the right-click hit test and the copied target (key, title), reading a release and the selected session row, the confirmation requester, the SIDEBARLOG=/ACTIVITYLOG= row lines | the list gadget (handed over with `oc_sidebar_amiga_attach`), the `oc_sa_nav` and `oc_sidebar_marks` values (changed only through their steps), carrying the actions out (posting CREATE/ARCHIVE/NAVIGATE/SESSIONS/RENAME, the search gadget's text, the pop-up call), rebuilding rows and the title field, the worker's `activity_check_seq`, the UNREADLOG=/ACTIVITYLOG= markers, the status line |
| Worker events | `oc_chat_events.c`: the route of every worker event, progress status texts, the idle plan (live text, tail page, link, pairing), the link-change plan, the run-event plan (own end, title watch, run id, transcript entry, refresh, status, RESULT= marker), the SEND-end plan, the session-end and connection-test texts, the plan for every command's end (merge, transcript, status, proof markers), SEND results a session end makes uncertain; the worker's life `oc_ce_life` (busy, may post, idle start, settled for AUTOQUIT; the start, post, test, stop, link, command-done and session-end transitions; the refresh after a reply); jobs and stages in `oc_chat_jobs.h` | `oc_chat_amiga.c`'s window side: starting the worker on the turn (session or test), posting a command (`command_seq` under Forbid/Permit, or pending before the worker starts, and its undo), `abort_seq`, `activity_check_seq`, stopping the worker while its events are dispatched (`oc_chat_amiga_stop`, used by `stop_session` and on exit by `finish_session`); the worker and its port stay `oc_worker_amiga`'s | `start_job`/`start_session`/`maybe_start_idle_session`/`start_test`/`stop_session` filling the turn's inputs (entropy, known seq, live updates) and reporting each transition to `oc_ce_life`; carrying the plans out on its own state: `worker_observer` dispatches by route, `job_ended` applies a job plan in its order (send/abort end, restore fallback, `job_lists`, `job_action`, `job_finish`), `run_event_observer`, `send_done`, `idle_observer`/`link_changed` and `session_ended` apply theirs (`append_entry` adds a plan's transcript entry); the outbox calls themselves (run event, send take/finish) stay in the window |
| Transcript | `oc_transcript_view.c`: view metrics, follow/anchor scroll policy with the scroll input and relayouts gathered between checks, the SCROLLLOG= correction reason and when the settled view asks for an older page, selection (drag, double-click word, survival across new contents), repaint plan; wrapping stays in `oc_transcript_layout.c` | `oc_transcript_amiga.c`: the shown text (handed over, freed here), the wrap cache, up to two colour pens (obtained lazily on the window's screen, released there), the `space.gadget` render hook, painting with `Text()`/`ScrollRaster()`/COMPLEMENT selection, mouse selection and double click, scroller sync | when the contents are shown, when to check and correct the view (`track_view`), posting the OLDER job, the SCROLLLOG= proof lines, handing the marked text to the clipboard write |
| Live reply and window timer | `oc_live_reply.c`: stored streamed text, draw now or after the rest of the 15-tick interval, what a tick draws; `oc_chat_timer.c`: time split, reconnect backoff, when a reconnect or the connection test limit is due, and their state: `oc_chat_retry` (next attempt, failures in a row, whether the running command is the automatic attempt; reset by a completed command) and `oc_chat_test_limit` (deadline, timed out) | `oc_chat_timer_amiga.c`: the window's one timer.device request and its port (opened in `open_event_sources`, cancelled in `finish_session`, closed in `main()`, which also ends a pending request) | the clock (`app_ticks`), what each tick does (live draw, outbox reply timeouts, posting the reconnect's NAVIGATE, cancelling the test worker, activity/title checks) and which delay to arm; the live text's conversion and the STREAM= marker |
| Send queue and Abbrechen | `oc_chat_send.c`: the outbox with the running SEND/ABORT message, released runs to forget (LIFO), the 10 s pause after an unwritten message, the client run id, Senden's refusal order and queue refusal texts, the open chat's send status line, the plan for every Abbrechen (reply abort, running SEND, release, running command, one-shot worker; never a held message since #122), which held message `Edit > Unsent message to input` takes, when it may go back into the composer, whether it arrived intact, its status text and when it leaves the queue (`oc_chat_send_held_*`) | — (no system resources) | the composer gadget (export, clear, returning a held message on request), the unsent files at start, exit and profile switch (`src/oc_chat_unsent.c`), the transcript entries, posting SEND/ABORT jobs when the worker is free (`pump_outbox`, `pump_aborts`), `abort_seq` and worker cancel, the status line |
| Window and screen | `oc_chat_window.c`: gadget IDs, the window box (default, remembered, own screen), the composer height and transcript least size, which controls are locked; the window input: what an IDCMP message means (right-button trap over the tree, context press, transcript selection, deferred refresh/layout, scroll keys, entropy input), Copy's source and Paste, their status texts | `oc_chat_window_amiga.c`: the ReAction object tree and the menu (`oc_chat_window_menu`, filled from the catalog, kept in the window state; no global menu table), GA_Disabled only on change; reading an IntuiMessage (including the LAYOUT_Request* tags), the WFLG_RMBTRAP flag, the clipboard write as IFF FTXT/CHRS (`IFFParseBase`, the clipboard unit and the IFF handle exist only during one write and are released on every path), the composer's COPY/PASTE; `oc_chat_screen_amiga.c`: the own screen (mode check, `OpenScreenTags`, close with retries), the locked Workbench, the fallback reason and screen title | the window object, the opened window and gadget pointers, the IDCMP hook (carrying the input plan out: trap state, context position, scroll and layout counters, entropy), iconify, which pens and hooks go into the window, when it opens and closes (before the screen is released) |
| Movable dividers | `oc_chat_split.c`: the tree bar's and the composer bar's grab zones, the drag (guide erase/draw pairs, least sizes, one commit on release, double-click reset, Esc/right-button cancel, everything dropped on resize or iconify), the weight pair (1..100 each) that layout.gadget turns into the guide's pixel, the least sizes and bar thickness per screen, the per-resolution store and its text | `oc_chat_split_amiga.c`: the two read-only `space.gadget` bars and their grip, the resize pointer (`WA_PointerType` from Intuition 47, a chip-RAM sprite before), the COMPLEMENT guide in the window's RastPort, `LayoutLimits` of the panes at each press, `LAYOUT_ModifyChild` and one `RethinkLayout`, WFLG_RMBTRAP during a drag (restored after), `OpenClaw/AmiCrabLayout.prefs` through `GetVar`/`SetVar` (ENV: and ENVARC:), the SCROLLLOG= `.split` log and `.sgeo` boxes | the `oc_chat_split_amiga` pointer; the IDCMP hook hands every message to it first and returns when the divider took it; after a commit it rewraps the transcript like after a resize (`oc_transcript_amiga_invalidate`, `oc_tv_follow_relayout`); NEWSIZE, iconify and close report a lost drag |
| Settings apply | `oc_app_settings.c`: whether Benutzen/Speichern may apply now, what the edit changed, whether the open chat stays, what the window follows (forget the Gateway's lists, reload), the node token hand-over, write failures, the status line, the pairing summary | `oc_app_settings_amiga.c`: Companion.prefs, the chat and node token files, OpenClawNode.prefs, the stored pairing (read, forget) and the node's link mode, all under the chat worker's stdio lock | `apply_prefs` in named steps (refuse, adopt, persist, node, report, follow), stopping the session, the Einstellungen window and its status |
| Proof hooks | `oc_app_proof.c`: the text of every proof hook record (SCROLLLOG=, SIDEBARLOG=, ROSTERLOG=, UNREADLOG=, ACTIVITYLOG=, RESULT=, STREAM=, REFRESH=, LINKLOG=, PAGED=, LIVE=, LOCALELOG=, SCREENLOG=) | `oc_app_proof_amiga.c`: the files: SCROLLLOG=/SIDEBARLOG= kept open for the window's life (closed in `release_window`), geometry files replaced by rename with retries, the chat worker's stdio lock where the window took it before, the composer and sidebar change detection, PROOF= startup stages and window marker | when a record is due and what goes in (view numbers, gadget boxes, counters); the paths come from `oc_app_options` |
| Transcript contents | `oc_chat_transcript.c`: loaded history and its paging state (loading/failed/out of memory, PAGED= done; whether an older page is possible, its request and end, the reader leaving the top, the newest known seq), local entries (notices, own replies, the live entry), header marker, the open chat's QUEUED/HELD messages, the assembled text | — (no system resources: the history and local entries are malloc'd and freed by `oc_ct_free`) | which notice or reply is added when, the UTF-8 → Amiga conversion of replies (`AllocVec`), the status line when memory is short |

The clipboard holds nothing between writes: `oc_chat_input_amiga_clip_write` opens iffparse.library, the clipboard unit and the IFF handle and releases them in reverse order before it returns, also when a step fails.

Resource order on exit is unchanged: the window closes, then the sidebar's
listbrowser nodes and archive roster are freed, the pens of every module
are released while the screen still exists, then the screen is closed or
unlocked; timers are cancelled in `finish_session` and closed in `main()`.

## Movable dividers

The chat window's root group holds the sidebar group, a fixed-width bar and
the conversation group; the conversation group holds the transcript group,
a fixed-height bar, the status line and the composer. Both bars are
read-only `space.gadget` objects, so a press on a bar or on the layout
spacing beside it is no gadget hit and reaches the IDCMP hook as
`IDCMP_MOUSEBUTTONS`; `oc_chat_split_amiga_input` sees every message first.

A drag draws nothing but the guide: two pixels in COMPLEMENT mode into the
window's RastPort at the position the bar would take, erased by drawing the
same rectangle again before each new position and at the end. The frame
measured at the press is kept for the whole drag, so the erase always
matches the draw. While the button is held WFLG_RMBTRAP is set (the right
button cancels instead of opening the menus) and restored afterwards.

On release the two panes get a new weight pair with `LAYOUT_ModifyChild`
and the root is laid out and drawn once with `RethinkLayout`. layout.gadget
47 clamps every weight to 100 and gives the first of two weighted children
`floor(room * a / (a + b))` pixels and the second the rest (measured
natively with a small probe window on AmigaOS 3.2), so
`oc_split_weights_for` searches the pairs 1..100 for one that lands on the
guide's pixel (on rooms up to 800 pixels at most 1 pixel off, at most 2 on
1900) and keeps the guide's proportion, which then holds when the window is
resized. The tree's default is the earlier pair 32:68; the composer's
default is its established fixed height (min = max = the old height, weight
0) and becomes a weighted pane only once its bar is moved. The least sizes
come from `oc_split_limits_for` (never above the earlier ones, so the window can
shrink at least as far as before) and, at each press, from `LayoutLimits`
of the sidebar, the conversation column and the transcript group, so the
guide never offers a size the layout would not give.

The pairs are kept per screen resolution (`WIDTHxHEIGHT`), at most eight,
most recent first, in the global variable `OpenClaw/AmiCrabLayout.prefs`:

    AMICRAB-LAYOUT 1
    640x256 tree=50:50 chat=29:71

`0` is a default split; an all-default resolution is removed. Every commit
reads the variable again, merges its own resolution and writes it with
`SetVar(..., GVF_GLOBAL_ONLY | GVF_SAVE_VAR)` (ENV: and ENVARC:). Unknown
keys and malformed lines are skipped. Companion.prefs and the settings
window are not involved; the gadgets are never rebuilt, so composer text,
cursor, marking, the transcript's selection and view, the draft and its
attachments stay.

## Module map (`src/*.c`)

| File | One line |
|---|---|
| `oc_term_screen.c` | Platform-free terminal screen: VT100/xterm parser, UTF-8 to Latin-1, scrollback ring, alternate screen, damage for blit scrolling, clipboard text (since 1.0.17). |
| `oc_term_pens.c` | Platform-free mapping of ANSI colours to a screen's pens with the contrast rule (since 1.0.17); WCAG contrast ratio, readable RGB and the Workbench, Light and Dark schemes (since 1.0.19). |
| `oc_term_keys.c` | Platform-free key and paste input of the terminal: named keys to xterm sequences, keymap text to UTF-8, filtered paste (since 1.0.17). |
| `oc_term_proto.c` | Platform-free terminal wire: request builders, frame decoder (data decoded in place), token-free hello-ok analysis (since 1.0.17). |
| `oc_term_link.c` | Platform-free terminal sessions of one connection: slots and generations, pending requests, orphans, lost connections (since 1.0.17). |
| `oc_term_grant.c` | The secret-free marker that the stored device token was approved for operator.admin (since 1.0.17). |
| `oc_term_amiga.c` | Terminal windows and their worker: login, live scope upgrade, token rotation, sessions, rings, drawing, keyboard, mouse, clipboard (since 1.0.17). |
| `oc_ws_term_amiga.c` | The terminal worker's own copy of the socket and WebSocket layers (since 1.0.17). |
| `oc_shot.c` | Platform-free screenshots: options and their settings names, hotkey text rules and the per-mode key plan, rectangle geometry, and the order of one capture (`oc_shot_flow`, with the requester's Capture/Apply/Cancel). |
| `oc_chat_attach.c` | Platform-free pictures attached to messages: one owner per PNG from Attach to the written message, and the streamed `chat.send` payload. |
| `oc_chat_thumbs.c` | Platform-free screenshot previews shown in the transcript: their life from Attach on, the bound, and the safe match with the history. |
| `oc_transcript_figure.c` | The figure marker of a picture in the shown text: format, parse, rows, strip, scrub. |
| `oc_chat_thumb_amiga.c` | Render copies of the previews the shown text names and drawing one band of one (pens or cybergraphics). |
| `oc_update_manifest.c` | Platform-free signed update manifest: strict parse, key id, channel, Ed25519 check, versions. |
| `oc_update_keys.c` | The one update key of a build: the release key slot (empty) or a test build's generated key. |
| `oc_update_prefs.c` | Platform-free update settings and state: schedule, source, ignore, last check; judgement of an offer. |
| `oc_update_net.c` | Platform-free update sources, URL and drawer rules, redirect policy, credential-free request, streaming response parser. |
| `oc_lha.c` | Platform-free LhA header lister (levels 0-2) and the check of its names against the signed manifest. |
| `oc_update_online.c` | Platform-free plan of the online update: swap manifest, space, staging name, LhA command, restart record. |
| `oc_update_online_amiga.c` | The online update's worker process: fetch, download, LhA, staging, swap; settings file; start-up record; watchdog start. |
| `oc_update_req_amiga.c` | The online update's ReAction window: offer, progress, options, info. |
| `oc_app_update_amiga.c` | The chat window's update controller: schedule, menu, consent, restart port. |
| `oc_media_fetch.c` | Platform-free Gateway media request (route, encoding, auth header line) and bounded response parser. |
| `oc_inflate.c` | Platform-free zlib decoder with a caller window and an output callback. |
| `oc_image_decode.c` | Platform-free PNG and baseline JPEG to the transcript's preview, row by row. |
| `oc_media_amiga.c` | The worker that loads one history picture from the Gateway on its own connection. |
| `oc_screen_grab_amiga.c` | Screen or rectangle to an in-memory PNG (planar, 8-bit RTG, deep RTG), preview, cancellation, drawing a preview; shared by the node and AmiCrab. |
| `oc_shot_amiga.c` | Screenshot controller: carries `oc_shot_flow` out with the broker, the windows, the pick and a worker process. |
| `oc_shot_cx_amiga.c` | The global hotkeys: unique Commodities broker, one key filter per mode with duplicate and invalid keys left off, Exchange commands, cleanup. |
| `oc_shot_req_amiga.c` | The screenshot options (Capture once, Save as defaults, Cancel, Show hotkeys ...), the hotkeys window and the review ReAction windows. |
| `oc_chat_icons.c` | Platform-free pixel art of the attachment row (camera, pages, trash can) in four logical colours, its complement for the pressed look, the image height for a screen's pixel shape and row, planar data for any pen mapping and height. |
| `oc_chat_icons_amiga.c` | The attachment row's icons as Chip RAM Intuition Images for one screen's DrawInfo pens. |
| `oc_chat_hint.c` | Platform-free hover hints of the attachment row: target under the pointer, show/restore decisions, texts. |
| `oc_shot_cue_amiga.c` | What the user sees of a screenshot on the target screen: crosshair pointer and hint of a pick (with exact restore), and the non-activating notice. |
| `oc_shot_pick_amiga.c` | Front screen, active window box, rectangle/window pick on the live screen. |
| `oc_amiga_path.c` | Absolute AmigaDOS path validation for node.invoke (explicit volume/assign, no traversal). |
| `oc_app_options.c` | Platform-free start options of the chat window: compiled connection defaults, icon ToolTypes, command-line arguments (connection overrides, proof hook paths, start hooks, screen overrides), a settings profile as the connection, the migration seed, the `T:` last-chat record and composer draft formats. |
| `oc_app_settings.c` | Platform-free Benutzen/Speichern rules: apply gate, edit comparison, kept session, what the window follows, node token hand-over, write failure and status texts, pairing summary. |
| `oc_token_file.c` | Platform-free pending bootstrap token texts: one token per binding (`BIND <host:port#ws|#wss:pin> <token>`), find, put, consume exactly the used token, forget, bind unbound tokens to their owner (legacy duplicates dropped), Speichern pruning, migration merge (#4/#5). |
| `oc_token_store.c` | Platform-free token files on disk through ops: `<path>.bind` beside the old name, migration, one locked read-modify-write per operation, atomic rewrite with `.bak` recovery, fail closed; the node's find-store-consume as one step (`take`). |
| `oc_token_store_amiga.c` | dos.library primitives for `oc_token_store` and its cross-program lock, the public semaphore `OpenClaw.tokens`; FFS name length checked. |
| `oc_app_settings_amiga.c` | The chat window's settings files: Companion.prefs, token files, OpenClawNode.prefs, stored pairing, node link mode. |
| `oc_app_start.c` | Platform-free decisions of the chat window's start and exit: first activity (no Gateway, NEWTHREAD, MESSAGE=, roster/conversation), menu item mapping, start screen choice, whether to store the window box, bounded path suffixes. |
| `oc_base64.c` | Base64 / base64url encoding for auth payloads and file transfer. |
| `oc_buffer.c` | Bounded append-only text buffer with overflow tracking (all JSON builders use it). |
| `oc_charset.c` | UTF-8 ⇄ Amiga single-byte charset conversion (ISO-8859-1 ‘Latin-1’ mapping). |
| `oc_chat_link.c` | Portable policy of the chat worker's one persistent Gateway connection: request ids unique per connection, broken-connection rule, when to reconnect. |
| `oc_chat_title.c` | Automatic chat titles as the Gateway assigns them after the first message of an unnamed chat: which rows to watch and when to re-read the roster; the client makes no model call itself. |
| `oc_chat_window.c` | Platform-free chat window rules: gadget IDs, window box on a screen, composer height, locked controls, and the window input (IDCMP message plan, scroll keys, Copy/Paste choice and texts). |
| `oc_chat_window_amiga.c` | The chat window's ReAction object tree and menu; applies the locked controls (GA_Disabled only on change); reads IDCMP messages, sets WFLG_RMBTRAP, writes the clipboard (iffparse.library only per write) and runs the composer's COPY/PASTE. |
| `oc_chat_split.c` | Platform-free rules of the movable tree and composer dividers: grab zones, the drag state machine, least sizes, the layout weights for a guide position, and the per-resolution store's text. |
| `oc_chat_split_amiga.c` | The dividers on AmigaOS: bar gadgets and grip, resize pointer, COMPLEMENT guide, applying weights with `LAYOUT_ModifyChild`/`RethinkLayout`, ENV:/ENVARC: store, proof log and boxes. |
| `oc_chat_screen_amiga.c` | The chat window's screen lifetime: own screen open/close, Workbench lock, fallback reason. |
| `oc_app_proof.c` | Platform-free texts of the chat window's proof hooks (geometry, view/composer/sidebar lines, roster, unread, activity, result, link, paged, live, locale, screen lines). |
| `oc_app_proof_amiga.c` | The chat window's proof hook files: kept-open logs, rename-replaced geometry, stdio lock, change detection, startup stages. |
| `oc_chat_send.c` | Platform-free send queue of the chat window: outbox plus running SEND/ABORT, released runs, unsent pause, run ids, Senden refusals, send status line, the Abbrechen plan. |
| `oc_chat_events.c` | Platform-free reading of the chat worker's events: routing (command, idle, run, unread, activity, session end, test), progress status texts, idle and link-change plans, the run-event and SEND-end plans, session-end and connection-test texts, the plan for every command's end, and the worker's life as the window sees it (`oc_ce_life`). |
| `oc_chat_jobs.h` | The chat worker's jobs and progress stages, shared by window and worker (portable). |
| `oc_chat_outbox.c` | Portable per-chat send FIFO, run states, ACK/reply timeouts, scoped release, and the worker's run table. |
| `oc_chat_timer_amiga.c` | The chat window's one timer: its own port and timer.device request, arm (never while one is pending), cancel, collect. |
| `oc_chat_timer.c` | Platform-free schedule of the chat window's one timer: timer.device time split, reconnect backoff (10/20/40/60 s), when a reconnect or the connection test's limit is due, and the reconnect and test-limit state (`oc_chat_retry`, `oc_chat_test_limit`). |
| `oc_chat_transcript.c` | Platform-free contents of the chat window's transcript: loaded history, local entries (notices, own replies, the live entry), the header marker per paging state, and the open chat's unsent messages; builds the text the painter shows. |
| `oc_chat_unread.c` | Portable unread markers of the sidebar: per-session marks, report-seq clear rule, bounds. |
| `oc_chat.c` | Portable chat protocol: chat.send/abort/history, sessions.list/create/patch, subscribe builders and decoders, history paging rules. |
| `oc_chat_amiga.c` | The chat worker: connection lifecycle, auth, jobs (send/history/sessions/navigate/create/rename/test), 256 KiB message buffer, 16384-token workspace; and the window's side of its protocol (start, post, abort, activity check, stop). |
| `oc_config.c` | Portable Companion configuration model: five gateway profiles, serialization, path-suffix scheme. |
| `oc_config_save.c` | The Companion.prefs save over ENV:/ENVARC: (full and partial): snapshots first, ENVARC: then ENV:, every changed file put back when a write fails; no AmigaDOS calls (host-tested). |
| `oc_config_amiga.c` | ENV:/ENVARC: persistence (ENV: via SetVar, ENVARC: atomic), partial saves, `OpenClawNode.prefs` read/rewrite, atomic one-line token files, all under the program's file lock. |
| `oc_connect_auth.c` | Signs the canonical v3 device-auth payload and emits the authenticated `connect` request. |
| `oc_connection.c` | Connection state machine: challenge-before-connect, outer event sequence gap detection. |
| `oc_credstore.c` | Checksummed credential records (v2 432 bytes with transport; v1 360 bytes read only); bootstrap→device promotion; `.old` rebind backup; the `.adp` adoption of 1.0.20 records (#117). |
| `oc_cred_adopt.c`, `oc_cred_adopt_node.c` | #117: the candidate transports of a 1.0.20 pairing from the stored configuration as 1.0.20 read it (`Companion.prefs` ENV:/ENVARC:, ToolTypes; `OpenClawNode.prefs`), and the choice between automatic and owner-confirmed adoption. |
| `oc_device_name.c` | The optional owner-chosen device name (`DEVICENAME=` in `OpenClawNode.prefs`) shared by chat (`client.deviceLabel`) and node (`client.displayName`): length, single line, Latin-1 printable. |
| `oc_drbg.c` | SHA-256 hash-chain DRBG for WebSocket keys/masks. |
| `oc_entropy.c` | Fail-closed input-event entropy collector (256-bit target, SHA-256 pool chain). |
| `oc_entropy_amiga.c` | Amiga adapter: IDCMP RAWKEY/MOUSEMOVE + EClock feeds into the collector. |
| `oc_gateway.c` | Gateway request/response JSON: connect, chat.send, challenge decoding, event classification. |
| `oc_history.c` | Loaded conversation assembled from history pages, merged by `__openclaw.seq`. |
| `oc_http.c` | HTTP WebSocket Upgrade build/validation (RFC 6455 accept check, header-injection rejection). |
| `oc_identity.c` | Ed25519 identity from seed, device id derivation; vendored Monocypher entry points. |
| `oc_json.c` | Allocation-free bounded JSON tokenizer plus the token-free validating `oc_json_find_member`. |
| `oc_keystore.c` | 70-byte checksummed identity-seed file; atomic create-only save; load-or-create. |
| `oc_install.c` | The drawer scripts `OpenClawStart SETUP` writes (`Start-OpenClawNode`, `Stop-OpenClawNode`, `Uninstall-AmiCrab`, all paths quoted), the package file lists for installers and uninstaller (including files of earlier versions an update removes), drawer validation and the `EXEC=` line replacement in `OpenClawNode.prefs`. |
| `oc_launch_amiga.c` | Detached process creation (`CreateNewProc`), single-instance control, CTRL-C stop — the engine behind OpenClawStart. |
| `oc_node_connect.c` | Node connect request (fourteen-command surface) and token-free hello-ok auth parsing. |
| `oc_live_reply.c` | Platform-free live (streamed) reply: stored text, draw coalescing (at most every 15 ticks; the timer draws the last delta), proof counters. |
| `oc_node_led_amiga.c` | The node LED button: its timer, pens, node status polling, start/stop through the installed scripts, CTRL-F name notification, NODELOG= proof marker. |
| `oc_node_led.c` | Platform-free node LED rules: pen and text label per colour/blink phase (text fallback when pens coincide), change detection, status-line announcement window, poll interval, the `Execute "<script>"` command line. |
| `oc_node_invoke.c` | node.invoke dispatcher: parsing, idempotency, SAFE/TRUSTED policy, exactly-one-result guarantee. |
| `oc_node_status.c` | Platform-free node status as the chat window's LED shows it (STARTING, CONNECTING, ONLINE only after an accepted node hello, OFFLINE). |
| `oc_node_status_amiga.c` | Exec IPC for that status: the node publishes a named public structure (`OpenClawNode.status`) it alone writes under `Forbid()`; readers accept it only from the task that carries the node's process name. |
| `oc_node_platform_amiga.c` | AmigaDOS implementations of the node commands (file I/O, system.run, IoErr mapping). |
| `oc_node_session_amiga.c` | The node's Gateway session loop: 64 KiB messages, 16 KiB wire buffer, invoke routing. |
| `oc_popup_amiga.c` | The sidebar pop-up menu window: opens a borderless window at the pointer, draws frame/title/entries with the screen pens, runs its modal input loop, closes it again. |
| `oc_popup.c` | Platform-free rules of the sidebar pop-up menu: placement on the screen, entry under the pointer, the input state machine (buttons, keys, deactivation, 30 s timeout, interruption by the worker's signal), strict right-click row resolution on the session tree. |
| `oc_png.c` | Streaming PNG encoder (zlib/LZ77, fixed Huffman, 16 KiB IDAT chunks) for screen.snapshot. |
| `oc_random.c` | Portable entropy-callback plumbing between platform adapters and consumers. |
| `oc_sidebar_amiga.c` | The session sidebar's listbrowser: rows and titles per view, the render hook (bold unread, activity symbol, drawn-row records), disclosure snapshot, in-place symbol sync, right-click hit test and target, release and selection reading, the confirmation requester, archive roster storage, proof lines. |
| `oc_sidebar_actions.c` | Platform-free rules of the sidebar's actions: mutation gate, opening a chat, tree releases, "Load more", the view switch, archive/restore checks, texts and results, the context menu, the rename title and the search text; the window's sidebar navigation state (`oc_sa_nav`). |
| `oc_sidebar.c` | Platform-free session sidebar rules: the active and archive lists (merge by the list the worker read, staleness, archive loading, archive/restore results), main key, local rename, disclosure memory, row flags/texts, the "Load more" and empty-archive rows, row height and the activity symbol's placement; the rows' marks (`oc_sidebar_marks`: unread, activity facts with the outbox's WAITING set, automatic title watches, their shared quiet check and timer need). |
| `oc_screen_mode.c` | Startup screen rules: Workbench (default) or a private screen in a user-picked display mode (`SCREEN=`, `SCREENMODE=` in Companion.prefs); fallback texts. |
| `oc_session_archive.c` | Sidebar archive (-) and restore: decides on the targeted roster row before anything is sent and builds the guarded `sessions.patch archived:true/false` request. |
| `oc_session_tree.c` | Sidebar projection: macOS-parity zones (Angeheftet/categories/Andere/Gruppen/Coding), parent/child folding, search, "Weitere laden" row. |
| `oc_sha256.c` | SHA-256 (macro-unrolled rounds for 68020 speed). |
| `oc_socket_amiga.c` | bsdsocket.library TCP transport, timed connect, AmiSSL TLS with SHA-256 certificate pinning. |
| `oc_stream.c` | Simple bounded byte-stream buffer. |
| `oc_text.c` | User-interface text: `oc_text(id)` returns the catalog text or the built-in English one; per-key placeholder check (`%s` count) on install, `%s` template filling without printf, Latin-1→UTF-8 for text that travels with Gateway strings. |
| `oc_text_builtin.c` | Generated by `scripts/catalog.py` from `catalogs/OpenClaw.cd`: the built-in English strings by message ID. |
| `oc_text_amiga.c` | `locale.library` (V38+) and `OpenCatalog(NULL, "OpenClaw.catalog", OC_BuiltInLanguage "english", OC_Version 1)`; no library, no catalog or another version leaves English. |
| `oc_tls.c` | Fingerprint parsing/formatting (64-hex / colon form) shared by GUI, node, and transport. |
| `oc_transcript_amiga.c` | The painted transcript: render hook, wrap cache, colour pens, least-drawing repaint (ScrollRaster plus uncovered rows), mouse selection with double click and drag-scrolling, scroller sync. |
| `oc_transcript_layout.c` | Portable word-wrap cache: per-visual-line start/length/role, incremental rewrap, hit testing. |
| `oc_transcript_view.c` | Platform-free rules of the painted transcript: view metrics, the follow/anchor scroll policy, selection (drag, double-click word, survival across new contents), the repaint plan. |
| `oc_transcript_style.c` | Role styles (bold/italic/color) matching texteditor.gadget TBSTYLE values. |
| `oc_update.c` | app.update manifest validation and atomic swap/rollback plan over the fixed package file list. |
| `oc_update_amiga.c` | AmigaDOS primitives for updates: streaming file SHA-256, renames, pending record. |
| `oc_websocket.c` | WebSocket framing: masked client frames, incremental fragmented-message reader, 16/64-bit lengths, oversize discard without connection loss. |
| `oc_worker.c` | Portable worker/controller event protocol. |
| `oc_worker_amiga.c` | Amiga worker process implementation (64 KiB stack, signals, cancellation). |
| `oc_ws_amiga.c` | Amiga WebSocket client: open (TCP→TLS→Upgrade with 30 s silence limit), send/receive, large-frame send. |
| `openclaw_app.c` | The ReAction chat application: the opened window and its gadget pointers, the chat state, carrying out the plans for each worker event, sidebar action and input message, when the transcript view is checked, pairing UI, the IDCMP hook and the event loop. Start options (`oc_app_options`), proof hooks (`oc_app_proof*`), the window's object tree, menu and screen (`oc_chat_window*`, `oc_chat_screen_amiga`), Senden/Abbrechen and the queue (`oc_chat_send`), settings apply (`oc_app_settings*`), the node LED, the pop-up menu, the transcript painter and contents, the live reply, the window timer, the session sidebar and its actions, the window input and clipboard, and the worker-event rules are separate modules (see "Chat window modules"). `run()` names its phases: configuration, node and Gateway paths, view/chat state, event sources, start window, initial activity, event loop (window input, menu, gadgets), and exit (session, window box, release); `apply_prefs` and `job_ended` name their steps. |
| `openclaw_node.c` | The background node main program (arguments, prefs, reconnect loop, logging). |
| `openclaw_prefs.c` | The Settings window (clicktab pages, gadgets, test/re-pair actions) and its About page (program icon via a `space.gadget` render hook — `DrawIconState` on icon.library 44+, the planar image before — plain `label.image` text, and the guide/credits buttons that start `SYS:Utilities/MultiView` asynchronously on the installed files). |
| `openclaw_start.c` | The OpenClawStart launcher/controller main program. |

## Localization

- English is built in; message IDs and the English text come from
  `catalogs/OpenClaw.cd` (CatComp/FlexCat format). Translations are
  `catalogs/<language>.ct` (ISO-8859-1). `scripts/catalog.py` generates
  `include/openclaw/oc_text_ids.h` and `src/oc_text_builtin.c` (checked in,
  so the native amake build needs no Python) and writes the binary IFF
  `FORM CTLG` catalogs (FVER, LANG, CSET, STRS) in the layout of the
  AmigaOS 3.2 catalogs.
- The chat window opens `locale.library` and the catalog once at start
  (`main`), before any window text exists, and closes it after the last
  window. `OpenCatalog(NULL, ...)` follows the user's preferred languages
  and looks in `PROGDIR:Catalogs/<language>/` before
  `LOCALE:Catalogs/<language>/`; the installers only write the program
  drawer. Each catalog string is accepted only when its `%s` count matches
  the English text and it contains no other conversion; templates are
  filled by `oc_text_fill`, never by printf.
- Catalog text is the Amiga's native ISO-8859-1. Worker errors and the
  history page's speaker labels travel as UTF-8 together with Gateway text,
  so the worker converts catalog text with `oc_text_utf8`, and the window
  converts errors back before showing them in the status line.
- Speaker headings (`You:`, `Assistant:`, `Assistant (live):` or their
  translation) are recognized by comparing with the same catalog texts, so
  colours and styles follow the language.
- Not localized: the Gateway protocol, chat content, the node log and the
  `OpenClawStart` messages (English diagnostics), and the menu shortcuts.

## Memory and size bounds

| Bound | Value | Where |
|---|---|---|
| Terminal windows | 4; per window a screen and an alternate screen of at most 255 x 160 cells (4 bytes each) and a scrollback of 256 to 10000 lines (`TERMLINES`, since 1.0.19) taken line by line as it fills, about 8 + 4 x columns bytes per full line, never below 512 KiB of free memory, a 4 KiB input and a 32 KiB output ring; the worker reassembles messages of up to 256 KiB (larger output frames are skipped with a note), 256 JSON tokens; a paste at most 64 KiB | `oc_term_amiga.c`, `oc_term_screen.h` |
| Chat WebSocket message reassembly | 256 KiB (`CHAT_MESSAGE_CAPACITY`) | `oc_chat_amiga.c` |
| Node WebSocket message reassembly | 64 KiB (`OC_NODE_SESSION_MESSAGE_CAPACITY`) | `oc_node_session_amiga.h` |
| Node wire send buffer | 16 KiB (large results are sent in pieces, 64-bit WS length) | `oc_node_session_amiga.h` |
| Node stream buffer | 8 KiB (`OC_NODE_SESSION_STREAM_CAPACITY`) | `oc_node_session_amiga.h` |
| Chat JSON token workspace | 16 384 tokens, heap (`CHAT_GATEWAY_TOKEN_CAPACITY`); covers dense 64-row sessions pages and large hello-ok frames | `oc_chat_amiga.c` |
| Node hello-ok auth tokens | 128 (rest of the frame validated token-free) | `oc_node_connect.c` |
| node.invoke params tokens | 128 | `oc_node_invoke.c` |
| node.invoke text result | `maxOutputBytes`, at most 8 KiB (`OC_NI_OUTPUT_MAX`), cut at a UTF-8 character and flagged `truncated`; platforms get 12 KiB (`OC_NI_SCRATCH_MAX`) so their own cut always lies beyond it | `oc_node_invoke.h` |
| fs.listDir result | names up to `maxOutputBytes` (8 KiB), cut between entries: plain array when complete, `{"entries":[...],"truncated":true}` when not | `oc_node_invoke.c` |
| Chat message text | 32 KiB (`OC_CHAT_TEXT_CAPACITY`), cut on a UTF-8 boundary and flagged, never silently dropped | `oc_chat.h` |
| History page | `maxBytes` 32 KiB, ≤200 entries; retry floor 4 KiB | `oc_chat.h` |
| Session roster | 256 sessions (`OC_SESSION_TREE_MAX_SESSIONS`), listed in pages of 64 | `oc_session_tree.h` |
| Send outbox | 8 messages (4 per chat) x 4 KiB, embedded in the window state; 8 tracked runs in the worker | `oc_chat_outbox.h` |
| Unread markers | 32 sessions x 192-byte key, embedded in the window state through `oc_sidebar_marks` (about 6.3 KiB); no persistence | `oc_chat_unread.h` |
| Attached pictures | 4 (drafts and unsent messages together), 2 MiB each, 4 MiB in all; memory only | `oc_chat_attach.h` |
| Transcript previews | 8, at most 160x120 RGB each, 450 KiB in all, plus one render copy per figure shown (a pen per pixel, or RGB on a deep screen); memory only | `oc_chat_thumbs.h`, `oc_chat_thumb_amiga.h` |
| Loading a history picture | one at a time; PNG/JPEG of at most 1 MiB (8192 px a side, 16 Mpx); 20 s to send, 60 s to answer; work memory about 50 KiB (PNG) or one row of JPEG blocks | `oc_media_fetch.h`, `oc_image_decode.h`, `oc_chat_thumb_amiga.h` |
| Screenshot capture | encoder state about 205 KiB, one screen row, preview at most 160x120 RGB (57 600 bytes); the raw picture is never held | `oc_screen_grab_amiga.h`, `oc_png.h` |
| Screenshot request | streamed through the 16 KiB wire buffer; no base64 copy of the PNG | `oc_chat_attach.h`, `oc_ws_amiga.h` |
| Worker stack | 64 KiB | `oc_worker_amiga.h` |
| fs.writeFile chunk | 32 KiB data per request (≤45 055 base64 chars) | `oc_node_invoke.c` |
| screen.snapshot | native size up to 1280×1024 (larger scales down); PNG capped at 2 MiB | `oc_node_status.c` | Platform-free node status as the chat window's LED shows it (STARTING, CONNECTING, ONLINE only after an accepted node hello, OFFLINE). |
| `oc_node_status_amiga.c` | Exec IPC for that status: the node publishes a named public structure (`OpenClawNode.status`) it alone writes under `Forbid()`; readers accept it only from the task that carries the node's process name. |
| `oc_node_platform_amiga.c` |
| Node log | bounded at 32 KiB | `openclaw_node.c` |
| Credential / identity files | fixed 360 / 70 bytes | `oc_credstore.h`, `oc_keystore.h` |

The WebSocket reader streams payload bytes straight into caller storage, so
a message may be far larger than the socket buffer; a message above the
caller's capacity is reported as discarded while the connection stays
usable.

## Settings tabs

The Settings tab labels are `Connection`, `Gateways`, `Amiga`, `Chat`,
`Display`, `Terminal`, `About` (German catalog: `Verbindung`, `Gateways`,
`Amiga`, `Chat`, `Anzeige`, `Terminal`, `Info`). The About page opens the installed
`AmiCrab.guide` (or `Help/<catalog language>/AmiCrab.guide`) and
`Credits.txt` with `SYS:Utilities/MultiView`.
