# Changelog

## 0.9.25 - Installer found everywhere, drawer icon

- **No fixed Installer drawer.** The `Install` icon's default tool was
  `SYS:System/Installer`, where the AmigaOS 3.2 installation puts it;
  systems that keep the Commodore Installer as `C:Installer` (earlier
  releases and many updated systems) could not start it from Workbench.
  The icon now names just `Installer`, which Workbench finds through its
  command path (`C:` and `SYS:System` are both in the standard
  Startup-Sequence path).
- **Drawer icon.** `OpenClawStart SETUP`, run by both installers, gives the
  installation drawer the system's default drawer icon when it has none, on
  a fresh install and on an update, so the drawer is visible on Workbench
  without "Show all files"; Workbench places it and an open parent window
  shows it at once. An existing `<drawer>.info` (the user's own or one from
  an earlier install) is never replaced. A volume root keeps its
  `Disk.info`. The generated `Uninstall-AmiCrab` deletes the drawer icon
  only when the drawer itself is gone; its finish step now runs with
  `FailAt 21`. Programs' behaviour, chat, node and Gateway protocol are
  unchanged.

## 0.9.24 - Licence files in every installation

- **Licence texts installed.** The Commodore Installer (`Install`) and the
  Shell installer (`Install-AmiCrab`) now copy `LICENSE` and
  `THIRD-PARTY-NOTICES.txt` from the package into the chosen drawer, on a
  fresh install and on an update in place, on any volume. The Shell
  installer refuses an incomplete package drawer without them.
  `OpenClawStart SETUP` sets their protection bits (`rwd`, not
  executable), the generated `Uninstall-AmiCrab` removes them (and their
  remote-update `.new`/`.bak` leftovers), and the remote updater uploads
  them with the other documents. Programs, icon, catalog and the Gateway
  protocol are unchanged.

## 0.9.23 - Clean release tree, AmiCrab names

- **Help renamed.** The installed help is `AmiCrab.guide` (German:
  `Help/deutsch/AmiCrab.guide`); the About page, both installers, the
  uninstaller and the remote updater use the new name. Updating a drawer
  removes the `OpenClaw.guide` files of earlier versions; the generated
  uninstaller removes both names. The German installation walkthrough is
  `AmiCrab-Install.guide`; the icon sources are
  `assets/icon/amicrab_icon_art.py` and `amicrab_icon_meta.py` (the icon
  itself is byte-identical). The node keeps its OpenClaw names, the Gateway
  protocol is unchanged, and `ENVARC:OpenClaw/Companion.prefs`,
  `OpenClaw.identity`, the credentials and `OpenClaw.catalog` keep theirs.
- **One version source.** The current version is maintained only in
  `include/openclaw/oc_version.h`. The package texts (Installer script,
  Shell installer, `README.txt`, both guides, install walkthrough, Aminet
  readmes) carry `@VERSION@`/`@DATE@`, which the package stager fills in;
  `make version-check` rejects a literal current version in them and in
  the documentation.
- **One product Makefile.** The public source tree is the tree AmiCrab is
  built from. Emulator proofs, fixture servers, input and screen probes,
  Installer click helpers and internal notes moved to an internal area that
  is excluded from the source release; `make amiga-test` now builds only
  the native unit tests that run standalone on any Amiga.
- **Packaging without an emulator.** `scripts/stage-workbench-package.sh`
  takes the Installer icon made by `MakeInstallerIcon` on an Amiga
  (`INSTALL_INFO=`), and `scripts/make-source-package.sh` stages the
  source drawer `AmiCrab-<version>-src/` with a `SHA256SUMS` manifest.
- **Native amake build fixed.** `Makefile.amake` and `amake/` are
  regenerated for the program `AmiCrab` (the generator still expected the
  0.9.21 program name).
- **Documentation.** README rewritten for users first (download, install,
  build, test); `docs/ARCHITECTURE.md` checked against the code; current
  version numbers removed from documents.

## 0.9.22 - AmiCrab program, chosen install drawer

- **AmiCrab is the program.** The chat executable is `AmiCrab` (was
  `OpenClaw`, started through a launcher alias in 0.9.21) with its own
  WBTOOL icon `AmiCrab.info`: the unchanged art and stack of the
  hardware-accepted OpenClaw icon (rebuilt with the old ToolTypes it is
  byte-identical, `tests/test_app_icon.py`), no default tool. Its path
  ToolTypes are `PROGDIR:`-relative. Workbench, a dock, WBStartup and the
  Shell all start the same program; its process is named `AmiCrab`
  (OpenClawStart's update restart looks for that name). The chat sets a
  minimum stack of 64 KiB itself (`__stack`), so a start without the icon's
  stack works too. The node keeps `OpenClawNode`, `OpenClawStart`, the
  process name `OpenClaw Node`, `OpenClawNode.prefs` and
  `ENVARC:OpenClaw/Companion.prefs`.
- **The user chooses the drawer.** The Installer asks with `askdir` where
  to install and creates the drawer `AmiCrab` there (proposal `SYS:Tools`,
  giving `SYS:Tools/AmiCrab`, `OC_INSTALL_DEFAULT_DRAWER`; any volume, spaces
  allowed); a chosen drawer that already holds an installation or is named
  `AmiCrab` is used as it is. (Installer's `askdir` replaces a path that does
  not exist yet by its nearest existing drawer, so it never asks for the new
  drawer itself.) `Install-AmiCrab`
  (was `Install-OpenClaw`) takes the drawer as its argument and works
  through a temporary `AmiCrabInstall:` assign. Installing again into the
  same drawer updates it and keeps identity, credentials, tokens and
  `OpenClawNode.prefs`; in an updated drawer the replaced 0.9.21 payload
  (`OpenClaw`, `OpenClaw.info`, `Start-OpenClaw`, `Uninstall-OpenClaw`) is
  removed. Only the drawer's own node is stopped before its programs are
  replaced.
- **Fix: an update keeps the node's Gateway address.** At Average/Expert
  level the Installer rewrote `OpenClawNode.prefs` with only the chosen
  `EXEC=` line, dropping `HOST=`, `PORT=`, `TLS=`, `DEVICENAME=` that the
  chat stores there. It now passes the choice to `OpenClawStart SETUP
  EXEC=SAFE|TRUSTED`, which replaces only that line (`oc_install_set_exec`)
  and leaves the file untouched when the mode did not change.
- **Drawer-specific scripts are generated.** `OpenClawStart SETUP
  [DRAWER=]` (new, `src/oc_install.c`, host-tested in `tests/test_install.c`)
  writes `Start-OpenClawNode`, `Stop-OpenClawNode` and `Uninstall-AmiCrab`
  (was `Uninstall-OpenClaw`) with quoted absolute paths of the drawer and
  sets the protection bits of the package files there; both installers run
  it. The uninstaller stops that drawer's node, deletes only the files
  AmiCrab installs or creates there (no patterns), and the drawer only when
  it is then empty; a volume root is never deleted. `Start-OpenClaw` (the
  pre-0.9.0 node launcher name) is gone.
- **Remote updates** find the drawer through `device.info` as before;
  `app.update` accepts `AmiCrab` (program), `AmiCrab.info`, `OpenClawNode`,
  `OpenClawStart` and `README.txt`. Generated scripts and the retired names
  are refused. `scripts/remote-update.mjs` refuses nodes older than 0.9.22
  (they do not know the AmiCrab program): update those once with the
  Installer into their existing drawer.
- **Proof tools.** `InstallerAccept TYPEDIR` types the drawer into the
  Installer's askdir page through input.device and the current keymap,
  `InstallerAccept DONE` waits for the chosen drawer's completion;
  `InputInject` takes `+` for Shift. `scripts/fsuae-isolated.sh` runs proofs
  and the package stager on private copies of the VM; the prefs proof log
  records whether the About page loaded the program icon.

## 0.9.21 - AmiCrab

- **New product name: AmiCrab.** The window title is exactly
  "AmiCrab - an OpenClaw Companion for AmigaOS" (no version; the version is
  in `$VER: AmiCrab 0.9.21`, the About page and the transcript header).
  The screen title, About menu, Settings window, iconified title, About
  page, guides, readmes, Installer, credits and the German catalog
  (`OpenClaw.catalog` 1.1) use the new name; texts describe AmiCrab as an
  independent companion for OpenClaw.
- **Workbench launcher alias.** Workbench shows `AmiCrab` with the identical
  icon art: `AmiCrab.info` is a project icon (generated by
  `scripts/iconkit.py`, pinned in `assets/icon/AmiCrab.info.sha256`) whose
  default tool is `SYS:Tools/OpenClaw/OpenClaw`. Its ToolTypes and stack
  equal the former tool icon; the chat reads `PROGDIR:AmiCrab` first and
  the legacy `PROGDIR:OpenClaw` icon as a fallback.
- **Compatibility kept.** The install drawer, the program, node and script
  names, the process names (`OpenClaw`, `OpenClaw Node`),
  `ENVARC:OpenClaw/Companion.prefs`, `OpenClawNode.prefs`, identity,
  credentials, the catalog name and `$VER: OpenClawNode` are unchanged, so
  updates, autostart entries, remote updates and saved settings keep
  working. The Installers install the alias and retire the legacy
  `OpenClaw.info` (package payload); `OpenClawStart` also recognises a chat
  running under the name `AmiCrab`. Remote updates deliver `AmiCrab` and
  `AmiCrab.info` through the document path that 0.9.20 nodes already
  support and then delete the legacy icon; the node's `app.update` list
  accepts both names for later senders.
- **Package names.** `AmiCrab-<version>-Workbench` and
  `AmiCrab-<version>-src`; Installer `APPNAME` "AmiCrab <version>".
- **Proof tools.** `WBOpen` opens an icon like a Workbench double-click
  (workbench.library V44); `LaunchWindowCheck TITLES` dumps window titles
  and widths; `scripts/run-fsuae-upgrade-proof.sh` upgrades a 0.9.20
  installation to this package and launches the AmiCrab icon.

## 0.9.20 - Release preparation

- Updated the READMEs, guides, credits and About text.

## 0.9.19 — Release candidate

- **Abbrechen never loses a held message.** A message that could not be
  sent (held, Gateway unreachable) goes back into the input only when the
  input is empty. With text in the input, Abbrechen now refuses and says
  so ("Input not empty; the unsent message stays on hold ..."); before,
  the held message was discarded. If the input cannot be read or the
  text cannot be placed intact (no memory), the message also stays on
  hold and the input keeps what it had. Nothing is sent automatically.
  The held-message status now reads "Cancel returns it to the input".
  Catalog: `MSG_UNSENT_DISCARDED` (147) became `MSG_UNSENT_KEPT_ERROR`,
  `MSG_UNSENT_KEPT_INPUT` (356) is new; German translations included.
- **The sidebar's right-click menu no longer holds up the chat.** While
  it was open, replies, pages and results of the chat worker waited until
  it closed (up to 30 s). Now the worker's news (and CTRL-C) close the
  menu at once and are handled immediately; the menu then does nothing,
  so it never acts on a row that has just changed. Right-click again to
  reopen it.
- **Internal: the chat window's rules in their own modules.**
  `src/openclaw_app.c` (about 7000 lines in 0.9.18) keeps the window, its
  event loop and state; start/exit decisions, node LED, pop-up menu,
  transcript view and contents, live reply and timer, session sidebar and
  its actions, worker events and the worker's life, start options, send
  queue and Abbrechen, settings apply, window input and the proof hooks
  are host-tested modules (also built for AmigaOS by `make amiga-test`).
  The exit path waits for the worker with the same `oc_chat_amiga_stop`
  as a session stop.
- **Build.** Every Makefile rule now depends on all sources and project
  headers it compiles (e.g. `test_node_connect` on `oc_gateway.h`,
  `test_json_builders` on the text headers, `test_app_proof` on
  `oc_buffer.h`, `OpenClawNode` on `oc_config.h`, `oc_screen_mode.h` and
  `oc_tls.h`, `test_gateway_auth_amiga` on its headers at all), so an
  incremental build no longer keeps stale binaries.

## 0.9.18 — English interface, German catalog, new About page

- **English by default.** Every window text of the chat window, the
  Settings window, menus, requesters, status line, transcript markers and
  speaker headings (`You:`, `Assistant:`, `Assistant (live):`) is built in
  in English. Chat content and the Gateway protocol are unchanged.
- **German as a standard AmigaOS catalog.** `Catalogs/deutsch/OpenClaw.catalog`
  is used automatically through `locale.library` (V38+) when German is the
  preferred language in Prefs/Locale. It is looked up in the program drawer
  first (`PROGDIR:Catalogs/deutsch/`), then in `LOCALE:Catalogs/deutsch/`.
  Without `locale.library`, without the catalog, with a catalog of another
  version, or for any key the catalog lacks, the English text is shown. A
  translation whose `%s` placeholders differ from the English text is
  ignored per key, so a broken catalog can never crash a template. The
  German texts now use real umlauts (ISO-8859-1).
- **About page.** Project → About OpenClaw … opens the Settings window on
  its About page (German: Info). It shows the installed program icon
  (full colour on OS 3.5+, the classic image on older systems), the name,
  version and date, author, a note that this is an independent community
  client and not an official OpenClaw release, and the MIT license, as
  plain formatted text instead of read-only buttons. Two buttons open the
  installed guide (`OpenClaw.guide`, or `Help/deutsch/OpenClaw.guide` with
  the German catalog) and `Credits.txt` (credits, MIT license, third-party
  notices) in MultiView; a missing file or viewer is reported in the
  status line.
- **Installer and update.** Install (Commodore Installer, English or German
  following the Installer's language), Install-OpenClaw and
  Uninstall-OpenClaw handle the guide, the German guide, `Credits.txt` and
  the catalog in `SYS:Tools/OpenClaw`. They never change the user's Locale
  preferences or anything in `LOCALE:`. `scripts/remote-update.mjs` uploads
  these files separately (verified, then renamed into place), so a 0.9.17
  node can be updated too.
- **Diagnostics in English.** `T:OpenClawNode.log` and the messages of
  `OpenClawStart` are English (not localized). Saved `Companion.prefs`
  files start with an English comment; their format is unchanged.
- **Build.** `catalogs/OpenClaw.cd` (CatComp/FlexCat format) is the single
  source of the message IDs. `scripts/catalog.py` generates
  `include/openclaw/oc_text_ids.h` and `src/oc_text_builtin.c`, checks the
  translations, and writes the binary IFF catalogs byte-compatible with the
  AmigaOS 3.2 catalogs. `make test` includes `catalog-check` and
  `test_text`; `make catalogs` builds the package catalog.
- The Connection and Gateways pages keep their layout; only their texts
  follow the language.

## 0.9.17 — new application icon

- The OpenClaw program has its own icon again: a small beige CRT monitor
  with a coral lobster pincer on its screen and a turquoise speech bubble.
  When the icon is selected, the screen lights up, the pincer gets
  highlights, the bubble shows an ellipsis and the power LED turns on.
- Full colour on AmigaOS 3.5 and newer (ColorIcon). Older Workbenches show
  the classic 3-plane image in the Workbench's own pens; it looks best with
  eight or more colours (MagicWB-style palette).
- The icon keeps the previous ToolTypes and stack size; only the imagery
  changes. Updating with the Installer replaces the icon in
  `SYS:Tools/OpenClaw`.
- Build: `OpenClaw.info` is generated on the host, byte-reproducibly, from
  the pixel and metadata sources in `assets/icon/`
  (`scripts/iconkit.py`). No bitmap or older icon is used as input, and the
  result is checked against the pinned SHA-256 in
  `assets/icon/OpenClaw.info.sha256`. `make test` includes the icon tests,
  and the package proof checks the installed icon through `icon.library`.
- The chat names the assistant generically: replies are headed
  `Assistent:` (live: `Assistent (laufend):`), and the colour setting in
  Einstellungen → Anzeige is labelled `Assistent`. Previously the client
  showed a fixed personal assistant name. Chosen colours and styles are
  kept. Otherwise chat, node and installer behave as in 0.9.16.

## 0.9.16 — chat jobs keep running next to busy programs

- The chat window's jobs (connecting, the session list, loading a chat,
  sending, the reachability test in Einstellungen) now run at the window's
  own priority instead of one step below it. A program that keeps the CPU
  busy at the same priority (for example a compiler or a demo started from
  the same Shell or Workbench) could previously starve the job completely:
  the window stayed responsive, but the list or chat did not load, not even
  as far as the first network connection, until that program finished.
- The job never runs above the window: a window started at -1 runs its jobs
  at -1. The background node is unchanged (one step below its launcher,
  never below -128). No other priorities, timeouts or security settings
  change.

## 0.9.15 — automatic chat titles after the first message

- A new chat (sidebar `+` or a child chat) now gets a short, meaningful
  name after its first message, like in the macOS app and Control UI, e.g.
  "Neue Sitzung" becomes "Wetter morgen in Berlin". The Gateway generates
  and saves the name (`displayName`) with one utility-model request per
  chat; the Amiga makes no model call of its own.
- New chats use the native chat key of the macOS/iOS app
  (`agent:<id>:ios-amiga-<32 hex>`, previously `agent:<id>:amiga-<32 hex>`),
  which is what the Gateway names automatically. Keys never change after
  creation; chats created before 0.9.15 keep their `amiga-` keys and
  existing names.
- After the first acknowledged message of an unnamed chat, the window reads
  the roster's first page quietly (the activity check's `sessions.list`)
  shortly after the reply and then after 5, 10, 20 and 40 s, at most five
  times and never beyond 5 minutes, until the row carries a saved name. Only
  that row's name changes in place: no reorder, no busy state, and the title
  field follows unless it is being edited. A named chat starts no watch,
  and nothing is read once the name is there.
- An explicit name (Umbenennen, or a rename in another client) always wins:
  the Gateway never replaces a saved name, and the watch ends as soon as the
  roster shows it.
- An unnamed native chat shows as "Neue Sitzung" in the sidebar until its
  name arrives, like an unnamed dashboard chat.

## 0.9.14 — chat names visible with differing system and screen fonts

- With a system font smaller than the screen font (for example Topaz 11
  and Helvetica 15) every chat name in the session tree stayed empty: the
  rows were sized for the window font while the list drew with the taller
  screen font, so no character fit. Rows are now sized for the tallest of
  window, screen and drawing font, including the font the list actually
  draws with, and the tree is rebuilt once if that font is taller.
- Version only: 0.9.13 behaviour is otherwise unchanged; the device-name
  follow still requires a node publishing 0.9.13 or newer.

## 0.9.13 — running node follows a changed device name

- After a changed or cleared device name is saved in Einstellungen
  (`Benutzen` or `Speichern`), a running background node adopts it without
  reboot, restart or new pairing. The chat sends the node CTRL-F as a hint,
  and only to a node that publishes version 0.9.13 or newer. The node
  re-reads only `DEVICENAME=` from its own `OpenClawNode.prefs`.
- The node logs in again only when idle: no request is being served, no
  partial frame is buffered, and nothing has happened for 5 s. It closes
  normally (1000), skips the reconnect backoff, and keeps the same identity
  and credential. One change produces at most one re-login. Switching back
  before the node was idle cancels it, and an unreadable prefs file never
  renames the node.
- Every login re-reads the name, so a missed signal is applied at the next
  reconnect. Endpoint, TLS pin and trust mode still apply at the node's
  next start.
- Status line: `Node meldet sich mit neuem Namen neu an`. With an older or
  stopped node it still says `Node-Name gilt nach Neustart`.

## 0.9.12

- Restore the last open chat after a graceful restart, including updates.
  Verify the saved chat on the same Gateway before enabling Send; report
  the fallback to the main chat if it is missing or archived.

## 0.9.11 — activity symbol before the chat name

- Keep the hourglass visible before long chat names and during quiet runs.

## 0.9.10 — sidebar activity symbol

- A small hourglass before a chat's name in the session tree (after its
  indentation) shows
  that a run of that chat is working right now, whichever chat is open and
  whichever client started it (this Amiga, the macOS app, Control UI,
  channels). It disappears when the run ends, is aborted, or fails. Bold
  stays reserved for unread replies; both can show at once. Abbrechen is
  unchanged and still acts only on the open chat. A long name is cut on the
  right; the hourglass always stays visible.
- Only confirmed runs show it: an own message once the Gateway acknowledged
  it (not while queued, sending, uncertain after a lost connection or
  silence, or held), runs of other clients from their Gateway run events,
  and sessions.list rows with a live run (`hasActiveRun` and status
  `running`, not `queued`). Several runs of one chat keep it until the last
  one ended.
- It shows from the actual start of a run, also when it begins with a tool
  call and no text, and stays for long silent tools: silence is not taken
  as an end. After 45 s without an event the worker quietly reads the
  roster on its idle connection; the Gateway's live run state confirms the
  run or ends it. Only a run that neither events nor a roster have
  confirmed for 15 minutes is dropped as a last resort.
- It never sticks: an end, abort or error removes it, a roster that reports
  the chat idle removes it (a queued row does not), and a lost connection
  hides other clients' runs until the reconnect, after which a roster check
  shows the still running ones again. Late frames of an ended run are
  ignored. Own runs now also count tool and lifecycle frames as activity,
  so a long tool call no longer makes the message "uncertain" after 10
  minutes.
- The roster check posts no command: status line, Abbrechen, the title
  field, selection, scroll position, folding and the input focus stay as
  they are, and any user command interrupts it. Archive and restore are
  unchanged.

## 0.9.9 — sidebar archive and context menu

- The "Neuer Thread" button above the session tree is gone. A bar below the
  tree has "Archiv" on the left and "+" and "-" on the right.
- "+" creates an independent chat (no parent, never under the open or the
  main chat) and opens it.
- "-" archives the selected chat after a confirmation that names it. Only
  that chat changes (sessions.patch archived:true with its sessionId,
  lifecycle revision and expectedArchived:false); nothing is deleted. It is
  refused with a reason, without any request, for the main session, a chat
  that is still working or has messages in flight, a row without sessionId,
  and a chat that still has active child chats (archive those first). The
  row leaves the list only after the Gateway confirmed.
- "Archiv" shows the archived chats instead (read-only, flat, own search
  and paging) and becomes "Aktiv". There, right-click a chat and choose
  "Wiederherstellen" (archived:false for exactly that chat).
- Right-clicking a chat in the active tree offers "Neuer Unterchat": a new
  chat whose parent is exactly the right-clicked chat.
- Needs a Gateway whose sessions.list accepts "archived" and whose
  sessions.patch accepts archived/expectedArchived (verified against
  OpenClaw 2026.12.14). An older Gateway refuses these requests; the client
  then shows the Gateway's message and changes nothing. Not versioned yet.

## 0.9.8 — unread chat markers

- Chats with a reply you have not seen yet are shown in bold in the session
  sidebar. Bold is cleared only once that chat's newest history has been
  loaded and shown; a click alone, a failed load, or a reply that arrives
  while the chat is still loading leaves it bold. Markers follow the session,
  not the row, so search, folding, and roster refreshes keep them.
- Not tracked: messages missed while the chat was closed or disconnected, user
  messages without a reply, and replies with no text. Markers are not saved
  across restarts. See docs/ARCHITECTURE.md, "Unread markers".

## 0.9.7 — composer focus after sending

- Return keyboard focus to the composer after pressing Send.

## 0.9.6 — optional own screen

- Choose Workbench or a dedicated full-screen Chat screen in Settings.
- Select a native screen mode; fall back to Workbench if it cannot open.

## 0.9.5 — composer focus and device name

- Preserve the composer focus while replies arrive.
- Add a configurable device name; per-message origin requires Gateway support.

## 0.9.4 — taller chat composer

- The chat composer shows one additional line at the screen font size.

## 0.9.3 — responsive sending

- A send no longer occupies the chat until its reply is complete: the
  worker's send ends with the Gateway's acknowledgement and the reply arrives
  as events of that run (session key + run id) on the same connection.
- Senden stays available: further messages of a chat whose reply is pending
  wait in order (shown as "Du (wartet)"), at most 4 per chat and 8 in total;
  a full queue keeps the text in the composer. Other chats can be opened and
  can send independently; only the open chat's reply is drawn. A switch
  requested during a Gateway command takes effect after that command; a
  send click during the transition leaves the draft in the composer.
- Status "Nachricht angekommen - warte auf Antwort" after the acknowledgement.
  No acknowledgement within 60 s, a lost connection, or no activity of the run
  for 10 minutes is reported as unclear, never as failed, and nothing is sent
  again; a late acknowledgement or reply still completes it. The chat's queue
  waits until then or until the user releases it with Abbrechen.
- Abbrechen acts only on the open chat's own message or run. Changing
  Gateway profiles waits until open messages have been resolved, so queued
  messages cannot go to a different Gateway.

## 0.9.2 — persistent chat and node controls

- Reuse the authenticated chat connection across requests without replaying
  a message whose delivery is uncertain.
- Show the local node's connection state and start or stop it from the chat.

## 0.9.1 — first public beta

- Public quick start, buildable source archive with Monocypher and its license,
  and portable test fixtures. No change to chat or node features from 0.9.0.

## 0.9.0 — initial private beta

- Generic package: no gateway address, gateway id, or owner-specific value is
  compiled in or shipped. A fresh installation asks for the Gateway address in
  Projekt/Einstellungen > Verbindung before it connects; the background node
  starts only once a Gateway is configured.
- Licensing: MIT License (same as OpenClaw) and `THIRD-PARTY-NOTICES.md`; the
  Workbench package carries both as `LICENSE` and `THIRD-PARTY-NOTICES.txt`
  (shipped in the package drawer, not installed).
- The installer always installs to `SYS:Tools/OpenClaw`; a remote update
  replaces the start and stop scripts with the packaged ones, which name this
  drawer. Existing installations keep their Gateway, pairing and settings.
- The node takes its Gateway only from `OpenClawNode.prefs` (written by
  Einstellungen). Without `HOST=` it writes a hint to `T:OpenClawNode.log`
  and stops.
- Complete documentation under `docs/` (installation, user guide,
  architecture, building, testing, release process, troubleshooting).
- Source package (`scripts/make-source-package.sh`) with SHA-256 manifest
  next to the Workbench package.

## 0.8.9 — reconnect at startup

- If the Gateway is not reachable when the chat window opens (for example
  directly after booting), the chat retries by itself after 10, 20, 40 and
  then every 60 seconds until sessions and history are loaded.
- An interrupted TLS handshake is retried again; only missing AmiSSL and a
  certificate-pin mismatch stop at once.
- Verified on hardware: after a TLS endpoint restart in the middle of a
  session, chat and node reconnected within seconds.

## 0.8.8 — one-token pairing, longer session list

- Pairing in one step: the Gateway token typed into Einstellungen >
  Verbindung pairs both the chat and the background node. An unpaired node is
  started right away; an already paired node is left alone.
- The session list is no longer limited to 64 rows: "Weitere laden … (n von
  m)" loads further pages of 64, up to 256 sessions.
- History paging proof passes again (fixture crash, geometry-file race and an
  outdated oversized message fixed).

## 0.8.7 — bounded connection test, address changes

- "Verbindung testen" always ends with a result: 30 s HTTP upgrade limit,
  150 s GUI watchdog, explicit "Keine TLS-Antwort" message for TLS against a
  plain port.
- After a profile's address or port changed, the chat re-pairs with the
  stored token and keeps the previous record as `.old`.

## 0.8.6 — Einstellungen window

- Checkboxes show the stored state when the window opens; Benutzen/Speichern
  keep the open conversation; the window no longer forces itself to the front.

## 0.8.5 — node login with large Gateway greetings

- The node no longer rejects a `hello-ok` with more than 1024 JSON elements
  (normal with many connected clients); only `type` and `auth` are extracted.

## 0.8.4 — system-drawn transcript

- The transcript is drawn with `Text()`, `SetSoftStyle` and screen pens on
  every screen type; role colours are chosen from the screen palette.
- Cached line layout, incremental redraw of changed lines, `ScrollRaster`
  scrolling.

## 0.8.3 / 0.8.2 — transcript selection

- Exact pixel hit-testing, incremental selection drawing, word selection by
  double click; copy via Bearbeiten/Kopieren or Right-Amiga+C, paste into the
  composer via Bearbeiten/Einfügen or Right-Amiga+V.

## 0.8.1 — WSS with AmiSSL 5.27

- Optional `wss://` per Gateway profile with a mandatory SHA-256 certificate
  fingerprint, checked before the HTTP upgrade or any credential is sent.
  No fallback to plaintext; TLS 1.2 minimum.
- Saving a profile also writes host, port, TLS and pin to `OpenClawNode.prefs`.

## 0.7.x — native settings, rename, roster robustness

- 0.7.0: native Einstellungen dialog (Verbindung, Gateways, Dieser Amiga,
  Chat, Anzeige, Info), up to five Gateway profiles, `ENV:`/`ENVARC:`
  `OpenClaw/Companion.prefs`, ToolTypes as migration fallback.
- 0.7.1–0.7.3: visible build identity, safe role colours, flicker-free
  transcript tiles.
- 0.7.4: the composer stays usable while a reply streams.
- 0.7.5: automatic restart after a confirmed remote update, draft preserved.
- 0.7.6: preferences written through AmigaDOS `SetVar`; unscoped session list
  like the macOS app.
- 0.7.7: dense 64-row session lists fit the JSON workspace.
- 0.7.8: rename chats (`sessions.patch`), main session first, "Andere" group.

## 0.6.x — macOS-style window, history paging, remote update

- 0.6.0: session tree sidebar like the macOS Companion, "Neuer Thread",
  search.
- 0.6.1–0.6.10: multi-line composer, live commentary, scrollbars, Installer
  user levels and simulation, byte-bounded history, ReAction deferred refresh.
- 0.6.11: paged history (`offset`/`nextOffset`, merged by `__openclaw.seq`).
- 0.6.12: live messages from other clients (`sessions.messages.subscribe`),
  bottom-following transcript on AmigaOS 3.2.3.
- 0.6.13: every `node.invoke` answered exactly once, AmigaDOS error texts,
  full-resolution PNG screenshots, less streaming flicker.
- 0.6.14: node trust modes `EXEC=SAFE`/`EXEC=TRUSTED`, chunked uploads,
  `fs.hash`, `app.update` with verified swap, rollback and restart
  confirmation.

## 0.5.0 — detached node

- `OpenClawStart` creates the node as its own process "OpenClaw Node"
  (no console, own stack and locks); reconnect with backoff; status log in
  `T:OpenClawNode.log`; entropy-based identity creation in the chat window.

## 0.3.x — first hardware releases

- 0.3.3: UTF-8 ↔ Amiga character set conversion.
- 0.3.4: replies delivered only in the final chat event are displayed.
- 0.3.5: Commodore Installer package that preserves identity and credentials.
