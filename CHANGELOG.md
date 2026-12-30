# Changelog

Versions are Major.Minor.Build: Major for large steps of development,
Minor for the release cycle, Build for the state of development. A
release keeps the build number it was tested as, and every release
raises at least Minor over the previous public release (or starts a new
Major). The entries are grouped by Major.Minor and listed by build.

The last public release was 0.9.25. The builds 1.0.1 to 1.0.15 were
developed and handed out for testing as 0.9.26 to 0.9.40; their packages
and archives keep those names, and the 1.0 numbers below only show where
their changes belong. Development continues with 1.0.16.

## 1.0 - Development cycle after 0.9.25

### 1.0.26 - Node pairing and GitHub updates

- **Gateway token entry (#35).** Typing a second character could clear
  the masked field. The field now retains the token as you type.
- **First-time node pairing (#129).** An empty token could prevent the
  node from sending its first approval request. The node now uses the
  verified pending token. Replaced or forgotten tokens are not reused.
  Existing chat and node pairings are preserved.
- **GitHub updates (#128).** The updater can reuse verified connections
  for same-host redirects and between the update check and the download.
  It reconnects if needed and closes held connections when the user
  declines. Manifest signatures and archive verification remain mandatory.
- **Release acceptance (#129).** Before every release a clean new
  installation without identity, settings or credentials is tested:
  chat and node are each paired for the first time, both connections
  and their reconnection after a restart are shown. The update of an
  installation with existing pairings is tested as well; neither test
  replaces the other or the host tests.

### 1.0.25 - Updated guides and readmes

- **Both guides describe the current AmiCrab (#126).** The English and
  German AmigaGuide now have their own chapters, reachable from the
  contents, for sending and unsent messages, the chat list, resizing the
  window areas, attachments and drag & drop, screenshots, the Gateway
  terminal (rights, approval, revocation, limits), Settings (Use, Save,
  Cancel and the NTSC layout), menus and keyboard shortcuts, and the
  update from 0.9.25 by hand. `README.txt` points to the four task
  chapters.
- **Readmes and installation guide brought up to date (#126).**
  `README.txt` and the Workbench and Source readmes describe the changes
  of 1.0.22 to 1.0.24 and state the SAFE rules and the Cancel behaviour
  correctly; `AmiCrab-Install.guide` explains the change from 0.9.25.
- The programs are unchanged apart from their version and date.

### 1.0.24 - Unsent messages, longer chat lists and safer restarts

- **A follow-up goes out at once; Cancel only stops (#122, #82).** A
  further message in the same chat no longer waits for the running reply.
  It is sent as soon as no message of that chat is being written and no
  older one is still unwritten; messages are still written one at a time
  and in order, and a message whose delivery is unclear is never sent
  again. Cancel stops the running reply or send and never takes a message
  back into the input; **Edit > Unsent message to input** does that
  explicitly, only into an empty input and only when all attachments fit.
- **Unsent messages survive closing AmiCrab (#122).** Every message the
  Gateway has not confirmed is saved with its attachments in `T:` when
  AmiCrab quits and restored at the next start into the same profile and
  chat. A restored message is never sent on its own; one that may already
  have arrived is shown as "You (not confirmed)" and never sent again. If
  the messages cannot be saved, the window stays open and says so, and
  Quit tries again. A second AmiCrab leaves the first one's messages alone.
- **The chat list reaches more main chats (#123).** After a start or a
  Gateway change AmiCrab loads as many pages as were used before on that
  Gateway, or one more page while the first shows fewer than 16 main
  chats; at most four pages (256 rows). A full list says so ("List full: n of
  total chats") and no chat is skipped on the next reload. The setting is
  now called "Messages per history page".
- **A released reply never blocks a later one (#71).** After a lost
  connection, releasing a reply whose end was unclear could keep a place
  in the background task until AmiCrab was restarted. Such places are now
  always given back, in order, and a release that finds no room is refused
  instead of being lost.
- **The node keeps its start arguments complete after an update (#97).**
  When an argument could not be kept for the restart after `app.update`,
  it was dropped silently and later arguments moved. The node now keeps
  all arguments or none: if the restart command cannot be built, an update
  that needs a restart is refused before any file is changed.
- **Image downloads and the node LED keep time across the clock wrap
  (#113).** The 32-bit tick counter wraps on 30.12.2026; an image download
  no longer ends at once or misses its limit then, and the node LED no
  longer sticks at "stopping" when the clock is set back.
- **The settings window fits NTSC 640x200 (#124).** When even the compact
  layout does not fit, the screenshot hotkeys move to the Appearance page.
  PAL 640x256 and larger screens keep their layout; saved settings and
  pairings are untouched.
- **Uninstall-AmiCrab removes AmiCrab's own leftovers (#98).** Files left
  by an interrupted write or update (`.bak` records, the terminal grant
  marker, `AmiCrabUpdate.pending`/`.result`) are deleted by name, so the
  drawer is recognised as empty. Foreign files stay.

### 1.0.23 - Update watchdog, settings layout and chat list fixes

- **The update watchdog finds its own AmiCrab on AmigaOS 3.2 (#8).**
  AmigaOS 3.2 reports a different segment count for a started program, so
  the watchdog took its own AmiCrab for a foreign process and never asked
  it to quit. AmiCrab is now recognised by its process, name, CLI and the
  program it was started with, on AmigaOS 3.1 and 3.2 alike; a foreign or
  reused process is still never touched.
- **Save, Use and Cancel stay visible on PAL screens with tall fonts
  (#63).** With large screen fonts the settings window reached into its
  bottom border, which on AmigaOS 3.2 holds the sizing gadget, and the
  lower half of the buttons was hidden. The border is now measured as it
  is placed, and when even the small layout does not fit, a compact layout
  puts the status beside the buttons.
- **Archiving refuses a chat that changed meanwhile (#120).** If a chat
  changes while the archive question is open, a yes no longer archives the
  old state: AmiCrab refuses it, says why and reads the list again; it never
  retries on its own. A refusal, local or from the Gateway, stays on the
  status line through the following list reload. Unchanged chats are
  archived exactly once, as before.
- **A chat keeps its activity symbol while a background job still runs
  (#116).** When one run of a chat ended, the chat lost its symbol even if
  the Gateway still counted another job of the same chat as running. AmiCrab
  now checks the chat list at once and keeps the symbol until the Gateway
  reports the chat idle. Activity whose run is not known is shown with the
  outline hourglass. Other chats are not affected.

### 1.0.22 - Stabilisation and review fixes

- **`system.run` no longer blocks the node (#14 C-H2, C-M1).** A command
  runs under a limit (the request's `timeoutMs`, otherwise 120 s); on expiry
  or cancel it gets CTRL-C/CTRL-D and the answer says `timedOut:true`.
  Meanwhile the node keeps its connection (pings, cancel) and answers other
  requests "busy". SAFE and approval checks are unchanged. Command lines with
  line breaks or control characters are refused.
- **Bounded `system.run`, follow-up review (#14).** The run now ends a
  margin (break grace, cleanup, answer) before the Gateway's own wait
  expires; a wait too short for that is refused before anything starts or is
  approved. A lost connection breaks the command at once. A command whose
  end the node cannot confirm never reports success, and nothing it may
  still use is freed or deleted; its `T:OpenClaw-Run-<n>` files are cleared
  by a later run once it has ended, and their number is never reused. A
  replay of a timed-out or cancelled run says so instead of "ok". The run
  is timed by the E-clock, so setting the clock no longer cuts it short.
  One rule for command lines everywhere (also `system.run.prepare`): no
  control characters including C1 bytes, no leading `.`, no trailing `+`.
- **Bounded `system.run`, second review (#14).** The node never breaks a
  shell only because it uses an output handle at the old address: after a
  fast exit another shell may own that memory. A shell counts as the run's
  only while the run's output file is still held, and it is checked again
  right before the break. Unclear lock errors never lead to a break or to
  freeing anything. The answer margin now covers two polls and the end check
  never runs over its 2 s. A missing `T:` is reported as such.
- **A failed save leaves the saved settings as they were.** `Save` writes
  `ENVARC:` first; when `ENV:` could not be set afterwards, the new
  `ENVARC:` stayed, so a failed Save still changed the saved settings. Now
  `ENVARC:` gets its old contents back (or is removed again when there was
  none), also for the Screenshot options and the window position on quit.
  `ENV:` is protected the same way: a failed `SetVar` may leave it partly
  written, so its old contents are put back too (also for `Use`, which
  still never touches `ENVARC:`). Should a put-back fail as well, the status
  line says "Not saved; ENV:/ENVARC: may be inconsistent, retry".
  A settings file in `ENVARC:` or `ENV:` that exists but cannot be read
  (also a passing read error) stops the save before anything is written,
  so it is never replaced or removed; no settings text is written that
  could not be read back.
- **Questions no longer stop the chat (#29 A-30, #42 B-W19).** The
  archive question of `-` and the ScreenMode requester of the Settings held
  AmiCrab's window task while they were open, so the worker's news waited
  and the Gateway connection could drop. The archive question is now read
  by the event loop; a "yes" archives only when exactly that chat may still
  be archived at that moment ("Not archived: the chat list changed
  meanwhile; try again"). The ScreenMode requester runs on a process of
  its own; until it is closed the Settings window cannot be used, saved or
  closed, and a quit waits for it.
- **The context menu cannot hang (#33 B-W10).** A context menu that never
  became active waited without limit, holding terminal, hotkeys and timers.
  It now ends after 30 s by its own timer, and terminal, hotkey, file
  requester, update and Settings events close it like the chat's news.
- **Terminal refusals by their code (#39 B-W16).** A refused terminal is
  explained by the Gateway's error code (`AGENT_SELECTION_REQUIRED`); the
  installed Gateway's fixed refusal texts count only together with the code
  they come with (`UNAVAILABLE`, `INVALID_REQUEST`), and anything else
  shows the Gateway's own words. When the approval cannot be remembered on
  the Amiga, the terminal window says that the next terminal will ask
  again.
- **Screenshot without identity (#43 B-W20).** Without a device identity
  the screenshot button and hotkey no longer say "Open a chat before
  taking a screenshot" but that no identity exists yet; the options
  requester names the same reason.
- **Node LED and the status line (#44 B-W7).** A click on the node LED no
  longer writes over the status of a running chat command.
- **The Update menu always answers (#46 B-W9).** `Check for updates` and
  `Update options` say when updates are not available or the options
  window could not be opened; the terminal says when it has no memory
  instead of doing nothing.
- **SAFE asks more often (#13, #16, #17).** Without an approval SAFE now
  runs only `C:Version` without arguments and `C:List` without `TO` (or a
  lone `?`); bare `list`/`version`, `Version NAME`, patterns, control
  characters and the interactive TextEdit, Calculator, Clock, More and
  MultiView need an approval. In both trust modes `fs.*` refuses the
  node's and the chat's own identity, token, credential, prefs and update
  files (also their `.tmp`/`.old`/`.bak` siblings and names cut by FFS).
  Writing, new drawers, renaming and deleting in system locations (C:,
  S:, L:, LIBS:, DEVS:, ENV:, ENVARC:, REXX:, CLASSES:, LOCALE:, FONTS:,
  KEYMAPS:, PRINTERS:, STORAGE: and the same drawers at the top of any
  volume), on the node's own programs and `app.update` take more than a
  caller's approval, so the Amiga node refuses them. Conflicting approval
  fields let a deny win; a request that repeats a key or spells a key with
  `\u` escapes is malformed. TRUSTED is unchanged.
- **`system.run` in a working directory (#47, #50, #51, #54, #55).** A
  `cwd` is applied (an absolute AmigaDOS path; in SAFE only with an
  approved plan for exactly that directory, and the program must then be
  named by an absolute path). The command gets a 32 KiB stack. Request
  limits no longer expire at once when the Amiga's millisecond clock
  wraps; the node times them by the E-clock. An id answered before no
  longer keeps a slot busy for good. A replay of an ended run carries its
  exit code and flags, and the same idempotency key with another command
  line or directory is refused.
- **Whole `node.invoke` results (#48, #56, #57).** Structured answers are
  never cut inside their JSON; a long drawer listing ends after the last
  whole entry and says `truncated` (big drawers no longer fail with error
  103). Text and command output are cut at whole UTF-8 characters and
  escapes instead of failing with "result too large". A `\u0000` in a
  path, data or command line is refused instead of shortening it.
- **The node keeps its device token (#52).** A hello-ok without a new
  device token no longer ends a session that logged in with the stored
  one; a different device token replaces the stored one.
- **Pairings bound to their Gateway and transport (#4, #5, #49).**
  Pending start tokens (`OpenClaw.token`, `gateway-token`) are kept per
  Gateway in `<name>.bind`, bound to host, port and plain or TLS with its
  pin; old one-line files are moved there on first use. A pending token is
  only sent to its own Gateway and only spent once that Gateway accepted
  it; a pairing forgotten or replaced while an approval was pending does
  not come back. Credential records now hold Gateway id, device token and
  transport together. AmiCrab and
  OpenClawNode share locks for the token files and `OpenClawNode.prefs`;
  a busy or unclear file changes nothing. A leftover `.bak` no longer
  blocks pairing, an interrupted pairing is recovered, and `Re-pair`
  removes the backup too, so a forgotten pairing stays forgotten.
- **Settings save what they report (#4, #5, #6, #11, #12, #20).** A
  damaged option line (window, colours, history, ...) keeps its default
  instead of dropping every Gateway. After a failed write the status says
  what was not saved and the window stays open; a typed token is kept for
  the next try. A profile keeps its token and credential files when
  another profile is removed. After a Gateway switch no terminal opens on
  the previous Gateway, and `Use` or `Save` with an unchanged address
  keeps the Gateway id the chat was started with, so new terminal windows
  open again. Settings files are read and written under one file lock.
- **Token field and Re-pair (#35, #45).** The Gateway token field shows
  `*` for each character; neither the gadget nor its undo buffer holds the
  token. `Re-pair` needs its second click within 10 s, acts on the
  connection shown in the window, and asks for `Use` first when that
  connection is not applied yet.
- **Shortcuts and PAL layout (#34, #63).** Every window label has its own
  keyboard shortcut in English and German. When the screen font is too
  wide, the Settings tabs and, if needed, the whole window use topaz 8.
- **Online update (#8, #9, #10, #15, #53, #61).** The watchdog sees an
  AmiCrab started from a Shell too, never starts a second AmiCrab, sends
  CTRL-C only to the AmiCrab it launched, and undoes files only after a
  proven exit; "already running" no longer undoes a good update. Its note
  says what happened (undone, undo failed, not undone). The restart waits
  while a picture or file is attached. `OpenClawNode.prefs` is replaced
  only when the new file is in place, never over a write-protected one,
  and the installers keep a user's Gateway and trust lines. Drawer names
  with pattern or quote characters are refused. Connect, TLS handshake and
  send have their own limits (30, 90, 30 s), so slow 68030s finish the
  handshake; a clock wrap no longer ends a download.
- **Bounded shutdown (#7, #21).** A Gateway that stopped reading no longer
  holds the chat, terminal or screenshot: CLOSE ends after about 3 s,
  PONG and PING are bounded, and while AmiCrab waits for a worker the
  status line says so.
- **One locked memory pool (#19).** AmiCrab's and OpenClawNode's tasks
  allocate from vbcc's shared pool under one lock; parallel allocations
  could corrupt it before.
- **Chat robustness (#1-#3, #22-#28, #30-#32).** An answer that cannot be
  decoded ends the request at once with "Gateway error" instead of a 60 s
  wait. Restored chats under another key spelling load; large final
  messages end their run and mark it unread; a refused
  `sessions.describe` or archive list is told from a lost connection. The
  transcript is painted only by the window's task and text changes are
  measured once. Fold choices stay with their session after a re-sort,
  waiting or held own messages keep the own heading, and failed pictures
  are remembered (128) instead of being loaded again; their retries are no
  longer swallowed by the shared timer.
- **Terminal robustness (#36-#38, #59, #61, #62).** A paste waiting for
  room no longer keeps the window busy. A request without an answer for
  60 s of reading drops the connection (time a slow window holds the
  link back and clock changes do not count); a refused input ends that
  session. CSI keeps 32 parameters, REP writes at most a row per
  sequence, and a copy joins wrapped rows without a line break. Windows
  waiting for a worker that had no memory end with a message, and login
  secrets are wiped from the buffers.
- **Screenshots (#40, #41).** HAM6, HAM8 and Extra Half-Brite screens are
  captured in their real colours; a capture and a preview no longer close
  each other's cybergraphics base; a short row read stops the capture
  instead of encoding old memory. Failed starts free what they made.
- **Checked.** Host tests for every ticket, also under AddressSanitizer
  and UBSan (ThreadSanitizer for the memory pool and the pairing), among
  them the save with every write failing in turn (the put-back of
  `ENVARC:` included). The native node test sends `system.run` with a
  limit that covers the reply margin and names the exact reason of a
  failure. The locale proof binds its verdict to the hash of the exact
  AmiCrab binary and reaches the `About` tab by clicks; proofs keep every
  file below their own staging root. AmiCrab, OpenClawNode and
  OpenClawStart cross-built with vbcc (`vc -notmpfile -c`, direct vlink).

### 1.0.20 - Terminal defaults and window menus

- **A Terminal page in Settings.** `Project > Settings ... > Terminal`
  holds the defaults for new terminal windows: scrollback 256, 1000 (the
  default), 5000 or 10000 lines, and Workbench colours, a light or a dark
  background. `Save` keeps them, `Use` keeps them until the Amiga starts
  again (also when AmiCrab is started again meanwhile), `Cancel` drops the
  change, as on every other page. Settings of 1.0.19 (`TERMLINES=`,
  `TERMCOLOURS=`) are taken over as they are.
- **New windows take the defaults, open windows keep theirs.** A terminal
  window starts with the defaults as they are when it opens. Changing the
  defaults later never touches windows that are already open.
- **The window menu is the window's own.** `Settings > Scrollback` and
  `Settings > Colours` of a terminal window now change only that window:
  not the defaults, not another window and no settings file (in 1.0.19
  they changed all windows and were saved). Each window's check marks
  show its own choice. A shorter scrollback still drops only the oldest
  lines, the place you are reading stays, and the memory rule for low
  memory is unchanged.
- **Restore defaults.** The new `Settings > Restore defaults` item gives
  that one window the current defaults.
- **Use is not saved by quitting.** Quitting AmiCrab with a moved or
  resized window wrote all current settings into `ENVARC:`, which made a
  `Use` permanent. It now writes only the window position, into each
  settings file that exists.
- **Texts.** New English and German texts for the page, its notes and the
  menu item.
- **All seven tabs fit.** With the new Terminal tab the Settings window on
  a 640x256 PAL screen left out the `About` (`Info`) tab. The window now
  measures its tab row in the screen font and opens wide enough for it.
- **Checked.** Host tests for the quit save (only `WINDOW=` changes, a used
  terminal choice stays in `ENV:` and never reaches `ENVARC:`) and the seven
  Settings pages, also under AddressSanitizer and UBSan. Native FS-UAE
  proofs on PAL four colours and on a 16-bit Picasso96 screen click the
  Terminal page itself: two windows with their own menu choices, Cancel,
  Use, a third window with the new defaults while the first two keep
  theirs, Restore defaults in one window, Save, quitting and starting
  again. The 1.0.19 scrollback proof now expects the window-only menu.
  The localization proof shows every tab and the About page on PAL in
  English and German.

### 1.0.19 - Terminal scrollback and readable colours

- **Scrollback beyond 256 lines, chosen by you.** The terminal window's
  scrollback was fixed at 256 lines, so the start of long output such as
  `openclaw status` was gone before it could be read. The new `Settings`
  menu of every terminal window offers 256, 1000, 5000 or 10000 lines;
  1000 is the default. The choice applies to all open terminal windows at
  once and to every later one. Fewer lines drop the oldest ones at once;
  more lines let the scrollback grow from then on.
- **Memory only as it is needed.** Nothing is reserved when a window
  opens. Each line is stored when it leaves the screen, without its blank
  end: an empty line costs a few bytes, a full 80-column line about 330.
  Once the scrollback is full, the oldest line makes way and its memory is
  reused. `Clear scrollback`, a program's clear (ESC [3J) and closing the
  window give the memory back.
- **Safe when memory runs short.** The scrollback never takes the last
  512 KiB of free memory (on an Amiga with chip memory only, of chip
  memory). Below that it stops growing and reuses its oldest lines, so it
  holds fewer lines; the shell, the window and the chat keep working, and it
  grows again when memory is free.
- **Your place stays.** While you read back, new output no longer moves
  what you see; the scroller follows. Resizing a window moves lines into
  the scrollback and back without losing any. Full-screen programs on the
  alternate screen add nothing to it. Several windows each keep their own
  scrollback.
- **Readable colours.** Every text colour is now drawn so that it reaches a
  contrast of at least 3:1 to its background (WCAG). Cyan, white and grey
  on the grey Workbench were hard or impossible to read. On a deeper or RTG
  screen they are now drawn in a darker shade of the same colour. On a
  four-colour screen they are drawn in the readable pen nearest to them.
  The same goes for blue on black and for colours on coloured backgrounds.
  The screen's palette is never changed.
- **Light or dark background.** `Settings > Colours` offers `Workbench
  colours` (the screen's own, like an AmigaShell window; the default), a
  `Light background` (black on white, or the lightest pen; on four colours
  it keeps blue readable on white) and a `Dark background` (light grey on
  black, or the darkest pen).
- **Kept like the other choices.** The two settings are stored as
  `TERMLINES=` and `TERMCOLOURS=` in `ENV:` and `ENVARC:`
  `OpenClaw/Companion.prefs`. Only those two lines are written; every other
  line stays as it is. Saving the settings window or the window position
  keeps them. New English and German menu texts.
- **Checked.** Host tests for the history (status-like output with wrapped
  lines and its first line still there beyond 256, rollover, the reader's
  place, a new size while reading, resize, alternate screen, ED 2/ED 3/RIS,
  two screens, low memory down to none, every byte given back, a
  low-memory fuzz run), the contrast rule and schemes on four pens and on a
  deep screen, and the settings lines. These run also under AddressSanitizer
  and UBSan. Native FS-UAE proofs on PAL four colours and on a 16-bit
  Picasso96 screen cover the long output, the menu, the colours (contrast
  measured on the grabbed pixels), a second window, low memory and a
  restart.

### 1.0.18 - Gateway terminal with several agents

- **The terminal opens on a Gateway with several agents.** Before, a
  Gateway whose config lists more than one agent refused
  every terminal window after the access was approved: "Multiple agents are
  configured, but this operation has no explicit owner." With a default agent
  in the config, the window opened in the default agent's workspace
  instead, even from another agent's chat. Now every window names its owner
  explicitly in `terminal.open` (`agentId`): the agent of the chat it was
  opened from, read from that chat's session key (`agent:<id>:...`) the way
  the Gateway reads it. Nothing is guessed and nothing is fixed to `main`.
- **Independent windows of different agents.** The owner is fixed when the
  window opens and stays with it. Windows opened from chats of different
  agents run side by side on the one terminal connection, each with its
  own session. Approval, device token and the Gateway host target are
  unchanged.
- **No terminal in the wrong workspace.** If the Gateway ever reports an
  opened terminal for another agent than the one named, the window closes
  that session at once and says so. Nothing typed reaches it.
- **Clear words for the remaining cases.** A chat whose session names no
  agent (`main`, old `amiga-...` keys) still leaves the choice to the
  Gateway. If that Gateway has several agents, the window explains that the
  terminal must be opened from a chat of the wanted agent. A session key
  whose agent part the Gateway would not accept opens no window; the status
  line explains why.
- **Checked against the installed Gateway.** Checked offline against the
  installed Gateway 2026.12.14: its `terminal.open` schema (optional `agentId`), the
  `operator.admin` scope of all terminal methods, and its own launch policy.
  Under multi-agent fixture configs, every `terminal.open` AmiCrab builds
  now gets exactly the chat's agent, and the old request without `agentId`
  still gets the refusal. The FS-UAE terminal proof now runs against a
  multi-agent fixture Gateway in a chat of a non-default agent.

### 1.0.17 - Interactive Gateway terminal

- **Gateway terminal in its own window.** A new classic four-colour icon
  at the end of the attachment row (a monitor with a shell prompt), or
  **Project > Gateway terminal ...** (Right-Amiga T), opens a separate,
  resizable Intuition window with an interactive shell on the Gateway
  host. It is the Gateway's own operator terminal (`terminal.open`), the
  same one the Web UI offers; it is neither the Amiga's shell nor a
  command on a node. Up to four terminal windows run side by side, each
  with its own session.
- **No extra login or setup.** The terminal uses the chat's Gateway
  profile, device identity and stored device token. Terminal methods need
  administrator access (`operator.admin`), which the chat never asks for.
  The first time, the window files the Gateway's normal access request
  for this paired device and shows the exact approval command (`openclaw
  devices approve <requestId>`). Once the Gateway owner approves it, the
  Gateway's new device token is stored in place of the old one and the
  terminal opens; later windows open at once. The chat keeps connecting
  with read and write access only, and keeps working while the request
  waits, after an approval and after a rejection.
- **Clear refusals.** A rejected or expired request, a Gateway without a
  terminal, a terminal switched off on the Gateway
  (`gateway.terminal.enabled`), and every other refusal are shown in the
  window in plain words; nothing is retried behind your back.
- **A real terminal.** Fixed-width text in the system default font when it
  is monospaced, otherwise topaz/8. VT100/xterm control sequences with
  16, 256 and direct colours mapped to the screen's pens (the four
  Workbench colours on a classic screen, shared pens on RTG); UTF-8 shown
  in the Amiga character set, box drawing as `+-|`, wide characters in
  two cells. 256 lines of scrollback with a scroller, the mouse wheel and
  Shift+Up/Down; the alternate screen of full-screen programs; the window
  title a program sets.
- **Keyboard and clipboard.** Ctrl+C, Ctrl+D and every Ctrl key, cursor
  keys (also in application mode), F1 to F10 (Shift+F1/F2 as F11/F12),
  Help, Del, Tab and Shift+Tab, the keymap's dead keys and umlauts. Select
  text with the mouse; **Terminal > Copy** and **Paste** (Right-Amiga C and
  V) use the Amiga clipboard, pasted text is sent without control
  characters (bracketed when the program asks for it). The Gateway side
  can never write to the clipboard or query the window.
- **Size and lifecycle.** Resizing the window resizes the PTY. Closing a
  window closes its session on the Gateway; quitting AmiCrab closes all.
  When the shell exits or the connection breaks, the window stays open
  with a note until you close it. Typed input is sent once and never sent
  again after a lost connection. Output is taken only as fast as the window
  draws it, so the chat stays responsive while a shell prints a lot.
- The version is now 1.0.17.

### 1.0.16 - Stable reading position and wider attachment buttons

- **Stable reading position.** Long replies stop scrolling when their
  first line reaches the top. Progress messages and the final chat
  refresh no longer move the view back and forth. Scroll manually to
  read at your own pace, or click the down arrow to jump to the end.

- **Larger icons.** The camera (`Screenshot`), the pages (`File...`) and
  the trash can (`Remove`) are drawn anew and larger, 30 x 12 pixels
  instead of 18 x 10, still in the four Workbench colours and with the
  pressed look as their complement. The lens, the lines of text and the
  ribs of the trash can are clearly visible.
- **Wide rectangular buttons.** The three buttons are as wide as a short
  word button, so they are easier to hit; the attachment strip between
  them keeps the rest of the row.
- **Right shape on every screen.** On a PAL or NTSC hires screen (pixels
  twice as tall as wide) the icons fit the 16-pixel row exactly, so a
  640x256 window keeps all its transcript lines. On screens with square
  pixels (RTG, interlace) their rows are repeated as far as the taller
  row allows, so they do not look squashed.
- Hover hints, the ghosted trash can, the attachments, Right-Amiga O and
  the screenshot hotkeys work as before.
- The version is now 1.0.16 (see above); the online update sees it as
  newer than any 0.9.x.

### 1.0.15 (developed as 0.9.40) - Read long replies from the start, a simpler screenshot requester and icon buttons

- **Read long replies from the start.** Following stops when the reply heading reaches the top. A down arrow shows more text below; click it to jump to the end.

- **Screenshot options without explanations.** The requester holds only
  its controls (what to capture, the delay, hiding AmiCrab) and the
  buttons `Capture` (one picture, nothing saved), `Save` (the defaults,
  no picture; it was `Apply`) and `Cancel`. The explaining lines are gone;
  the AmigaGuide and the user guide explain the buttons. When nothing can
  be captured, `Capture` is ghosted and the status line says why.
- **Show hotkeys ...** opens a small window with the three screenshot keys
  as they are set now, each with its state: working, an own key, switched
  off (no key, or all keys off in Settings), not a valid key, the same key
  as another, off in Exchange, or not available. `OK` closes it.
- **Icons in the attachment row.** `Screenshot`, `File...` and `Remove`
  are classic Workbench pixel icons in the four Workbench colours: a
  camera, two overlapping pages and a trash can. Pressed, an icon shows
  its complement, as Workbench highlights icons. The trash can sits beside
  the attachments and is ghosted while the message has none. Right-Amiga
  O and the screenshot hotkeys work as before.
- **Hover hints.** Resting the pointer on one of the three explains it in
  the status line (German with the German catalog); the status comes back
  when the pointer leaves, and a status that arrives meanwhile is shown at
  once.
- English and German texts (catalog 1.9); the selection text now names
  the trash can. The PAL window keeps all its transcript rows.

### 1.0.14 (developed as 0.9.39) - Signed releases and a clearer update window

- **Updates signed with the AmiCrab release key.** This version carries
  the one public release key. AmiCrab offers an online update only when
  its description is signed with that key; everything else stays refused
  as before.
- **A clearer update window.** The offer shows three plain lines (the new
  version and build, the installed version, the size and date of the
  download with its source), then all release notes in one scrollable
  field with their paragraphs, then `Update`, `Later` and `Ignore`. It
  fits a 640x256 screen. A successful update shows only the version it
  installed.
- Release process: the release key is one permanent Ed25519 key in the
  login Keychain of the build machine, used only by a small native signing
  helper (`tools/release-signer`). `scripts/release-sign.mjs init` makes
  it once and enters its public half into the tree; `release-sign.mjs
  release` signs the staged drawer and archive and writes the release set
  in one step, which `promote-release.mjs` copies unchanged to the NAS
  drawer, a web server or the GitHub upload. There is no release key file
  and no separate signing machine any more (docs/RELEASE.md).

### 1.0.13 (developed as 0.9.38) - Online update and code blocks

- Fenced code uses a fixed-width font. Box drawing characters become ASCII so diagrams remain readable on Amiga screens.

- **AmiCrab updates itself.** At its start AmiCrab can look for a new
  version in the background; the chat window opens and works as always
  while it does. `Project` / `Check for updates ...` (Right-Amiga U)
  looks at any time. Nothing needs the Gateway, the paired node or a
  network connection to OpenClaw: the update has its own connection to
  its own source.
- **You decide.** A newer version is shown in a small window with its
  version and build, what you have installed, the size of the download,
  its date, where it comes from and what is new. `Update` is the only
  way to download it; `Later` shows it again at the next check; `Ignore`
  makes the automatic check skip this version (a newer one is offered
  again, and `Check for updates ...` always shows it). During the
  download a gauge shows how far it got; `Cancel` stops it and changes
  nothing.
- **When and from where.** `Project` / `Update options ...`: check at
  every start, daily, weekly or only from the menu (default: daily, at
  the start); the source: GitHub (the AmiCrab releases,
  `github.com/chklinger/AmiCrab`, the default), a web server in your
  network (`http://` or `https://`, for example a NAS), or a drawer
  (`NAS:Updates`, a mounted share, a CD); and `Reset ignored`. The
  settings are in `ENVARC:OpenClaw/AmiCrabUpdate.prefs`, apart from all
  other settings.
- **Only what is signed.** Every update comes with a description
  (`AmiCrab-Update.txt`) that is signed with Ed25519: version, build,
  archive name, size and SHA-256, every file to install with its size and
  SHA-256, and the release notes. AmiCrab checks the signature with the
  one public key built into it before it shows anything, and the
  archive against the signed size and SHA-256 before it unpacks
  anything. There is no way around this: an unsigned, changed or older
  description is refused, never offered (no downgrade, the same version
  is never offered either). Redirects are followed only for GitHub, only
  over https and only to GitHub's own download hosts; `https` checks the
  certificate against AmiSSL's certificate store. No password, token or
  other credential is ever sent, and a URL with a user name is refused.
- **Safe installation.** AmiCrab needs `LhA` (it looks in `C:` and
  three other places, or where `LHA=` says) and checks the free space
  first. It downloads into a new private drawer next to the program,
  lists the archive before unpacking (every name must stay inside the
  archive's one drawer), lets LhA unpack it there, and compares every
  file with the signed description. Only the programs `AmiCrab`,
  `OpenClawNode` and `OpenClawStart`, the readme, both help files, the
  German catalog and the licence texts are replaced. Your settings, the
  icon `AmiCrab.info` (its position and tool types), the identity,
  pairing, tokens and the draft are never touched. The old files stay as
  `*.bak`.
- **Restart and way back.** After the files are replaced AmiCrab quits
  like `Quit` (the draft text is kept) and `OpenClawStart` starts the new
  version. If it does not open its window within 90 seconds, the update
  is undone, the previous AmiCrab starts again and says so. An update
  interrupted by a reset or a power cut is finished or undone at the next
  start, without any network. The draft's pictures and files live only in
  memory, so `Update` waits until they are sent or removed.
- **Before the first release with a key.** This version contains the
  updater but no release key yet: until the publisher has made one,
  AmiCrab says "this AmiCrab has no update key" and contacts no source
  (internal test builds use a disposable test key; they are never
  published).
- English and German texts (catalog 1.8). The user guide, AmigaGuides,
  readmes, architecture, building, release and testing docs describe the
  update. `scripts/update-manifest.mjs` makes and checks update
  descriptions.
- Tests: host tests of the manifest (every signed byte, keys, channels,
  malformed input), the sources, URLs, redirects and the credential-free
  request, the HTTP parser, the LhA table (also of a real archive made by
  LhA on an Amiga), the plan, the restart record, the settings and the
  swap (rollback, interruption, mutual exclusion with the node's remote
  update). A native FS-UAE proof installs a second internal build over a
  first one from a web server and from a mounted drawer with a real LhA,
  and checks the error cases.

### 1.0.12 (developed as 0.9.37) - Screenshot defaults without a picture, three hotkeys

- **Change the screenshot defaults without taking a screenshot.** The
  `Screenshot` requester now has three buttons, and a line under the
  options says what they do:
  - `Capture` takes one picture with what the requester shows. It saves
    nothing: the next requester starts from the saved defaults again.
    (Up to 0.9.36 every Capture also became the new default.)
  - `Apply` saves what the requester shows as the defaults and closes it.
    No picture is taken ("Screenshot defaults saved; nothing captured").
  - `Cancel` (or the close gadget) changes nothing.
  Apply writes only the `SHOT=`, `SHOTDELAY=` and `SHOTHIDE=` lines of
  `ENV:OpenClaw/Companion.prefs` and `ENVARC:OpenClaw/Companion.prefs`.
  Every other line stays exactly as it was, including lines AmiCrab does
  not know. The layout (`AmiCrabLayout.prefs`) and the draft are not
  touched. Without any settings file the defaults hold until AmiCrab
  quits, and the status line says they could not be saved.
- **Three global hotkeys, one per kind of picture.** `Ctrl Alt S` always
  starts a rectangle selection, `Ctrl Alt F` always takes the whole
  screen, and `Ctrl Alt W` always takes the active window. A hotkey takes
  its picture at once: no requester, no delay, and AmiCrab is not hidden.
  The saved defaults and an earlier one-off Capture make no difference;
  the defaults belong to the button. As before, every picture goes to the
  review first. Only `Attach` adds it to the message, and nothing is sent
  until `Send`. The keys also work while AmiCrab is iconified.
- **Keys you set before are kept.** `HOTKEY=` (until now the one hotkey,
  using the saved mode) is now the rectangle key, so a key you chose for
  it stays yours. The new keys are `HOTKEYSCREEN=` and `HOTKEYWINDOW=`.
  `Settings` / `Chat` has one field per key under the existing
  `Global screenshot hotkeys` switch, which still turns all three off. An
  empty field turns only that key off. `Use`/`Save` refuse a key
  commodities.library does not accept, naming which one, and refuse two
  fields for the same key. If two keys in an older file are the same, the
  first one (rectangle, then whole screen, then window) works and the
  status line says the other is off. An invalid key is off on its own;
  the others still work. Only these three keys are taken from the input;
  every other key reaches the program in front. Exchange's
  `Inactive`/`Active`/`Remove` act on all three together.
- **Screenshot options at the four-attachment limit.** `Project` /
  `Screenshot options ...` (Right-Amiga O) opens the same requester at
  any time. When nothing can be captured (four attachments, no chat),
  `Capture` is ghosted and the requester says so; `Apply` and `Cancel`
  work. The `Screenshot` button and the hotkeys at the limit still show
  the short `Max. 4 ...` cue on the screen in front and take no picture.
- English and German texts (catalog 1.7). The user guide, AmigaGuides,
  readmes and the architecture and testing docs describe the new
  behaviour.
- Tests: host checks for the requester answers, the per-key options,
  duplicate detection, the hotkey settings lines and the line-exact
  Apply merge. A new native FS-UAE proof
  (`qa/scripts/run-fsuae-shot-keys-proof.sh`) runs on the 640 x 256
  chipset Workbench and on an RTG screen. The earlier screenshot proof
  now uses `Ctrl Alt F` for its whole-screen captures and expects the
  hotkey to ignore the saved delay and hide.

### 1.0.11 (developed as 0.9.36) - Resizable panes, file requester and composer

- **A hidden file requester is shown again.** The file requester is a
  window of its own. A click that brings the chat window to the front
  (for example with the left Amiga key held, or a click-to-front tool)
  could hide it behind the chat window: AmiCrab then seemed to accept no
  Send and no Quit until the requester was found and closed. Now
  `File...` stays usable while the requester is open: pressing it moves
  the chat window back so the requester shows ("File requester still
  open: shown in front"). There is never a second
  requester. Once the requester is answered, the chat window comes to the
  front again.
- **Quit no longer freezes the window.** Closing the window, `Quit` or
  CTRL-C while the requester is open used to wait for it with the window
  dead. Now the window keeps working, the requester is shown ("AmiCrab
  quits once the requester is closed") and
  AmiCrab quits as soon as the requester is closed; nothing chosen in it
  is read then.
- **Several files at once.** The requester's title and the status line
  say it: "Files (Shift-click: several)", "Shift-click selects several
  files". Cancel says "Requester closed; nothing attached". The texts are
  short enough for a 320-pixel requester and the status line of a
  640-pixel screen; all also in German.
- **A larger requester.** It now opens sized for the screen: half the
  screen width (320 to 640 pixels) and two thirds of its height (200 to
  520), always fully on the screen and below its title bar where there is
  room (320 x 200 on a 640 x 256 Workbench, 400 x 400 on 800 x 600). The
  size you give it is used again for the next one until AmiCrab quits.
- **Composer:** apply the full scroll repair also when fast Return, Return,
  Backspace leaves the first visible line past the valid range. The reported
  PiStorm cursor offset still needs hardware confirmation.

- **Resize the panes with the mouse.** A thin bar with a grip now
  divides the session tree from the conversation, another one the
  transcript from the status line and composer. Over a bar the pointer
  becomes a left-right or up-down resize pointer (a small double arrow
  before AmigaOS 3.2); press and drag, and a thin line shows where the
  bar will go. The window is laid out once, when you let go, at
  that line. The right mouse button or Esc while dragging cancels; a
  double click on a bar puts it back to the default (tree a third, the
  composer at its normal height).
- **Nothing in the window is lost.** The composer's text, cursor and
  marked text, the marked transcript text, your reading position, the
  draft and its attachments stay; long lines wrap anew.
- **Remembered per resolution.** The positions are saved automatically
  for every screen resolution (also AmiCrab's own screen) and come back
  at the next start; when the window is resized the panes keep their
  proportions. They live in their own file
  `ENV:`/`ENVARC:OpenClaw/AmiCrabLayout.prefs`; `Companion.prefs` and
  the settings are not touched.
- Sensible least sizes: the tree and the conversation keep their
  buttons, the transcript four lines, the composer two. On small screens
  (640 x 256, lores AGA) the bars are thinner and the least sizes smaller,
  so the window can also be made smaller than before.

### 1.0.10 (developed as 0.9.35) - Files in the message

- **Attach files.** Besides screenshots a message now carries files: drag
  their icons from a Workbench drawer onto the chat window, or press
  `File...` beside `Screenshot` and choose one or several (Shift-click) in
  the file requester. Files and screenshots share the strip below the
  composer, four attachments per message in all, in the order they were
  attached. A file shows as a small page; the strip names the attachments
  ("3 of 4 attachments: notes.txt, Screenshot, b.lha"), a selected file
  shows its name and size, `Remove` takes out just the selected one.
  **Nothing is sent until you press Send.**
- **One message.** `Send` sends the text and all attachments together in
  one `chat.send`, every file as it is on the disk, with its own name and
  a type taken from its extension; the Gateway (checked with 2026.12.14)
  keeps a file and gives the assistant a reference to it. The transcript
  shows `[File: notes.txt]` for every file. A message that could not be
  written keeps its files for the retry, like its pictures; files never
  move to another chat.
- **Safe reading.** Only regular files are read: a drawer, a disk or a
  soft link is refused before anything is read. Each file may have up to
  4 MiB (all waiting attachments together 8 MiB); the size is checked
  before memory is taken, the file is read in pieces and refused when it
  changes while it is read. Every answer names the file by its own name,
  never its drawer or disk: "notes.txt attached; nothing is sent until you
  press Send", "Sub is no file: drawers and disks cannot be attached",
  "empty.txt is empty and was not attached", "Big.bin is larger than 4096
  KiB and was not attached", "This message already has four attachments;
  send it or remove one first" (also in German). On any error the draft
  stays as it was.
- The file requester runs beside the chat: replies, the Gateway link and
  other chats go on while it is open; it remembers the last drawer until
  AmiCrab quits. Quitting while it is open waits until it is closed.
  Dropping needs the window on the Workbench screen (AmiCrab's own screen
  has no Workbench icons); `File...` works on both.
- The strip's empty text is now "No attachment".

### 1.0.9 (developed as 0.9.34) - The composer keeps caret and edits together

- **Composer: caret, clicks and Up/Down in long texts.** With
  texteditor.gadget 47.69 (AmigaOS 3.2.3) the composer could paint its
  lines from another line than the one it worked with after Return and
  Backspace in the last shown line of a scrolled message. The caret then
  stood a line below its text, a click on a drawn line put the cursor
  into another line and typing went there, and Up or Down seemed to jump
  to another part of the text, again and again. After lines are removed
  under a scrolled view AmiCrab now lets the editor scroll to the start
  of the text and back to the cursor, so the lines shown, the caret and
  where typing goes agree again. Text, cursor position, selection and
  undo stay as they were.
- **Composer trace for bug reports.** `AmiCrab COMPOSERLOG=RAM:composer-trace`
  records what the composer reports while typing: cursor column and
  paragraph, first shown line and line count, clicks into the composer as
  pixel positions. Numbers only, never the text or a key; off unless
  started with it (docs/COMPOSER-TRACE.md).

### 1.0.8 (developed as 0.9.33) - A visible answer to the fifth screenshot

- **Composer cursor.** After Return, Return, Backspace in a scrolled
  message, the cursor could disappear or sit one line below the insertion
  point. The editor now tracks intermediate scroll changes even during
  fast typing and brings the cursor back into view after layout.
- **Sidebar hourglass.** A chat stays marked as working while its linked
  helpers are active, even after a reply. Send and Cancel are unchanged.
- **Fifth screenshot: a cue on the screen.** With four pictures in the
  message, Ctrl-Alt-S and the Screenshot button were answered only on the
  status line, which cannot be seen while AmiCrab is iconified or behind
  another program. Now a short framed text appears for 2.5 seconds on the
  screen in front: "Max. 4 screenshots: remove one or send" ("Max. 4
  Screenshots: einen entfernen oder senden"). It is the capture's notice
  window: it takes no input and is not activated, so whatever program is
  in front keeps the keyboard. Nothing is captured, the options do not
  open, an iconified window stays iconified, the draft (text and the four
  pictures) stays as it was. The status line says the long text as
  before, also when the cue cannot be shown.
- The Screenshot button stays clickable with four pictures. Pressing
  again while the cue is shown keeps the one cue and restarts its time.
- A screenshot taken while the cue is shown (after Remove) waits until it
  is gone and the screen under it was redrawn, so the cue is never part
  of a picture. Quitting closes it.

### 1.0.7 (developed as 0.9.32) - Up to four screenshots per message

- **Composer caret.** Repair the visible page while typing long messages and redraw after removing lines that scroll the view back up, so the caret follows the insertion point.

- **Several screenshots in one message.** A new screenshot is appended to
  the open chat's draft instead of replacing the previous one, up to four
  per message (`OC_CHAT_ATTACH_PER_MESSAGE`). A fifth one is refused with
  "This message already has four screenshots; send it or remove one
  first", a picture the memory budget cannot hold with "Too many
  screenshots are waiting to be sent ..."; in both cases, and when the
  capture runs out of memory, the draft stays exactly as it was. At most
  eight pictures (8 MiB) are held at once across all chats and unsent
  messages.
- **Preview strip below the composer.** The text row is now a strip of
  small previews side by side, in the order they will be sent, followed
  by "2 of 4 screenshots" (or "No screenshot"). Its height follows the
  screen font: on screens below 400 lines only two pixels above the old
  button row (16 pixels with topaz/8), so a 640x256 chipset window keeps
  every transcript line; 22 pixels on larger screens. Clicking a preview selects it (double frame,
  its size in the strip, a status line); `Remove` takes out the selected
  picture, or the newest one when none is selected. The previews are
  scaled from the review's preview: pens from the screen's palette on
  the chipset, true colour on RTG.
- **One `chat.send` with all pictures.** `Send` moves the whole draft into
  one outbox message (a group): text and pictures, or pictures alone, go
  out as one request with the attachments in order, each PNG streamed
  from memory as before (four 2 MiB pictures need no extra buffer). A
  message that could not be written keeps all its pictures for the
  retry; `Cancel` on a held message returns them to the draft before any
  picture attached since, or keeps everything when the draft could not
  take them. Pictures never cross chats.
- History pictures are now looked for two pages around the view (one
  before): a picture just loaded pushes the next one up by its rows.
- **Every picture in the transcript, in order.** The own entry, a waiting
  message and the history after the reply show one line per picture.
  By `idempotencyKey`, picture i of the history message shows the preview
  sent as picture i; for older Gateways the first picture is matched by
  the 0.9.30 rule and the others follow it. History pictures (after a
  restart, other clients) are loaded one by one from the Gateway's media
  route with the same message id and each picture's own source
  (`__openclaw.media`, up to eight listed per message, the rest as a
  count); an undecodable picture keeps its mark and its place. The
  preview cache holds sixteen previews (about 900 KiB at most).
- Built and tested for the 68020 as before.

### 1.0.6 (developed as 0.9.31) - Screenshot previews survive the reply

- **Fixed: the preview disappeared when the assistant answered.** The
  refresh after the reply replaces the own entry by the Gateway's history.
  The installed Gateway keeps a sent picture not as an image block but as
  a media fact (`__openclaw.media`, with `mediaImageLayout`) and the
  caption as a plain string, `""` for a picture without text. AmiCrab did
  not read that: the message vanished from the transcript and its preview
  with it (0.9.30 was proven only against a fixture that used image
  blocks). Such messages are now read, a picture that is named both as a
  block and as a media fact is counted once, and the media fact's size is
  used.
- **Exact matching.** The Gateway also keeps the `idempotencyKey` AmiCrab
  sent with the message. A preview is now tied to exactly the message of
  its chat with that key, also when pictures of other clients that look
  the same are in between or the history lists them in another order. A
  message with a key is never paired by its looks; the 0.9.30 rule
  remains for histories without keys.
- **History pictures are loaded from the Gateway.** After AmiCrab was
  started again, and for pictures sent from another Amiga or uploaded on a
  PC, the transcript now shows the small preview instead of `[Image]`. It
  is loaded from the Gateway's own authenticated media route
  (`/__openclaw__/assistant-media`, authorized like `chat.message.get`:
  the picture must belong to that message of that chat), on the
  configured Gateway with its TLS pin, with AmiCrab's paired device token
  in the `Authorization` header (never in the URL or a log). Only
  `media://inbound/` sources of PNG and JPEG pictures are asked for; any
  other source, a redirect, another type or more than 1 MiB is refused and
  the message keeps `[Image]`. PNG (every colour type and depth, not
  interlaced) and baseline JPEG are decoded on the Amiga straight into the
  preview (the route's thumbnails are WebP, which an Amiga cannot decode
  in reasonable time). One picture at a time, in a process of its own
  below the window's priority, only for pictures in view or one page
  around it, nearest first; a picture that could not be loaded is not
  asked for again until AmiCrab restarts or the Gateway changes. Loaded
  previews share the eight places in memory, never push out one that is
  shown, and nothing is written to disk.

### 1.0.5 (developed as 0.9.30) - Screenshots in the chat

- **The sent screenshot is shown in the transcript.** A message sent with
  a screenshot shows the small preview of the review (at most 160x120
  pixels) below its `[Screenshot]` line, in the user's own entry, while it
  waits (`You (waiting)`, `You (held)`) and after the Gateway's history
  has replaced the local entry. A picture sent without text shows the
  heading, the mark and the preview. Several screenshots in a row each
  keep their own picture. The preview is drawn with the screen's own
  pens on native and 8-bit screens (nothing is allocated or changed in
  the palette) and in true colour through cybergraphics.library on deeper
  RTG screens. It scrolls, repaints and rewraps with the text: rows of the
  picture move with `ScrollRaster` like text rows, and a partial repaint,
  a resize and the render hook draw exactly the rows in view.
- **History pictures.** The Gateway's history keeps a user message's
  image blocks without their data. A message with pictures but no text is
  now shown (before, it disappeared after the refresh), with `[Image]`
  (`[3 images]` for several). AmiCrab shows its own preview there only
  when the message is certainly the one it sent: same chat, newer than
  what the window knew when it sent it, the same text and (when the
  history names it) the same picture size, and no doubt about the order.
  Several such messages are paired in the order they were sent; when the
  history holds more candidates than AmiCrab sent, or an unanswered
  message makes the order uncertain, or the message was sent while
  another chat was open, the plain `[Image]` stays. A chat started anew
  under the same key never shows an old picture.
- **Memory only, bounded.** At most eight previews (450 KiB) are kept,
  with the copies the transcript draws from (at most as many again on a
  deep RTG screen, a pen per pixel otherwise). The least recently shown
  one goes first; a preview of a message that is still being sent or
  waits never goes. Nothing is written to disk and nothing more travels to
  the Gateway: the request is the one of 0.9.27. Another Gateway, and the
  end of AmiCrab, free them all. Copying marked text gives the visible
  text only.
- QA: `test_chat_thumbs` (preview cache, safe matching, history image
  blocks, figure lines) and figure rows in `test_transcript_layout`;
  native `run-fsuae-shot-thumb-proof.sh` on the chipset and on RTG sends
  three screenshots (one without text, two in a row), checks the inline
  previews on the screen against the sent PNGs, scrolls, resizes and
  refreshes the history.

### 1.0.4 (developed as 0.9.29) - Screenshots answer at once

- **The key is acknowledged immediately.** A capture now first copies what
  it captures into an off-screen bitmap with one blit and makes the PNG
  from that copy. As soon as the copy exists, a small framed notice
  (`Screenshot taken - preview follows`) appears on the screen in front,
  until the review opens. It works the same for `Ctrl Alt S` and the
  button, for the whole screen and the active window, with AmiCrab open,
  hidden or iconified. The notice window is not activated and takes no
  input, so the program in front keeps its focus; it cannot be in the
  picture, because the picture was copied before. The picture also shows
  one moment now instead of being read row by row from the live screen.
  During a countdown the notice counts the seconds (`Screenshot in 3 s`,
  2, 1) from the first moment on, also for a delay of one second. It is
  taken away 0.4 seconds before the countdown ends, which is the time the
  programs below it get to redraw; the delay itself is not made longer.
- **Rectangle and window pick: hint and crosshair before the first
  click.** On the screen that is picked on, a framed hint appears at once
  (`Drag an area   Esc: Cancel`, for a window `Click a window   Esc:
  Cancel`) and the pointer becomes a crosshair with a dark edge and its hot
  spot in the centre. A press on the hint works like anywhere else. The
  hint goes at the first press so that it covers nothing; the pixels under
  it were kept and are put back exactly, so it is never in the picture and
  nothing stays after Escape, the right button, losing the input or an
  error. The crosshair is a sprite pointer of the pick's own window
  (chipset, AGA and RTG) and ends with the pick. The dragged frame is two
  pixels wide.
- Memory: the copy costs the captured area once more while the PNG is made
  (a 640x256 four-colour screen 40 KiB of chip memory, 800x600 in 16 bit
  about 1 MiB). Above 8 MiB, or when that memory is not free, the screen is
  read while displayed as before. The key is then acknowledged by a cue
  (`Taking the screenshot ...`, never "taken") that is shown for 0.4
  seconds and taken away 0.4 seconds before the first row is read, so it
  is not in the picture either; only in this case the capture starts that
  much later.
- No extra delay was added before a capture, and nothing is dimmed.
- QA: `run-fsuae-shot-proof.sh` (chipset and `RTG=`) now requires the
  freeze and the notice for every direct capture, the hint and the pointer
  for every pick, a rectangle dragged over the hint to equal the screen
  without hint pixel for pixel, the hint's place to be unchanged after
  Escape, and the notice to be on the screen during a countdown started
  with the real hotkey.

### 1.0.3 (developed as 0.9.28) - Screenshot review in front

- **The review was hidden behind the chat window.** After a capture the
  chat window is brought to the front and the review window is opened.
  Intuition carries out `WindowToFront()`/`ActivateWindow()` later, in the
  order they were asked for; on fast systems (seen on an A1200 with PiStorm
  and Picasso96, reproduced on an emulated Picasso96 screen) the request
  for the chat window was carried out after the review had opened and put
  the chat window over it. The review lies inside the chat window, so it
  could not be seen: `Ctrl Alt S` seemed to do nothing, a dragged rectangle
  had no review, and the capture stayed pending (Screenshot locked) until
  `Cancel`. The review and the options requester now ask for the front and
  the input themselves after they opened, which settles the order on every
  machine. Capture, attachment and sending were not affected.
- **The window always comes back.** If the chat window cannot be reopened
  after "Hide AmiCrab" (or from its icon), AmiCrab iconifies itself instead
  of staying without any window, so its icon on the Workbench opens it.
- **A capture that does not finish is given up.** A countdown, pause or
  capture that has not reported back 45 seconds after it was due is asked
  to stop; the chat window comes back at once and the status line and the
  transcript say `Screenshot did not finish and was given up; AmiCrab keeps
  running`. A failed capture is now also written into the transcript, where
  it stays readable after the status line has moved on.
- **Diagnostics on request.** Started from a Shell as
  `AmiCrab SHOTLOG=RAM:AmiCrab-shot.log`, AmiCrab writes one line per step
  of a screenshot: trigger, options, hiding and showing the window, the
  screen's size, depth and kind (RTG or not), the picture's size and time,
  failures, and how it ended. No screen contents, chat text, names or
  addresses are written.
- Not changed, and not confirmed as a cause on the hardware: the report
  that the chat window disappeared with "Hide AmiCrab" not ticked could not
  be reproduced; the log above shows what happens there.
- QA: `qa/scripts/run-fsuae-shot-proof.sh` runs with `RTG=8|16|24|32` on a
  public Picasso96 screen (`RtgScreen`, `ScreenPng`), and has a new step
  for the Screenshot button with untouched options; the checker requires
  that the window never leaves without "Hide AmiCrab" and returns after
  every hide.

### 1.0.2 (developed as 0.9.27) - Screenshots for the chat

- **Screenshot button.** A new row below the message field shows what the
  unsent message carries besides its text, with `Screenshot` and `Remove`.
  `Screenshot` opens a small requester: capture the whole screen, one
  window (clicked afterwards) or a rectangle (dragged afterwards), an
  optional delay of up to 30 seconds, and whether AmiCrab leaves the screen
  while the picture is taken. `Abbrechen` stops a countdown; Escape or the
  right mouse button cancels a pick.
- **Global hotkey.** `Ctrl Alt S` (configurable, Settings / Chat) takes a
  screenshot from anywhere: AmiCrab is a Commodity now (broker `AmiCrab`,
  visible in Exchange). The key works with any window or screen in front
  and while AmiCrab is iconified. The picture is read before anything of
  AmiCrab is brought to the front or redrawn (no status text, no locked
  button: the window looks exactly as it did until the picture exists);
  only then does the window come back (also from its icon) with the
  review. The hotkey uses the options the
  requester last used; in window mode it takes the active window.
  Exchange can switch the key off and on or remove it; none of that ends
  AmiCrab. A second AmiCrab gets no hotkey and says so. A hotkey text that
  commodities.library does not accept is refused in Settings.
- **Review, attach, send.** Every capture ends in a review window with a
  preview and the picture's size: `Attach` puts it into the draft of the
  chat that was open when the capture started, `Discard` frees it. Nothing
  is sent by either. Only `Senden` sends: the text (which may be empty)
  and the picture go out as one `chat.send` with a PNG attachment, at most
  once, with the same rules as every message (a message that may have
  reached the Gateway is never sent again, also after a reconnect).
- **One chat, one picture.** A draft picture belongs to its chat: it is
  shown and sent only there, a new one replaces it, another chat never
  sees it, and it does not follow a switch to another Gateway. A message
  that could not be written keeps its picture for the retry; returning
  such a message to the message field returns the picture to the draft.
- **Memory only.** Pictures are never written to disk. The screen is read
  row by row straight into the PNG encoder (the node's `screen.snapshot`
  code, now shared), so no raw copy of the screen is held; a picture is at
  most 2 MiB, all waiting pictures together at most 4 MiB in four slots.
  The request is streamed to the Gateway in pieces: the PNG is not held a
  second time for its base64 form. A picture is freed as soon as its
  message was written, cancelled or removed, and at exit. A picture in a
  draft is lost when AmiCrab quits.
- **Limits.** The screen is read while it is displayed: something that
  changes during the capture can show a seam. Only public screens and
  AmiCrab's own screen can be read; with another program's private screen
  in front the default public screen is captured and the status says so.
  Screens above 1280x1024 are scaled down. The Gateway must accept
  `attachments` in `chat.send`; an older one rejects the message, which is
  then shown as rejected.
- Settings file: `SHOT=`, `SHOTDELAY=`, `SHOTHIDE=`, `HOTKEYON=`,
  `HOTKEY=`. A line that is not understood keeps its default.
- Native build: the `AmiCrab` link step of `Makefile.amake` is split below
  amake's file-name limit (`amake/app-l1.amk` checks the first objects and
  forces a relink through a stamp file); `make` and the amake rules still
  give byte-identical programs.
- QA: `make test-attach-wire` checks real masked `chat.send` frames byte
  for byte (with `OPENCLAW_DIST` against the installed Gateway's own
  validator); `qa/scripts/run-fsuae-shot-proof.sh` with
  `qa/scripts/shot-proof-server.mjs` and `qa/scripts/check-shot-proof.py`
  drives the hotkey, review, Attach/Discard and Senden in an isolated
  FS-UAE, also with the window iconified.

### 1.0.1 (developed as 0.9.26) - Chat reconnect and message cursor

- **Message cursor.** Repair an invalid first visible line reported by
  texteditor.gadget after Return, Return and Backspace in a wrapped message.
  The cursor could appear one line below the text or disappear at the edge.
  The message and insertion point are preserved.

- **Reconnect after NetShutdown/NetStartup.** Roadshow's `NetShutdown`
  (also run by WHDLoad's network cleanup) sends the break signal
  (`SIGBREAKF_CTRL_C`, the default `SBTC_BREAKMASK`) to every task that has
  `bsdsocket.library` open, and the library posts it again after it
  interrupted a call with `EINTR`. The chat window's connection worker never
  waits for that signal (its own cancellation is a flag), so it stayed set:
  every later `WaitSelect()` of the worker, also on the library opened anew
  after `NetStartup`, failed at once, the background reconnect could never
  connect, and sending failed ("Gateway is not reachable") until AmiCrab was
  restarted. The node recovered because its process waits for the signal.
  Before every new connection the worker now clears such a stale break
  signal (only when its own cancellation predicate does not fire); the
  window's close still ends the worker as before.
- **Login transport errors stay retryable.** A connection that breaks while
  the login is sent or answered no longer counts as a refused login, which
  stopped background reconnects until the next user command.
- Unchanged: a message whose delivery is uncertain when the connection is
  lost is reported as such and never sent again; TLS, certificate pinning
  and credentials are untouched.
- QA: `qa/scripts/run-fsuae-chat-stack-restart-proof.sh` with
  `qa/tests/test_chat_stack_restart_amiga.c` and the local peer
  `qa/scripts/chat-stack-restart-proof-server.mjs` (isolated FS-UAE;
  `ROADSHOW=signal` on Roadshow's own `bsdsocket.library`).

## 0.9 - Public beta (last public version 0.9.25)

### 0.9.25 - Installer found everywhere, drawer icon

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

### 0.9.24 - Licence files in every installation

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

### 0.9.23 - Clean release tree, AmiCrab names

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

### 0.9.22 - AmiCrab program, chosen install drawer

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

### 0.9.21 - AmiCrab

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

### 0.9.20 - Release preparation

- Updated the READMEs, guides, credits and About text.

### 0.9.19 — Release candidate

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

### 0.9.18 — English interface, German catalog, new About page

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

### 0.9.17 — new application icon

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

### 0.9.16 — chat jobs keep running next to busy programs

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

### 0.9.15 — automatic chat titles after the first message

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

### 0.9.14 — chat names visible with differing system and screen fonts

- With a system font smaller than the screen font (for example Topaz 11
  and Helvetica 15) every chat name in the session tree stayed empty: the
  rows were sized for the window font while the list drew with the taller
  screen font, so no character fit. Rows are now sized for the tallest of
  window, screen and drawing font, including the font the list actually
  draws with, and the tree is rebuilt once if that font is taller.
- Version only: 0.9.13 behaviour is otherwise unchanged; the device-name
  follow still requires a node publishing 0.9.13 or newer.

### 0.9.13 — running node follows a changed device name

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

### 0.9.12

- Restore the last open chat after a graceful restart, including updates.
  Verify the saved chat on the same Gateway before enabling Send; report
  the fallback to the main chat if it is missing or archived.

### 0.9.11 — activity symbol before the chat name

- Keep the hourglass visible before long chat names and during quiet runs.

### 0.9.10 — sidebar activity symbol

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

### 0.9.9 — sidebar archive and context menu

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

### 0.9.8 — unread chat markers

- Chats with a reply you have not seen yet are shown in bold in the session
  sidebar. Bold is cleared only once that chat's newest history has been
  loaded and shown; a click alone, a failed load, or a reply that arrives
  while the chat is still loading leaves it bold. Markers follow the session,
  not the row, so search, folding, and roster refreshes keep them.
- Not tracked: messages missed while the chat was closed or disconnected, user
  messages without a reply, and replies with no text. Markers are not saved
  across restarts. See docs/ARCHITECTURE.md, "Unread markers".

### 0.9.7 — composer focus after sending

- Return keyboard focus to the composer after pressing Send.

### 0.9.6 — optional own screen

- Choose Workbench or a dedicated full-screen Chat screen in Settings.
- Select a native screen mode; fall back to Workbench if it cannot open.

### 0.9.5 — composer focus and device name

- Preserve the composer focus while replies arrive.
- Add a configurable device name; per-message origin requires Gateway support.

### 0.9.4 — taller chat composer

- The chat composer shows one additional line at the screen font size.

### 0.9.3 — responsive sending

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

### 0.9.2 — persistent chat and node controls

- Reuse the authenticated chat connection across requests without replaying
  a message whose delivery is uncertain.
- Show the local node's connection state and start or stop it from the chat.

### 0.9.1 — first public beta

- Public quick start, buildable source archive with Monocypher and its license,
  and portable test fixtures. No change to chat or node features from 0.9.0.

### 0.9.0 — initial private beta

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

## 0.8

### 0.8.9 — reconnect at startup

- If the Gateway is not reachable when the chat window opens (for example
  directly after booting), the chat retries by itself after 10, 20, 40 and
  then every 60 seconds until sessions and history are loaded.
- An interrupted TLS handshake is retried again; only missing AmiSSL and a
  certificate-pin mismatch stop at once.
- Verified on hardware: after a TLS endpoint restart in the middle of a
  session, chat and node reconnected within seconds.

### 0.8.8 — one-token pairing, longer session list

- Pairing in one step: the Gateway token typed into Einstellungen >
  Verbindung pairs both the chat and the background node. An unpaired node is
  started right away; an already paired node is left alone.
- The session list is no longer limited to 64 rows: "Weitere laden … (n von
  m)" loads further pages of 64, up to 256 sessions.
- History paging proof passes again (fixture crash, geometry-file race and an
  outdated oversized message fixed).

### 0.8.7 — bounded connection test, address changes

- "Verbindung testen" always ends with a result: 30 s HTTP upgrade limit,
  150 s GUI watchdog, explicit "Keine TLS-Antwort" message for TLS against a
  plain port.
- After a profile's address or port changed, the chat re-pairs with the
  stored token and keeps the previous record as `.old`.

### 0.8.6 — Einstellungen window

- Checkboxes show the stored state when the window opens; Benutzen/Speichern
  keep the open conversation; the window no longer forces itself to the front.

### 0.8.5 — node login with large Gateway greetings

- The node no longer rejects a `hello-ok` with more than 1024 JSON elements
  (normal with many connected clients); only `type` and `auth` are extracted.

### 0.8.4 — system-drawn transcript

- The transcript is drawn with `Text()`, `SetSoftStyle` and screen pens on
  every screen type; role colours are chosen from the screen palette.
- Cached line layout, incremental redraw of changed lines, `ScrollRaster`
  scrolling.

### 0.8.3 / 0.8.2 — transcript selection

- Exact pixel hit-testing, incremental selection drawing, word selection by
  double click; copy via Bearbeiten/Kopieren or Right-Amiga+C, paste into the
  composer via Bearbeiten/Einfügen or Right-Amiga+V.

### 0.8.1 — WSS with AmiSSL 5.27

- Optional `wss://` per Gateway profile with a mandatory SHA-256 certificate
  fingerprint, checked before the HTTP upgrade or any credential is sent.
  No fallback to plaintext; TLS 1.2 minimum.
- Saving a profile also writes host, port, TLS and pin to `OpenClawNode.prefs`.

## 0.7

### 0.7.x — native settings, rename, roster robustness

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

### 0.6.x — macOS-style window, history paging, remote update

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

### 0.5.0 — detached node

- `OpenClawStart` creates the node as its own process "OpenClaw Node"
  (no console, own stack and locks); reconnect with backoff; status log in
  `T:OpenClawNode.log`; entropy-based identity creation in the chat window.

### 0.3.x — first hardware releases

- 0.3.3: UTF-8 ↔ Amiga character set conversion.
- 0.3.4: replies delivered only in the final chat event are displayed.
- 0.3.5: Commodore Installer package that preserves identity and credentials.
