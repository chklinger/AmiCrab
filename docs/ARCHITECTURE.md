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
unreachable three times). A chat's next message goes out only when nothing of
that chat is in flight; an UNCERTAIN message is never resent and holds its
chat's queue until a late ACK/event resolves it or the user releases it with
Abbrechen (chat.abort for that run, then forgotten). The worker tracks the
runs it wrote in `oc_chat_run_table` and routes their events from any chat
(`oc_chat_decode_event_any`), idle or during another command, as
`OC_CHAT_AMIGA_STAGE_RUN`; a late ACK is matched by its still-unanswered
request id on the same connection (ids restart per connection, so pending ids
are dropped when it closes). Only the open chat's run draws live text.
Abbrechen is scoped to the open chat. On a HELD message it returns the text
to the composer only when the composer is empty (line breaks alone count as
empty) and only drops the message from the queue once the composer was read
back holding exactly that text; with text in the composer it refuses
(`MSG_UNSENT_KEPT_INPUT`), and an unreadable composer, a failed conversion or
text that did not arrive intact keep the message held (`MSG_UNSENT_KEPT_ERROR`,
composer as before). Nothing is sent automatically.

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

- **SAFE** (default): `system.run.prepare` reports `ask:off` only for a
  small allow list of single programs with no shell metacharacters
  (`;|&><` backquote `$` newline all disqualify): `list`, `C:list`,
  `version`, `C:version`, `SYS:Tools/TextEdit`, `SYS:Tools/Calculator`,
  `SYS:Utilities/Clock`, `SYS:Utilities/More`, `SYS:Utilities/MultiView`.
  Everything else is `ask:always` and needs an approval
  (`approved`/`approvalDecision` or the Gateway's `approvalSource`).
  `fs.rename`, `fs.delete`, and overwriting `fs.writeFile` require
  `"approved":true` (overwrite additionally `"overwrite":true`).
- **TRUSTED**: `system.run.prepare` reports `{security:full, ask:off}` for
  every command, so a Gateway with policy `full/off` forwards `system.run`
  sanitized and without approval fields. Rename/delete/append need no
  `approved`; overwriting still needs `"overwrite":true`. An explicit deny
  (`approved:false`) and the `systemRunPlan` binding stay in force.

Every executed command, every mutation, and every refusal is one line in
`T:OpenClawNode.log` with its mode, e.g.
`Run: system.run [TRUSTED] avail: exit 0`.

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
restarted. After a confirmed update, a chat window that was open is stopped
with CTRL-C and relaunched from the install drawer; an unsent composer draft
survives through `T:OpenClawComposer.draft`. Uploads arrive via
`fs.writeFile` with `offset` (strict append: the file must exist at exactly
that size, else IoErr 219 / FAILED_PRECONDITION; 32 KiB chunks) and are
verified with `fs.hash` (streaming SHA-256). `scripts/remote-update.mjs`
drives the whole flow through `openclaw nodes invoke`.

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
| `OpenClawChat.credentials` | `oc_credstore`: fixed 360 bytes — magic `OCCR`, version 1, token kind (bootstrap/device), gateway id (≤128), token (≤192), SHA-256 checksum | The chat's credential, bound to the gateway id `host:port`. Gateway profile slots 2–5 append `.2`…`.5` to the base name (slot 1 keeps the 0.6.x name). After a re-pair the old record is kept as `.old`. |
| `OpenClaw.token` | one-line text file | The chat's bootstrap token as typed into Settings (per-profile suffix as above). |
| `credentials.occr` | `oc_credstore` record | The node's credential (gateway id `local-gateway` from the launcher argument, so endpoint moves keep the pairing). |
| `gateway-token` | one-line text file | The node's one-shot bootstrap token; consumed on first pairing. |
| `OpenClawNode.prefs` | `KEY=VALUE` lines | Node settings: `EXEC=SAFE|TRUSTED`, `HOST=`, `PORT=`, `TLS=`, `TLSFINGERPRINT=`, `DEVICENAME=`. Rewritten atomically with unknown keys preserved; the node reads it at start, and a running 0.9.13+ node also re-reads `DEVICENAME=` (only that key) before each login and on CTRL-F. |
| `OpenClawUpdate.pending` | text record (≤1 KiB) | Update-in-progress marker used by the `RESTART` watchdog. |

Volatile files: `T:OpenClawNode.log` (node status/audit log, bounded 32 KiB),
`T:OpenClawComposer.draft` (composer draft across an update restart),
`T:OpenClaw-Run-...` (temporary `system.run` output capture).

## Preferences

Durable GUI settings live in the AmigaDOS environment variable
`OpenClaw/Companion.prefs` (`ENV:` via Use, `ENV:` + `ENVARC:` via
Save), written with `SetVar`/`GVF_SAVE_VAR` so nested names work with
real ENV handlers (`oc_config_amiga`). The serialized keys (`oc_config.c`)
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
own credential/token files (slot suffix scheme above). Saving or using a
profile also synchronizes the node's endpoint and pin into
`OpenClawNode.prefs` (applied at the node's next start).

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
  that only it is archived and nothing is deleted.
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
| Send queue and Abbrechen | `oc_chat_send.c`: the outbox with the running SEND/ABORT message, released runs to forget (LIFO), the 10 s pause after an unwritten message, the client run id, Senden's refusal order and queue refusal texts, the open chat's send status line, the plan for every Abbrechen (running SEND, reply abort, release, held message, running command, one-shot worker), when a held message may go back into the composer, whether it arrived intact, its status text and when it leaves the queue (`oc_chat_send_held_*`) | — (no system resources) | the composer gadget (export, clear, returning a held message), the transcript entries, posting SEND/ABORT jobs when the worker is free (`pump_outbox`, `pump_aborts`), `abort_seq` and worker cancel, the status line |
| Window and screen | `oc_chat_window.c`: gadget IDs, the window box (default, remembered, own screen), the composer height and transcript least size, which controls are locked; the window input: what an IDCMP message means (right-button trap over the tree, context press, transcript selection, deferred refresh/layout, scroll keys, entropy input), Copy's source and Paste, their status texts | `oc_chat_window_amiga.c`: the ReAction object tree and the menu (`oc_chat_window_menu`, filled from the catalog, kept in the window state; no global menu table), GA_Disabled only on change; reading an IntuiMessage (including the LAYOUT_Request* tags), the WFLG_RMBTRAP flag, the clipboard write as IFF FTXT/CHRS (`IFFParseBase`, the clipboard unit and the IFF handle exist only during one write and are released on every path), the composer's COPY/PASTE; `oc_chat_screen_amiga.c`: the own screen (mode check, `OpenScreenTags`, close with retries), the locked Workbench, the fallback reason and screen title | the window object, the opened window and gadget pointers, the IDCMP hook (carrying the input plan out: trap state, context position, scroll and layout counters, entropy), iconify, which pens and hooks go into the window, when it opens and closes (before the screen is released) |
| Settings apply | `oc_app_settings.c`: whether Benutzen/Speichern may apply now, what the edit changed, whether the open chat stays, what the window follows (forget the Gateway's lists, reload), the node token hand-over, write failures, the status line, the pairing summary | `oc_app_settings_amiga.c`: Companion.prefs, the chat and node token files, OpenClawNode.prefs, the stored pairing (read, forget) and the node's link mode, all under the chat worker's stdio lock | `apply_prefs` in named steps (refuse, adopt, persist, node, report, follow), stopping the session, the Einstellungen window and its status |
| Proof hooks | `oc_app_proof.c`: the text of every proof hook record (SCROLLLOG=, SIDEBARLOG=, ROSTERLOG=, UNREADLOG=, ACTIVITYLOG=, RESULT=, STREAM=, REFRESH=, LINKLOG=, PAGED=, LIVE=, LOCALELOG=, SCREENLOG=) | `oc_app_proof_amiga.c`: the files: SCROLLLOG=/SIDEBARLOG= kept open for the window's life (closed in `release_window`), geometry files replaced by rename with retries, the chat worker's stdio lock where the window took it before, the composer and sidebar change detection, PROOF= startup stages and window marker | when a record is due and what goes in (view numbers, gadget boxes, counters); the paths come from `oc_app_options` |
| Transcript contents | `oc_chat_transcript.c`: loaded history and its paging state (loading/failed/out of memory, PAGED= done; whether an older page is possible, its request and end, the reader leaving the top, the newest known seq), local entries (notices, own replies, the live entry), header marker, the open chat's QUEUED/HELD messages, the assembled text | — (no system resources: the history and local entries are malloc'd and freed by `oc_ct_free`) | which notice or reply is added when, the UTF-8 → Amiga conversion of replies (`AllocVec`), the status line when memory is short |

The clipboard holds nothing between writes: `oc_chat_input_amiga_clip_write` opens iffparse.library, the clipboard unit and the IFF handle and releases them in reverse order before it returns, also when a step fails.

Resource order on exit is unchanged: the window closes, then the sidebar's
listbrowser nodes and archive roster are freed, the pens of every module
are released while the screen still exists, then the screen is closed or
unlocked; timers are cancelled in `finish_session` and closed in `main()`.

## Module map (`src/*.c`)

| File | One line |
|---|---|
| `oc_amiga_path.c` | Absolute AmigaDOS path validation for node.invoke (explicit volume/assign, no traversal). |
| `oc_app_options.c` | Platform-free start options of the chat window: compiled connection defaults, icon ToolTypes, command-line arguments (connection overrides, proof hook paths, start hooks, screen overrides), a settings profile as the connection, the migration seed, the `T:` last-chat record and composer draft formats. |
| `oc_app_settings.c` | Platform-free Benutzen/Speichern rules: apply gate, edit comparison, kept session, what the window follows, node token hand-over, write failure and status texts, pairing summary. |
| `oc_app_settings_amiga.c` | The chat window's settings files: Companion.prefs, token files, OpenClawNode.prefs, stored pairing, node link mode. |
| `oc_app_start.c` | Platform-free decisions of the chat window's start and exit: first activity (no Gateway, NEWTHREAD, MESSAGE=, roster/conversation), menu item mapping, start screen choice, whether to store the window box, bounded path suffixes. |
| `oc_base64.c` | Base64 / base64url encoding for auth payloads and file transfer. |
| `oc_buffer.c` | Bounded append-only text buffer with overflow tracking (all JSON builders use it). |
| `oc_charset.c` | UTF-8 ⇄ Amiga single-byte charset conversion (ISO-8859-1 ‘Latin-1’ mapping). |
| `oc_chat_link.c` | Portable policy of the chat worker's one persistent Gateway connection: request ids unique per connection, broken-connection rule, when to reconnect. |
| `oc_chat_title.c` | Automatic chat titles as the Gateway assigns them after the first message of an unnamed chat: which rows to watch and when to re-read the roster; the client makes no model call itself. |
| `oc_chat_window.c` | Platform-free chat window rules: gadget IDs, window box on a screen, composer height, locked controls, and the window input (IDCMP message plan, scroll keys, Copy/Paste choice and texts). |
| `oc_chat_window_amiga.c` | The chat window's ReAction object tree and menu; applies the locked controls (GA_Disabled only on change); reads IDCMP messages, sets WFLG_RMBTRAP, writes the clipboard (iffparse.library only per write) and runs the composer's COPY/PASTE. |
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
| `oc_config_amiga.c` | ENV:/ENVARC: persistence via SetVar, `OpenClawNode.prefs` read/rewrite, atomic one-line token files. |
| `oc_connect_auth.c` | Signs the canonical v3 device-auth payload and emits the authenticated `connect` request. |
| `oc_connection.c` | Connection state machine: challenge-before-connect, outer event sequence gap detection. |
| `oc_credstore.c` | 360-byte checksummed credential records; bootstrap→device promotion; `.old` rebind backup. |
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
| Chat WebSocket message reassembly | 256 KiB (`CHAT_MESSAGE_CAPACITY`) | `oc_chat_amiga.c` |
| Node WebSocket message reassembly | 64 KiB (`OC_NODE_SESSION_MESSAGE_CAPACITY`) | `oc_node_session_amiga.h` |
| Node wire send buffer | 16 KiB (large results are sent in pieces, 64-bit WS length) | `oc_node_session_amiga.h` |
| Node stream buffer | 8 KiB (`OC_NODE_SESSION_STREAM_CAPACITY`) | `oc_node_session_amiga.h` |
| Chat JSON token workspace | 16 384 tokens, heap (`CHAT_GATEWAY_TOKEN_CAPACITY`); covers dense 64-row sessions pages and large hello-ok frames | `oc_chat_amiga.c` |
| Node hello-ok auth tokens | 128 (rest of the frame validated token-free) | `oc_node_connect.c` |
| node.invoke params tokens | 128 | `oc_node_invoke.c` |
| Chat message text | 32 KiB (`OC_CHAT_TEXT_CAPACITY`), cut on a UTF-8 boundary and flagged, never silently dropped | `oc_chat.h` |
| History page | `maxBytes` 32 KiB, ≤200 entries; retry floor 4 KiB | `oc_chat.h` |
| Session roster | 256 sessions (`OC_SESSION_TREE_MAX_SESSIONS`), listed in pages of 64 | `oc_session_tree.h` |
| Send outbox | 8 messages (4 per chat) x 4 KiB, embedded in the window state; 8 tracked runs in the worker | `oc_chat_outbox.h` |
| Unread markers | 32 sessions x 192-byte key, embedded in the window state through `oc_sidebar_marks` (about 6.3 KiB); no persistence | `oc_chat_unread.h` |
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
`Display`, `About` (German catalog: `Verbindung`, `Gateways`, `Amiga`,
`Chat`, `Anzeige`, `Info`). The About page opens the installed
`AmiCrab.guide` (or `Help/<catalog language>/AmiCrab.guide`) and
`Credits.txt` with `SYS:Utilities/MultiView`.
