# AmiCrab - User Guide

This guide covers AmiCrab, the native OpenClaw
companion for AmigaOS 3.x on m68k; the window title is "AmiCrab - an
OpenClaw Companion for AmigaOS". The chat is the program `AmiCrab` with
its own icon `AmiCrab.info` (the same picture as the former OpenClaw icon)
in the drawer you install it to; the background node keeps its OpenClaw
names (`OpenClawNode`, `OpenClawStart`, `OpenClawNode.prefs`), and
`ENVARC:OpenClaw/Companion.prefs` holds the settings as before. The user interface is
**English by default**; the English texts are built into the program. An
optional German catalog is installed as well and is used automatically
when German is your preferred language (see "Language"). This guide
quotes the real English labels; where it helps, the German label follows
once in parentheses.

Requirements: AmigaOS 3.x, a TCP/IP stack with `bsdsocket.library`
(e.g. Roadshow), a reachable OpenClaw Gateway, and — only for encrypted
`wss://` connections — the AmiSSL 5 runtime (the application is built
against AmiSSL 5.27). `SYS:Utilities/MultiView` is needed to open the
guide and the credits from the About page.

## Installation

Run the Commodore `Install` script from the package drawer (it uses
the Commodore Installer of your operating system, found by Workbench as
`SYS:System/Installer` or `C:Installer`). It asks where to
install: AmiCrab gets its own drawer `AmiCrab` in the drawer you pick
(proposed `SYS:Tools`, so `SYS:Tools/AmiCrab`); any volume works, also with
spaces in names. Picking the drawer of an existing installation (up to
0.9.21: `SYS:Tools/OpenClaw`) updates it in place. The installers give the
drawer a drawer icon when it has none; an existing drawer icon, also your
own, is kept. Without the Installer,
open a Shell in the package drawer and enter `Execute Install-AmiCrab`
(installs into `SYS:Tools/AmiCrab`) or
`Execute Install-AmiCrab "Work:My Tools/AmiCrab"` (any drawer). The
Installer

- asks for the user level (Novice/Average/Expert), can show what it
  would do without writing anything (pretend mode), and states whether the
  destination drawer will be created or updated before anything is copied;
- at Average/Expert level asks for the background node's trust mode
  (SAFE or TRUSTED, see below) and keeps an existing choice on updates;
- never replaces your identity, credentials, tokens, or
  `OpenClawNode.prefs`;
- never changes your Locale preferences or anything in `LOCALE:`.

Installed programs: `AmiCrab` with `AmiCrab.info` (the chat application;
start it from its icon, a Shell, a dock or WBStartup), `OpenClawNode`
(background node), `OpenClawStart` (launcher), and the scripts
`Start-OpenClawNode`, `Stop-OpenClawNode` and `Uninstall-AmiCrab`, which
the installer writes for exactly this drawer (quoted full paths). Start
the node with `Execute "<drawer>/Start-OpenClawNode"`; the same line in
`S:User-Startup` starts it automatically. `Uninstall-AmiCrab` stops the
node and removes only what AmiCrab installed or created in its drawer. Also installed: `README.txt`, `AmiCrab.guide`
(English AmigaGuide), `Credits.txt`, `LICENSE` (MIT),
`THIRD-PARTY-NOTICES.txt`, `Help/deutsch/AmiCrab.guide`
(German AmigaGuide) and `Catalogs/deutsch/OpenClaw.catalog` (German user
interface).

The chat remembers the last open conversation after a clean close or
Companion update on the same Gateway and profile. A missing or archived
chat falls back to the main chat with an explicit status message
(`Last chat not available - main chat opened`). A network error is not a
reason to switch chats. The resume record is kept in T:, so this does not
change the configured startup chat after an Amiga reboot.

## Language

- **English is built in.** Every label and message exists in the program
  itself; no file is needed for English.
- **German** comes as a standard Amiga catalog:
  `Catalogs/deutsch/OpenClaw.catalog` in the AmiCrab drawer. `locale.library`
  opens it automatically when German (`deutsch`) is a preferred language
  in `Prefs/Locale`. To switch, put `deutsch` at the top of the preferred
  languages, save, and restart AmiCrab. To go back to English, remove
  `deutsch` from the list (or place English above it) and restart.
- **Fallback:** if `locale.library` cannot be opened, no catalog for the
  preferred language is installed, or the catalog has a different version
  than the program expects, the program stays English. A single string
  missing from the catalog is shown in English.
- **Guides:** `Open guide ...` on the About page opens
  `PROGDIR:Help/<catalog language>/AmiCrab.guide` (e.g.
  `Help/deutsch/AmiCrab.guide`) if it is installed, otherwise the English
  `PROGDIR:AmiCrab.guide` (up to 0.9.22 the help was called
  `OpenClaw.guide`; an update removes it).
- The installer never changes your Locale preferences or `LOCALE:`.
- The node log (`T:OpenClawNode.log`) is a diagnostic log and is not
  translated; its wording does not follow the language setting.

## The chat window

The window has three areas:

- **Session sidebar** (left): a tree of your Gateway sessions with a search
  field (`Search`) above it and a bar below it (`Archive`, `+`, `-`; see
  "The session sidebar"). Above the transcript are an editable title field
  for the selected chat and the button `Rename`.
- **Transcript** (right, top): the conversation, drawn with the system font.
  `You:` prefixes your messages, `Assistant:` the assistant's. While a reply
  is running, live commentary is shown (`Assistant (live):`) and the status
  line reads `Receiving reply ...`; after the reply finishes the window
  reloads the canonical conversation, so progress messages remain visible
  beside the final answer.
- **Composer** (right, bottom): a multi-line text field. **Return inserts a
  newline; only the Send button submits.** Buttons:
  - **Node LED** (left of Send) — green after the local node signs in to the
    selected Gateway; click to stop it. Red means it is not connected; click
    to start it, or restart a running disconnected node. Blinking yellow means
    a start, sign-in or stop is in progress. This does not disconnect the chat.
  - `Send` — send the composer text (`chat.send`). Messages above 32 KiB
    are refused with `The message is too long`.
  - `Cancel` — cancel the running reply (`chat.abort`).
  - `Clear` — clear the composer.

While a job is running, a second Send or a session switch answers
`Please wait: a job is still running`; you can keep typing the next
message meanwhile.

### Selection, copy, and paste

- Drag with the left mouse button over the transcript to select text; the
  selection is shown inverted. A double-click selects the word under the
  pointer.
- `Edit/Copy` (menu) or **Right-Amiga+C** copies the selection to
  the clipboard (`Selected text copied`; with nothing selected:
  `Nothing selected to copy`).
- `Edit/Paste` or **Right-Amiga+V** pastes clipboard text into the
  composer (`Text pasted into the message`). Pasting is only possible
  after login (`Paste is possible after sign-in`).

Note on menus: the application uses standard Intuition menus created with
GadTools. No MagicMenu-specific behavior is documented in the sources; if
you run a menu patcher such as MagicMenu, the menus are whatever that patch
makes of standard menus (unverified).

### Menus and keyboard reference

| Menu | Item | Shortcut (Right Amiga +) | Action |
|---|---|---|---|
| Project | `Settings ...` | E | Open the settings window |
| Project | `About AmiCrab ...` | ? | Open the settings window on the About page |
| Project | `Quit` | Q | Quit |
| Edit | `Copy` | C | Copy transcript selection |
| Edit | `Paste` | V | Paste into the composer |

With the German catalog the menus read `Projekt` (`Einstellungen ...`,
`Über OpenClaw ...`, `Beenden`) and `Bearbeiten` (`Kopieren`, `Einfügen`).

Other input: Return in the composer inserts a newline; scrolling the
transcript to the very top loads older history; explicit scrolling stops
the "follow newest line" mode, scrolling back to the bottom resumes it.

## The session sidebar

- The **main session is always the first row**.
- Below it come sections in this order (only sections that have content are
  shown): `Pinned`, one section per named category, `Other` (everything
  uncategorized), `Groups`, `Coding` (German catalog: `Angeheftet`,
  `Andere`, `Gruppen`, `Coding`). The main session reads `Main session`
  (`Hauptsitzung`), an unnamed new chat `New session` (`Neue Sitzung`)
  until the Gateway names it. Child sessions (subagents, runs)
  are folded under their parents like in the macOS app.
- The search field `Search` filters the tree.
- Below the tree is a bar with `Archive` on the left and `+` and `-` on the
  right:
  - `+` creates a new, independent chat (it has no parent chat) and opens it.
  - `-` archives the selected chat after you confirm it in a requester
    (`Archive|Cancel`). Only that chat is archived; nothing is deleted, and
    you can restore it later. The main session cannot be archived. A chat
    that is still working (or whose messages are still being sent), and a
    chat that still has active child chats, are refused with a short reason
    in the status line; archive the child chats first. If the Gateway
    refuses or the connection fails, the chat stays in the list and the
    status line says why.
  - `Archive` switches the sidebar to the archived chats; the button then
    reads `Active` and switches back. The archive is a read-only flat list
    with its own search text and its own `Load more ...` row. Clicking an
    archived chat does not open it; the open conversation stays as it is.
- Right-click a chat in the tree for its context menu. The menu's title
  shows exactly which chat it acts on:
  - in the normal tree: `New child chat` creates a new chat below exactly
    that chat and opens it;
  - in the archive: `Restore` puts exactly that chat back into the
    normal tree. A chat whose parent chat is archived too is restored only
    after its parent (`Restore the parent chat first`).
  Release the right button on an entry, or release it and click an entry.
  Esc or a click elsewhere closes the menu. Section headers have no menu.
- Archiving needs a current Gateway (OpenClaw 2026.12.14 was verified). An
  older Gateway without archive support answers with an error, which is
  shown; nothing is changed or simulated.
- To rename: select a session, edit the title field, press `Rename`.
  Empty titles are refused (`The chat name must not be empty`), over-long
  ones too (`The chat name is too long`).
- Sessions are loaded 64 at a time. If the Gateway has more, the last row
  reads `Load more ... (64 of 150)` (numbers vary); clicking it loads
  the next 64, up to 256 sessions total. Loaded sessions are kept across
  refreshes.
- Selecting a session immediately loads its history. While the window is
  idle it subscribes to the session, so messages added by other clients
  appear live at the bottom.
- **Bold** session names mark chats with a new reply you have not seen yet:
  your own message's reply, or a reply caused by another client or channel
  (macOS app, Control UI, Telegram, cron, ...). The name stays bold until that
  chat's newest messages have actually been loaded and shown, not just when
  you click it. The chat you have open is not marked while its replies appear
  there anyway. Replies that arrived while the Amiga was off or disconnected
  are not marked, and markers are not kept after the program quits.
- A small **hourglass** before a session name (after its indentation;
  a long name is cut on the right, the hourglass stays) means a run of that chat is
  working now: your own message once the Gateway accepted it, or a run
  started elsewhere (macOS app, Control UI, a channel). It disappears when
  the run finishes, is aborted, or fails. A queued or not yet acknowledged
  message does not show it, and neither does a message whose delivery is
  unclear after a lost connection. It shows from the start of the run, also
  while it is busy with a tool before writing any text, and stays during
  long silent tool calls (the program then quietly asks the Gateway every
  45 seconds whether the chat still runs). While the Amiga is disconnected
  other clients' runs are not shown; after the reconnect the still running
  ones appear again.

### History paging

The window opens with the newest page of the conversation and loads older
pages when you scroll to the top. Markers you may see in the transcript:

- `[Older messages: scroll up]` — more history exists; scroll up to load
  it.
- `[Loading older messages ...]` — a page is being fetched.
- `[Older messages not loaded; scroll up again to retry]` — the fetch
  failed; scroll up again to retry.
- `[Beginning of the conversation]` — you have reached the start.
- `[Not enough memory: older messages are not loaded]` — the Amiga is out
  of memory for more history.
- `The reply could not be displayed` — a single message was too large
  to decode and was replaced by this placeholder.

## Settings window

Open with `Project/Settings ...` (Right-Amiga+E). The window has the
tabs `Connection`, `Gateways`, `Amiga`, `Chat`, `Display`, `About`
(German catalog: `Verbindung`, `Gateways`, `Amiga`, `Chat`, `Anzeige`,
`Info`) and the bottom buttons:

- `Use` — apply: writes `ENV:OpenClaw/Companion.prefs` (valid until
  reboot). Status: `Used (ENV: only, until restart)`.
- `Save` — save: writes `ENV:` and `ENVARC:OpenClaw/Companion.prefs`
  (permanent). Status: `Saved (ENV: and ENVARC:)`.
- `Cancel` — discard changes.

Use/Save keep the currently open conversation unless you changed
the start session or the active gateway (host:port).

### Page `Connection`

Settings of the **active** gateway profile:

- `Address` — Gateway host name or IP.
- `Port` — Gateway port.
- `Secure connection with AmiSSL (wss://)` — checkbox enabling TLS.
- `Certificate SHA-256` — the mandatory certificate fingerprint for wss://
  (64 hex digits, colons allowed). See "Secure connections" below.
- `Gateway token` — paste the pairing token here (see "Pairing").
- `Test connection` — reachability test; ends with a clear message in
  every case (success: `Gateway reachable (challenge received)`); a
  watchdog aborts after 150 s (`Test: no answer (time limit 150 s)`).
- `Re-pair ...` — forget the pairing for this profile. It asks for a
  second click (`Re-pair removes the pairing; click again`), then
  reports `Pairing removed; enter a token and press Use, then Send pairs
  again`.
- A pairing status line: `Pairing: paired (device token)`,
  `Pairing: pending (start token saved)` (bootstrap token stored,
  approval pending), `Pairing: not paired`,
  `Pairing: file belongs to another Gateway`, or
  `Pairing: file unreadable`.

### Page `Gateways`

Manage up to five saved gateway profiles (`At most 5 Gateways`), each
with `Name`, `Address`, `Port`, the AmiSSL checkbox, and
`Certificate SHA-256`:

- `New` — add a profile (`Gateway added`).
- `Remove` — delete the selected profile (`Gateway removed`; the last
  one cannot be removed: `The last Gateway stays`).
- `Make default` — make the selected profile the default
  (`Default Gateway set`).

Each profile keeps its own credential and token files, so switching
profiles never mixes pairings.

### Page `Amiga` (this Amiga / the background node)

- `Device name` — an optional name for this Amiga, up to 32 printable
  characters (umlauts allowed, no control characters, no leading or
  trailing space). It is stored once as `DEVICENAME=` in
  `OpenClawNode.prefs` and used by both the chat window and the background
  node. The node uses it as its display name (otherwise `Workbench Amiga`).
  Since 0.9.13 a running node adopts a changed or cleared name automatically
  after `Use` or `Save`, without a restart or new pairing. It waits
  until it has been idle for about 5 seconds, so a running command is never
  interrupted, then logs in again with the same pairing. The status line
  adds `; node signs in again with the new name`. An older running node, or
  a node that is not running, uses the name at its next start (`; node name
  applies after restart`). Only the name is applied live: address, TLS and
  trust mode still need a node restart. Depending on the Gateway version,
  its list of paired devices may keep the name stored at pairing time; this
  is the same as after a node restart. The chat keeps its existing sender
  name, `OpenClaw Amiga`, and sends the separate label on its next
  connection if the Gateway supports it. The Gateway can then show the
  label as the origin of a message; it is a self-chosen label, not a
  verified host name or a permission, and changing it never changes the
  pairing.
- `Trust mode TRUSTED (every command without approval)` — checkbox for the
  node's trust mode; writes `EXEC=SAFE` or `EXEC=TRUSTED` into
  `OpenClawNode.prefs` (`Saved: EXEC=SAFE` / `Saved: EXEC=TRUSTED`). Note
  shown: `Applies after the node restarts (Start-OpenClawNode)` — the node
  applies it on its next start. If the file is missing:
  `No OpenClawNode.prefs found (default: SAFE)`.
- A pointer to the node log: `Log: T:OpenClawNode.log`.

**What TRUSTED allows:** in SAFE mode (default) the node runs only a small
list of harmless programs without approval (`list`, `version`, and a few
`SYS:Tools`/`SYS:Utilities` programs); everything else — including any
command line with redirection, pipes, or backticks — needs an approval
registered at the Gateway, and `fs.rename`, `fs.delete`, and overwriting
writes need `"approved":true`. In TRUSTED mode the node tells the Gateway
that **every** command may run without approval, and renames, deletes, and
appends need no approval either (overwriting a file still requires the
explicit `"overwrite":true` flag). Choose TRUSTED only if the agent may do
anything on this Amiga; AmigaOS has no permission model to contain it.
Every executed command and every refusal is logged with its mode to
`T:OpenClawNode.log`.

### Page `Chat`

- `Default session` — the session key opened at start (default
  `agent:main:main`).
- `History per page` — history entries requested per page (0–200, default
  200; 0 skips loading history at start).
- `Live updates of the session` — checkbox: subscribe to the session for
  live updates while idle.
- `Remember window position (Workbench)` — checkbox: remember the window
  position and size on the Workbench.
- `Own screen instead of Workbench` — checkbox: the chat opens on its own
  private full-screen Intuition screen instead of the Workbench. `Mode ...`
  opens the system ScreenMode requester (ASL) with the display modes that are
  actually installed on this Amiga, including width, height and colours; pick
  for example the 800 x 600 mode of an RTG card. Nothing is changed in the
  monitor settings, and no mode is built in. The line next to the button
  shows the chosen mode; `Cancel` in the requester keeps the previous one.
  The choice takes effect at the **next start** of the chat. On its own
  screen the chat window fills the whole screen below the screen title bar;
  menus, Settings and requesters open on the same screen. Use the screen
  depth gadget at the right of the screen title bar, Left-Amiga+M (cycle
  screens) or Left-Amiga+N (Workbench to the front) to switch to the
  Workbench. Iconifying is not offered on the own screen. The remembered
  Workbench window position is kept separately and used again when you
  switch back to the Workbench.
- If the own screen cannot be used at start (the mode is not available, for
  example after a monitor driver was removed, too little memory, or the chat
  window does not fit), the chat opens on the Workbench instead and says why
  in the status line, the transcript, the Workbench title bar and on this
  page (`Own screen: ... Using Workbench; see Project > Settings > Chat`).
  The stored choice is kept so it can be corrected here.

### Page `Display`

Separate presentation for your own messages (`You`) and the assistant's
(`Assistant`): a color chosen from the screen palette (shown as
`Screen palette colours, exactly as they are drawn` — at most the
first 16 pens), `Bold`, `Italic`, and `System colour` (use the
system text color instead of a palette pen). Colors are stored as RGB and
mapped to the nearest pen of the current screen at runtime.

### Page `About`

Also opened by `Project/About AmiCrab ...`. The page shows:

- the program icon (`PROGDIR:AmiCrab.info`; full colour with
  `icon.library` 44 or newer, otherwise the classic image; without an icon
  the text stands alone),
- the name `AmiCrab` and `Version <version> (<date>)` of the running program,
- `Native OpenClaw companion for AmigaOS 3.x`,
- `Developed by Christian Klinger and Dobby,` / `his OpenClaw Assistant.`
  (German: `Entwickelt von Christian Klinger und Dobby,` /
  `seinem OpenClaw-Assistenten.`; two lines on the page),
- `An independent companion for OpenClaw, not an official OpenClaw
  project release.`,
- `Free software under the MIT License.`

and two buttons:

- `Open guide ...` — opens the AmigaGuide in `SYS:Utilities/MultiView`:
  `PROGDIR:Help/<catalog language>/AmiCrab.guide` if it is installed,
  otherwise `PROGDIR:AmiCrab.guide`.
- `Credits & licenses ...` — opens `PROGDIR:Credits.txt` in MultiView.

MultiView is started in the background; the status line reports
`Opened: ...`, `Not installed: ...` (the file is missing) or
`MultiView could not be started` (for example when
`SYS:Utilities/MultiView` is missing).

## Pairing with one token

Pairing connects this Amiga's device identity to your Gateway. Since 0.8.8
one token pairs both the chat and the background node:

1. Use the Gateway authentication token accepted by your Gateway for this
   initial pairing. Do not paste a setup code into this field. Treat the
   token like a password and do not include it in bug reports.
2. In `Settings > Connection`, paste it into `Gateway token` and press
   `Use` or `Save`. The status reports where the token went, e.g.
   `; token stored for chat and node` and
   `; node started: approve pairing on the Gateway` — if the node was not
   yet paired, it receives the same one-shot token and is started via
   `Start-OpenClawNode` automatically. An already-paired node is left
   untouched.
3. Send your first message. The window shows
   `Waiting for pairing approval ...` until you **approve the pairing on the
   Gateway**. In the Gateway UI or with `openclaw devices list`, identify
   this Amiga and approve its request (`openclaw devices approve <request-id>`).
   If you also want node actions, approve the separate node request if your
   Gateway presents one.
4. After approval the Gateway issues a durable device token, which the
   Companion stores; the bootstrap token is not needed again.

First start on a machine without an identity: the window asks
`New identity: please type and move the mouse (0/256)` — type and move the
mouse until 256 entropy bits are collected; then
`New device identity created. The first message needs pairing approval on
the Gateway; afterwards restart the node with Start-OpenClawNode.` is
shown. The identity file (`OpenClaw.identity`) is shared by chat and node;
one identity per Amiga.

Note: the Gateway keeps **one node registration per device**. Run one
`OpenClawNode` process at a time; use `Stop-OpenClawNode` /
`Start-OpenClawNode` rather than parallel node processes.

## Secure connections (WSS)

Plain `ws://` is fine on a trusted LAN. For everything else enable
`Secure connection with AmiSSL (wss://)` and enter the Gateway
certificate's SHA-256 fingerprint:

1. Install the AmiSSL 5 runtime on the Amiga.
2. Get the certificate's SHA-256 fingerprint from the machine that runs the
   Gateway (for a certificate file:
   `openssl x509 -in cert.pem -noout -fingerprint -sha256`).
3. Enter it under `Certificate SHA-256` — 64 hex digits, with or without
   colons.
4. `Test connection`, then `Save`.

The pin is **mandatory** for wss:// and is checked before any credential is
sent. A wrong pin, a missing certificate, or missing AmiSSL fails closed —
the Companion never falls back to an unencrypted connection. Saving or
using a profile also writes the endpoint, TLS flag, and pin into
`OpenClawNode.prefs`, so the background node uses WSS after its next
restart. Enabling TLS on the same host:port keeps your pairing; a WSS
endpoint on a different port is a new endpoint and pairs once.

## Remote update

Updates are delivered through the Gateway (`app.update`), normally driven by
`scripts/remote-update.mjs` from the development machine. The node verifies
every uploaded file's size and SHA-256 before anything is swapped, keeps
`.bak` copies, and rolls back automatically if the new node does not come
online in time. Your identity, credentials, tokens, and
`OpenClawNode.prefs` are never touched by an update. After a confirmed
update, an open chat window is restarted automatically; an unsent composer
draft survives the restart.

## The node log: `T:OpenClawNode.log`

The background node writes one status line per event, always in English
(the log is diagnostic and does not follow the language setting) —
connects (`Connected to the Gateway`), reconnect attempts
(`; retrying in seconds: ...`), its transport
(`Transport WS without TLS` / `Transport WSS with AmiSSL and certificate
pin`), its trust mode (`Execution mode SAFE: approvals as before` /
`Execution mode TRUSTED: every command and file change without
approval`), every executed command and refusal (`Run: ...` /
`Error: ...`), and update progress. Message content is never logged. The
log is kept in `T:` (RAM, cleared at reboot) and bounded at 32 KiB.

The node log is a diagnostic log and is not localized: its fixed ASCII
wording (quoted above exactly as written) is the same whatever language
the user interface uses.

## Shell commands

- `Execute Start-OpenClawNode` — start the background node (detached; the
  Shell window may be closed afterwards).
- `Execute Stop-OpenClawNode` — stop it (CTRL-C, clean WebSocket close).
- `OpenClawStart STATUS` — return code 0 if the node runs, 5 otherwise.

## Gateway display name

A saved Gateway node name takes precedence over the live name. On Gateway 2026.12.14 an operator can align it with the local name using the exact device ID and node.rename. The chat does not request operator.pairing.
