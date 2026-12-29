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
node and removes only what AmiCrab installed or created in its drawer,
including the leftovers of an interrupted write or update (`.bak`
records, the terminal grant marker, `AmiCrabUpdate.pending` and
`.result`); foreign files stay. Also installed: `README.txt`, `AmiCrab.guide`
(English AmigaGuide), `Credits.txt`, `LICENSE` (MIT),
`THIRD-PARTY-NOTICES.txt`, `Help/deutsch/AmiCrab.guide`
(German AmigaGuide) and `Catalogs/deutsch/OpenClaw.catalog` (German user
interface).

### Updating from 0.9.25 by hand

0.9.25, the last public 0.9 release, has no online update; the step to
the 1.0 cycle is made once with the Installer, after that AmiCrab can
update itself (see "Online update").

1. Send what you still need: pictures and files of a draft live only
   in memory and are lost when AmiCrab quits.
2. Quit AmiCrab, unpack the new Workbench archive completely and run
   `Install` (or `Execute Install-AmiCrab "<drawer>"` in a Shell).
3. Pick the drawer of the existing installation; the Installer must say
   it is *updated*, not created. It stops the running node first and
   keeps the trust mode.
4. Start the node again (`Execute "<drawer>/Start-OpenClawNode"`), start
   AmiCrab and send a short message.

Identity, pairing files, tokens, `OpenClawNode.prefs` and
`ENVARC:OpenClaw/Companion.prefs` stay; settings that are new since
0.9.25 start with their defaults. A pairing of an earlier version is
bound once to the connection its saved settings name. When they name
more than one, AmiCrab asks (`AmiCrab found the pairing of an earlier
version ...`, `Keep pairing|Not now`) and sends nothing with it until
you decide; `Save` in Settings reports `Not saved: a pairing of an
earlier version could not be taken over yet ...` meanwhile. If it cannot
be kept, pair again with a fresh token (`Re-pair ...`). What behaves
differently: `Cancel` only stops and never puts a message back into the
composer (`Edit/Unsent message to input` does); the screenshot hotkeys
`Ctrl Alt S/F/W` are active; AmiCrab looks for updates daily at its
start; the Gateway terminal needs a one-time `operator.admin` approval.
The German walkthrough `AmiCrab-Install.guide` in the package has the
same steps.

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
    are refused with `The message is too long`. A follow-up goes to the
    Gateway at once, also while the previous reply is still running (as in
    the WebChat); when the Gateway handles it is up to the Gateway. Only
    while another message of the same chat is being written, or an older
    one could not be sent, does it wait for a moment as `You (waiting)`.
  - `Cancel` — stop what runs in the open chat: the running reply
    (`chat.abort`), else the message being sent, else release a message
    whose delivery is unclear. It never takes a message back into the
    composer and never changes what you are typing.
  - `Clear` — clear the composer.

Between the composer and these buttons is the **attachment row**. On its
left are two wide rectangular icon buttons in the classic Workbench
colours: a **camera** (`Screenshot`) and **two overlapping pages**
(`File...`). Then the
**attachment strip**: the screenshots and files the unsent message carries
besides its text, side by side in the order they will be sent (a small
preview for a screenshot, a page for a file), then `2 of 4 screenshots`
(only screenshots), `3 of 4 attachments: notes.txt, Screenshot, b.lha`
(with files) or `No attachment`; while one is selected its size
(`Screenshot 640 x 256`, `notes.txt, 1060 bytes`). Beside the attachments
is a **trash can** (`Remove`); it is ghosted while the message has none.
The icons are 30 x 12 pixels on a PAL or NTSC hires screen, where they fit
the row without taking a transcript line; on screens with square pixels
(RTG, interlace) their rows are repeated as far as the row allows, so they
keep their shape.

- Pressed, an icon shows its complement (grey and blue, black and white
  swap), as Workbench highlights a selected icon.
- The keyboard ways stay as they were: `Project` / `Screenshot options
  ...` (Right-Amiga O) and the three screenshot hotkeys.
- **Hover hints:** rest the pointer on one of the three and the status
  line says what it does, for example `Screenshot: take a picture for this
  message`, `File: attach files (or drop icons here)` or `Trash: no
  attachment to remove yet`. When the pointer leaves, the status
  line shows its status again; a status that arrives meanwhile is shown at
  once.

### Resizing the panes

Two thin bars with a small grip divide the window, and both can be moved
with the mouse:

- the **tree bar** between the session sidebar and the conversation:
  drag it left or right to give the tree or the transcript more room;
- the **composer bar** between the transcript and the status line above
  the composer: drag it up for a taller composer, down for more transcript.

Over a bar the pointer becomes a resize pointer (left-right or up-down;
before AmigaOS 3.2 a small double arrow). Press the left mouse button on
the bar and move: a thin line shows where the bar will go, and nothing
else changes until you let go. Then the window is laid out once with the
new sizes. The text in the composer, its cursor and marked text, the marked
transcript text, your reading position in the transcript, the draft and
its attachments all stay as they were; long lines simply wrap anew. The
right mouse button or `Esc` while the button is held cancels the move.
**Double-click a bar** to put it back where it was by default (tree a
third of the width, the composer at its normal height).

Each pane keeps a sensible least size: the tree shows its buttons, the
conversation its buttons and at least a third of the window, the
transcript four lines, the composer two lines. On small screens (for
example 640 x 256 or a lores AGA screen) the bars are thinner and the
least sizes smaller, so the window still fits.

The positions are remembered automatically and separately for every
screen resolution, also on AmiCrab's own screen; when the window is made
larger or smaller the panes keep their proportions. They are kept in
`ENV:OpenClaw/AmiCrabLayout.prefs` and `ENVARC:OpenClaw/AmiCrabLayout.prefs`,
apart from your settings (`Companion.prefs` is not changed). Deleting that
file, or double-clicking both bars, gives the default layout again.

### Files

A message carries files as well as screenshots, **up to four attachments
in all**. **Nothing is sent until you press `Send`.**

- **Drag & drop** — drag one or several icons from a Workbench drawer onto
  the chat window (AmiCrab on the Workbench screen; its own screen has no
  Workbench icons).
- **`File...`** — opens the file requester in the drawer used last; select
  one file, or several with Shift-click, then `Attach` (the requester's
  title and the status line remind you of Shift-click). It opens sized for
  the screen (half its width, 320 to 640 pixels, and two thirds of its
  height, 200 to 520) and fully on it; if you resize it, the next one
  opens at your size until AmiCrab quits. The chat keeps working while the
  requester is open. With four attachments it does not open: the status
  line says `This message already has four attachments; send it or remove
  one first`.
- **A requester behind the chat window.** The requester is a window of
  its own; a click that brings the chat window to the front can hide it.
  Press `File...` again: AmiCrab moves its window back so the requester
  shows (`File requester still open: shown in front`); there is never a second one. Closing AmiCrab while the requester
  is open shows it the same way (`AmiCrab quits once the requester is
  closed`); the window keeps working and AmiCrab
  quits once you close the requester. Without `File...` the depth gadget
  of the chat window does the same: it sends the chat window back.
- Only regular files are attached, each up to **4 MiB** (all waiting
  attachments together 8 MiB). Drawers, disks and links, empty files and
  larger files are refused (`Sub is no file: drawers and disks cannot be
  attached`, `empty.txt is empty and was not attached`, `Big.bin is larger
  than 4096 KiB and was not attached`). A file is read when it is attached;
  a file that changes while it is read is refused (`... changed while it
  was read; try again`). Messages name a file by its own name only, never
  its drawer or disk; on any refusal the draft stays as it was.
- Select and remove a file in the strip like a screenshot (`Attachment 2 of
  3 selected - trash removes it`, then `notes.txt removed from
  the message`).
- `Send` sends text, files and screenshots in one message, in order. A file
  goes as it is, with its own name and a type from its extension
  (`.txt` text/plain, `.lha` application/x-lha, unknown ones
  application/octet-stream); the Gateway keeps it and gives the assistant
  a reference to it. The transcript shows `[File: notes.txt]`. Files live
  only in memory until sent, stay with their chat, and are kept for a
  retry when the message could not be written.

### Screenshots

A screenshot is taken with the camera button (`Screenshot`) or with one
of the three global hotkeys, reviewed, and then attached to the message
you are writing. **Nothing is sent until you press `Send`.**

- **The camera** opens a requester. It holds only its controls (no
  explaining lines) and starts from your saved defaults:
  - `Capture` — `Whole screen`, `One window` (click the window afterwards)
    or `Rectangle` (drag it afterwards). While you pick, the screen's title
    bar says what to do; Escape or the right mouse button cancels.
  - `Delay (seconds)` — 0 to 30; the status line counts down.
  - `Hide AmiCrab while capturing` — the chat window leaves the screen for
    the picture and comes back for the review.
  - `Show hotkeys ...` opens a small window with the three screenshot
    hotkeys as they are set now, one row each (`Rectangle`, `Whole
    screen`, `Active window`): the key as it is (`ctrl alt s`), an own key
    (`ctrl alt q (own key)`), `off (no key set)`, `... (off: hotkeys off
    in Settings)`, `... (off: not a valid key)`, `... (off: the same key
    as another)`, `... (off in Exchange)` or `... (not available)` when no
    hotkey can be made (no commodities.library, or another AmiCrab has
    them). `OK` or the close gadget closes it; it also goes with the
    requester.
  - Three buttons:
    - `Capture` takes **one** picture with what the requester shows. It
      saves nothing: the next requester starts from the saved defaults
      again.
    - `Save` (called `Apply` up to 0.9.39) saves what the requester shows
      as the new defaults and closes it. **No picture is taken**
      (`Screenshot defaults saved; nothing captured`).
    - `Cancel` (or the close gadget) changes nothing.
  - Save writes only the three screenshot lines (`SHOT=`, `SHOTDELAY=`,
    `SHOTHIDE=`) into `ENV:` and `ENVARC:OpenClaw/Companion.prefs`; every
    other setting, the pane layout and your unsent text stay as they are.
    Without a settings file (before the first `Save`) the defaults hold
    until AmiCrab quits, and the status line says they could not be saved.
  - `Project` / `Screenshot options ...` (Right-Amiga O) opens the same
    requester at any time, also when the message already has four
    attachments. `Capture` is then ghosted and the status line says why
    (`Capture is off now (message full or no chat).`); `Save` still
    saves.
- **Hotkeys** — three keys, from any program and while AmiCrab is
  iconified. Each always takes its own kind of picture **at once**, with
  no requester, no delay, and AmiCrab not hidden. The saved defaults and
  an earlier one-off Capture make no difference (they are the button's):
  - `Ctrl Alt S` — a rectangle: drag it (Escape cancels),
  - `Ctrl Alt F` — the whole screen in front,
  - `Ctrl Alt W` — the active window (when that is AmiCrab's own window,
    it is captured itself).
  The picture is taken first; only then does AmiCrab come to the front
  with the review. Change the keys, switch one off (empty field) or all
  of them in `Settings` / `Chat`. Only these keys are taken from the
  input; every other key reaches the program in front. AmiCrab appears in
  the Commodities Exchange as `AmiCrab`: `Inactive`/`Active` switch all
  three keys off and on, and `Remove` takes them away until they are
  switched on again in Settings or AmiCrab is restarted. None of that
  quits AmiCrab.
- **Review** — every picture is shown with its size: `Attach` appends it to
  the draft of the chat that was open when the capture started; `Discard`
  (or the close gadget) frees it. A message carries up to **four**
  screenshots. Pressing a screenshot hotkey or `Screenshot` with four in the
  message (camera) takes no picture: a short cue `Max. 4 screenshots: remove one or
  send` appears for 2.5 seconds on the screen in front (also while
  AmiCrab is iconified; it takes no input, so the program in front keeps
  the keyboard), the status line says `This message already has four
  screenshots; send it or remove one first`, and the draft stays as it
  was, as it does when memory runs out. A screenshot started while the
  cue is shown waits until it is gone, so the cue never appears in a
  picture.
- **Select and remove** — click a preview in the strip to select it (a
  double frame; the status line says `Screenshot 2 of 3 selected - trash
  removes it`). The trash can takes out the selected picture,
  or the newest one when none is selected; the others keep their order.
- **Send** — `Send` sends the text and all pictures together, in one
  message and in their order; the text may be empty. The transcript shows
  one `[Screenshot]` line with the small preview of the review (at most
  160 x 120 pixels) per picture, in order, also while the message waits
  and after the Gateway's history has taken its place. After a restart the
  pictures are loaded from the Gateway one by one as they come into view.
- **Feedback** — a screenshot answers at once: a small framed notice
  (`Screenshot taken - preview follows`) appears on the screen in front
  until the review opens, also when AmiCrab is hidden or iconified. It is
  never part of the picture and does not take the input from the program
  in front. During a delay it counts the seconds (`Screenshot in 3 s`)
  and goes shortly before the picture is taken. When there is too little
  memory to copy the screen first, a short `Taking the screenshot ...`
  appears instead and is gone before the screen is read.
  For a rectangle or a window, a hint (`Drag an area   Esc: Cancel` or
  `Click a window   Esc: Cancel`) and a crosshair pointer appear on the
  screen before the first click; the hint goes at the first press and is
  never in the picture.
- `Cancel` stops a countdown. While the screen is being read AmiCrab's
  window shows nothing of it (no status text, no locked button), so that
  the picture shows the screen as it was; the review follows at once.

If a screenshot does not finish (the status line and the chat then say
`Screenshot did not finish and was given up; AmiCrab keeps running`) or
something else about it looks wrong, start AmiCrab from a Shell as
`AmiCrab SHOTLOG=RAM:AmiCrab-shot.log`, repeat it, and send that file with
the report. It lists the steps of each screenshot with sizes, the screen's
depth and kind and any error; it contains no screen contents, chat text,
names or addresses.

A picture belongs to one chat: it is shown and sent only there (up to
four with one message), and it does not follow you to another chat or
another Gateway. Pictures exist only in memory (at most
2 MiB each, four waiting at once); a picture in a draft is lost when
AmiCrab quits. A message that could not be sent keeps its picture for the
retry.

The previews in the transcript are kept in memory too, at most sixteen
of them (about 900 KiB); the one shown least recently goes first, and nothing
is written to disk or sent again. The Gateway's history keeps a picture
message without the picture itself, so after AmiCrab was started again (or
when the message came from elsewhere) such a message shows `[Image]`
instead (`[3 images]` for several). AmiCrab puts its own preview there only
when the message is certainly the one it sent from this chat; when in
doubt it shows `[Image]`. A PNG or JPEG picture of such a message, also one
sent from another Amiga or uploaded on a PC, is then loaded from the
Gateway as soon as it comes into view (one at a time; the chat stays
usable meanwhile) and shown instead of `[Image]`. Pictures in other
formats (WebP, HEIC, GIF), above 1 MiB, or that the Gateway does not hand
out, keep `[Image]`. Copying marked text from the transcript copies
the text only.

Only public screens and AmiCrab's own screen can be read. With another
program's private screen in front, the default public screen is captured
and the status line says so. The screen is read while it is displayed;
something that changes during the capture can show a seam. Screens larger
than 1280 x 1024 are scaled down. Status texts: `Screenshot attached; it is
sent with your next message`, `Screenshot discarded`, `Screenshot
cancelled`, `Screenshot failed: not enough memory`, `Too many screenshots
are waiting to be sent; send or remove one first`.

A further `Send` goes out while a reply is running (see `Send` above).
A chat clicked while a request is still running opens as soon as it has
finished; `+`, `-`, `Restore` and `New child chat` answer `Please wait
until the current request has finished` meanwhile. In the Settings
window `Test connection`, `Re-pair ...` and a Gateway change answer
`Please wait: a job is still running` while a job runs. You can keep
typing the next message meanwhile.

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
- `Edit/Unsent message to input` puts the open chat's oldest unsent
  message (`You (not sent, on hold)` or `You (not confirmed)`) back into
  the composer to edit, copy or send it anew. The composer must be empty,
  and its attachments come back only if the draft can take all of them (at
  most four); otherwise nothing changes and the status line says why.

**Unsent messages.** A message the Gateway could not take (Gateway
unreachable) stays below the conversation as `You (not sent, on hold)`;
`Send` in that chat tries again. When AmiCrab is closed, every message the
Gateway has not confirmed is kept with its attachments and comes back at
the next start in the same profile and chat (another profile never sees
it). It is kept in `T:` like the composer draft: it bridges closing and the
online update's restart, not a reboot. A restored message is sent only
when you press `Send` in its chat, never by itself. A message that was
already written but whose receipt never arrived shows as
`You (not confirmed)`: it may have arrived, so AmiCrab never sends it
again; check the conversation and use `Edit/Unsent message to input` if
you want to send it once more. Switching to another profile keeps the
unsent messages of the one you leave for when you come back. If they cannot
be saved when you quit (T: full or not writable, no memory), AmiCrab stays
open and says so; quit again to retry, or send or take out the messages
first. A second AmiCrab started meanwhile does not take over messages the
first one holds.

Note on menus: the application uses standard Intuition menus created with
GadTools. No MagicMenu-specific behavior is documented in the sources; if
you run a menu patcher such as MagicMenu, the menus are whatever that patch
makes of standard menus (unverified).

### Menus and keyboard reference

| Menu | Item | Shortcut (Right Amiga +) | Action |
|---|---|---|---|
| Project | `Settings ...` | E | Open the settings window |
| Project | `Screenshot options ...` | O | The screenshot requester (defaults) |
| Project | `Gateway terminal ...` | T | One more terminal window (see The Gateway terminal) |
| Project | `Check for updates ...` | U | Look for a new AmiCrab now (see Online update) |
| Project | `Update options ...` | | When and where AmiCrab looks for updates |
| Project | `About AmiCrab ...` | ? | Open the settings window on the About page |
| Project | `Quit` | Q | Quit |
| Edit | `Copy` | C | Copy transcript selection |
| Edit | `Paste` | V | Paste into the composer |
| Edit | `Unsent message to input` | | The open chat's unsent message back into the composer |
| Terminal (terminal window) | `Copy` / `Paste` | C / V | Clipboard of the terminal window |
| Terminal (terminal window) | `Clear scrollback` / `Close` | K / W | Scrollback, close the window and its session |
| Settings (terminal window) | `Scrollback` > `256 lines` ... `10000 lines` | | Lines of scrollback of this terminal window only (since 1.0.19; this window only since 1.0.20) |
| Settings (terminal window) | `Colours` > `Workbench colours` / `Light background` / `Dark background` | | Colours of this terminal window only (since 1.0.19; this window only since 1.0.20) |
| Settings (terminal window) | `Restore defaults` | | This window takes the current defaults of `Settings ... > Terminal` (since 1.0.20) |

With the German catalog the menus read `Projekt` (`Einstellungen ...`,
`Screenshot-Optionen ...`, `Gateway-Terminal ...`, `Nach Updates
suchen ...`, `Update-Optionen ...`, `Über AmiCrab ...`, `Beenden`) and `Bearbeiten` (`Kopieren`, `Einfügen`,
`Ungesendete Nachricht in die Eingabe`).

Other input: Return in the composer inserts a newline; scrolling the
transcript to the very top loads older history; explicit scrolling stops
the "follow newest line" mode, scrolling back to the bottom resumes it.

### Reading long replies

At the bottom of the chat, AmiCrab follows a new answer until its heading reaches the top. The rest arrives below without moving the first lines out of sight. Scroll at your own pace. The small down arrow at the lower right shows that more reply text is available. Click it or scroll to the bottom to follow again.

## The Gateway terminal

The icon at the right end of the attachment row (a monitor with a shell
prompt; hover hint `Terminal: open a shell window on the Gateway`) and
`Project > Gateway terminal ...` (Right Amiga + T) open a separate,
resizable window with an interactive shell on the **Gateway host**. It is
the Gateway's own operator terminal (`terminal.open`), the same the Web UI
offers. It is not a shell on this Amiga, and it does not run commands on a
node. Each click opens one more window with its own session, up to four at
a time.

Since 1.0.18 each window belongs to the agent of the chat you open it
from: from a chat of agent `ops` you get a shell in the workspace of
`ops`, also on a Gateway with several agents. Windows from chats of
different agents can be open side by side, and each keeps its agent until
it is closed. A chat without an agent of its own (`main`, chats made before
0.9.15) leaves the choice to the Gateway. If the Gateway has several agents
and no default, the window says so; then open the terminal from a chat of
the agent you want.

### What you need

- An OpenClaw Gateway that offers the operator terminal (`terminal.open`,
  `terminal.input`, `terminal.resize`, `terminal.close`) and the live
  access request of a paired device (`device.scopes.requestUpgrade`,
  `device.scopes.waitUpgrade`). The terminal (since 1.0.17) was checked
  against the Gateway 2026.12.12, its agent selection (since 1.0.18)
  against 2026.12.14; the window says so when a Gateway lacks
  these methods.
- AmiCrab paired with that Gateway: the chat has logged in at least once,
  so a device token is stored (see [Pairing with one token](#pairing-with-one-token)).
- On the Gateway: `gateway.terminal.enabled` not set to `false` (it is on by
  default), Gateway-local terminals not disabled by the deployment, and an
  agent that is not fully sandboxed. Otherwise the Gateway refuses
  the terminal and the window shows its reason.
- Once per Amiga: the Gateway owner approves administrator access
  (`operator.admin`) for this Amiga's device. Terminal methods need it; the
  chat never asks for it.

### The first time: approval

The first terminal window logs in like the chat (read and write) and files
the Gateway's normal access request for this paired device. The window
shows:

```
The Gateway terminal needs administrator access (operator.admin) for this
Amiga. A request has been sent to the Gateway.
Approve it on the Gateway host with:  openclaw devices approve <requestId>
Waiting for the approval. Close this window to stop waiting; the chat keeps
working.
```

Run that command on the Gateway host (or approve the request on the
Devices page of a Control UI that has `operator.pairing`). The approver
needs `operator.admin`; a Gateway role that does not allow administrator
access refuses the request, and the window shows the Gateway's reason.

On approval the Gateway issues a new device token for this Amiga. AmiCrab
stores it in place of the old one (the credential file keeps its place) and
writes a small marker beside it, `OpenClawChat.credentials.terminal`, which
holds no secret, only a checksum that ties the approval to that token and
Gateway. The terminal then logs in with administrator access and the shell
starts. Later windows open at once.

The chat is not affected. It keeps logging in with read and write access
only, also with the new token; it keeps working while the request waits,
after an approval and after a rejection. If the request is rejected or
expires, the window says so and no terminal opens; a new window asks again.

To take the access away again, rotate the Amiga's operator token back to
read and write on the Gateway host, for example
`openclaw devices rotate --device <deviceId> --role operator --scope operator.read --scope operator.write`.
That issues a new token AmiCrab does not have, so pair AmiCrab again with a
fresh token afterwards. Removing the device (`openclaw devices remove`) has
the same effect.

Administrator access to the terminal is a shell on the Gateway host with
the rights of the Gateway's user. Approve it only for an Amiga you trust,
and keep its AmiCrab drawer (identity and credential files) private. On a
network you do not control, use a secure connection (WSS); with plain
`ws://` the terminal's traffic is readable on the way.

### Using the terminal

- **Text and colours.** Fixed-width text in the system default font when it
  is monospaced, otherwise topaz/8. VT100/xterm control sequences are
  understood; 16, 256 and direct colours are mapped to the screen's pens:
  the four Workbench colours on a classic screen, shared pens for the ANSI
  colours on a deeper or RTG screen, always readable (see **Colours**
  below). The palette is never changed. UTF-8 is shown in the Amiga character set; box drawing as
  `+`, `-` and `|`, characters the Amiga cannot show as `?` (wide ones take
  two columns, like on the Gateway).
- **Keyboard.** Typing goes to the shell. Ctrl+C, Ctrl+D and the other Ctrl
  keys, the cursor keys, F1 to F10 (Shift+F1 and Shift+F2 send F11 and F12),
  Help, Del, Tab and Shift+Tab, Esc, and Home, End, Page Up/Down and Insert
  on keyboards that have them. The keymap's dead keys and Alt characters
  type umlauts and other Latin-1 characters; Alt is not sent as Meta.
- **Scrollback.** A new window starts with the default of the Settings
  window's `Terminal` page (1000 lines unless you chose otherwise);
  `Settings > Scrollback` of a terminal window changes that window: 256,
  1000, 5000 or 10000 lines (since 1.0.19). Use the scroller in the right border, the mouse
  wheel, or Shift+Up/Shift+Down (a page). Typing returns to the newest line.
  While you read back, new output does not move what you see. Long output,
  such as `openclaw status`, stays complete from its first line as long as
  it fits. Once full, the oldest line goes for each new one. Full-screen
  programs use their own screen and add nothing to the scrollback.
- **Memory of the scrollback.** It is taken while lines arrive, not when the
  window opens, and only as much as each line needs: a short or empty line
  costs a few bytes, a full 80-column line about 330 bytes, so 10000 full
  lines take about 3.3 MB. Choosing fewer lines gives the memory of the
  oldest ones back at once; `Terminal > Clear scrollback` gives it all
  back. AmiCrab never takes the last free memory of the Amiga for it: with
  less than about 512 KiB left (and, on an Amiga with chip memory only, that
  much chip memory), the scrollback stops growing and reuses its oldest
  lines, so it holds fewer lines; the shell and the window keep working.
- **Colours** (default on the `Terminal` page, `Settings > Colours` of a
  window for that window, since 1.0.19). `Workbench colours` (the
  default) uses the screen's text and background, like an AmigaShell window;
  `Light background` dark text on the lightest background, `Dark background`
  light text on the darkest one. In every choice, text is drawn only where
  it can be read: a colour that would stand out too little from its
  background (cyan, white or grey text on the grey Workbench, blue on
  black) is drawn darker or lighter on a deeper or RTG screen, and in the
  readable pen nearest to it on a classic four-colour screen (often black on
  grey; choose `Light background` to keep blue on white there). The
  screen's palette is never changed.
- **Copy and paste.** Drag with the left mouse button to select, then
  `Terminal > Copy` (Right Amiga + C). `Terminal > Paste` (Right Amiga + V)
  types the clipboard's text into the shell: line ends become Return, other
  control characters are left out, so pasted text can never carry an escape
  sequence; programs that ask for bracketed paste get it. At most 64 KiB.
- **Size.** Resize the window with its size gadget; the shell is told the
  new number of columns and rows.
- **Title.** A program may set the window title (for example the current
  directory); the title always starts with `AmiCrab Terminal <n>`.
- **Closing.** The close gadget or `Terminal > Close` (Right Amiga + W)
  closes the window and ends its session on the Gateway. Quitting AmiCrab
  closes all terminal windows and their sessions. `Terminal > Clear
  scrollback` (Right Amiga + K) drops the scrollback, and so does a program
  that clears it (`clear`, ESC [3J); clearing only the screen (ESC [2J)
  keeps it.
- **Defaults and window settings** (since 1.0.20). The defaults live on
  the `Terminal` page of `Project/Settings ...` (`TERMLINES=` and
  `TERMCOLOURS=` in `OpenClaw/Companion.prefs`; settings of 1.0.19 are
  taken over as they are). `Save` keeps them, `Use` until the Amiga starts
  again (also when AmiCrab is started again meanwhile), `Cancel` drops the
  change. A new terminal window starts with the defaults as they are when
  it opens; open windows keep their own settings when the defaults change.
  The `Settings` menu of a terminal window changes only that window (its
  check marks show its own choice) and never the defaults, another window
  or a file. `Settings > Restore defaults` gives that window the current
  defaults; a shorter scrollback drops its oldest lines, the place you are
  reading stays.
- **When the session ends.** If the shell exits (`exit`, Ctrl+D) the window
  shows `[The shell exited with code n.]`; if the connection to the Gateway
  breaks it shows that instead. The window stays open until you close it;
  nothing typed is sent again, also not by a later window. Open a new
  window for a new session.

What the shell cannot do to the Amiga: it cannot write to the clipboard
(OSC 52 is ignored), query or move the window, report the mouse or start
anything here. The only answers AmiCrab gives are the standard terminal
identification and cursor position a shell or editor may ask for.

Limits: four windows; at most 10000 lines of scrollback per window, and
fewer when the Amiga is short of memory; the Amiga character set;
a single output burst larger than 256 KiB is skipped with a note. A session
that lost its connection is not resumed; the Gateway ends it after its
detach timeout (`gateway.terminal.detachedSessionTimeoutSeconds`, 300
seconds by default).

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
  Esc or a click elsewhere closes the menu, and so does news for AmiCrab
  (a reply, terminal output, a hotkey); without a choice it closes after
  30 seconds. Section headers have no menu.
- Archiving needs a current Gateway (OpenClaw 2026.12.14 was verified). An
  older Gateway without archive support answers with an error, which is
  shown; nothing is changed or simulated.
- To rename: select a session, edit the title field, press `Rename`.
  Empty titles are refused (`The chat name must not be empty`), over-long
  ones too (`The chat name is too long`).
- Sessions are loaded 64 at a time. If the Gateway has more, the last row
  reads `Load more ... (64 of 150)` (numbers vary); clicking it loads
  the next 64, up to 256 sessions total. Loaded sessions are kept across
  refreshes, chat switches and reconnects.
- The list loads further pages by itself, but only when the window is
  idle and only after the program starts or another Gateway is chosen:
  - if the first 64 sessions hold fewer than 16 main chats (for example
    one chat with 60 child chats), one more page is loaded, so other main
    chats stay reachable; this alone never loads more than two pages;
  - AmiCrab remembers per Gateway how many pages you needed last (pages
    you loaded with `Load more ...`, or the page of a chat you opened) and
    loads that many again at the next start. The value is kept in
    `ENVARC:OpenClaw/AmiCrabRoster.prefs`; delete that file to start over
    with one page.
  A page that fails (slow line, too little memory) stops the automatic
  loading; `Load more ...` still works.
- At most 256 sessions fit into the list. When the Gateway has more, the
  last row reads `List full: 256 of 400 chats` (numbers vary) instead of
  `Load more ...`: older chats are then not in the list; archiving chats
  makes room again.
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
- The hourglass also stays on a chat while one or more of its linked
  helpers (subagents, for example Claude helpers it started) are working,
  even after the chat's own turn has finished or it is only waiting for
  them. It disappears shortly after the last helper finished (the program
  then asks the Gateway once; at the latest with the next 45-second
  check). The Gateway decides which helpers count: it also counts a
  helper that is queued or paused to continue. A chat whose own message is
  only queued still shows no hourglass.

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
tabs `Connection`, `Gateways`, `Amiga`, `Chat`, `Display`, `Terminal`,
`About` (German catalog: `Verbindung`, `Gateways`, `Amiga`, `Chat`,
`Anzeige`, `Terminal`, `Info`) and the bottom buttons:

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
- `Gateway token` — paste the pairing token here (see "Pairing"). The field
  shows one `*` per character; the token itself is never displayed. Paste
  into the empty field or over all of it (Right-Amiga-X clears it): a paste
  into part of the field cannot be told apart from the `*` around it, so it
  is refused with a screen flash; typing and deleting work anywhere.
- `Test connection` — reachability test; ends with a clear message in
  every case (success: `Gateway reachable (challenge received)`); a
  watchdog aborts after 150 s (`Test: no answer (time limit 150 s)`).
- `Re-pair ...` — forget the pairing of the profile shown on this page
  (also an applied one that is not the default yet). Its address, port,
  TLS and fingerprint must be applied as shown; otherwise, for a new or
  removed Gateway or one without an address, it reports `Re-pair: press
  Use first; this Gateway's settings are not applied` and changes nothing.
  It asks for a second click within 10 seconds with nothing else in
  between (a menu choice counts too) (`Re-pair removes the pairing;
  click again within 10 s`), then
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
  `No OpenClawNode.prefs found (default: SAFE)`. A file you protected
  against writing or deleting is left as it is and the save reports the
  failure (`Protect OpenClawNode.prefs +wd` allows it again); otherwise
  its protection bits are kept (the archive bit is cleared: it changed).
  `OpenClawStart SETUP EXEC=` follows the
  same rule. AmiCrab, `OpenClawStart SETUP` and the node take turns on
  this file: if another one is just saving it for more than 5 seconds,
  the save says `busy or protected. Save again.` and nothing is lost.
- A pointer to the node log: `Log: T:OpenClawNode.log`.

**What TRUSTED allows:** in SAFE mode (default) the node runs only a small
set of read-only commands without approval (`C:List` without `TO`, and
`C:Version` without arguments); everything else — including any command
line with redirection, pipes, or backticks — needs an approval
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
- `Messages per history page` — messages of one chat requested per
  history page (0–200, default 200; 0 skips loading history at start). It
  does not change how many chats the sidebar lists (see "Load more ...").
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
  While the requester is open the chat keeps running, but the Settings
  window waits for it: close the requester before `Use`, `Save` or
  `Cancel`; quitting AmiCrab meanwhile happens once it is closed.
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

- `Global screenshot hotkeys` — (on a screen too low for the whole window,
  such as NTSC 640 x 200, these rows are on page `Display` instead, so
  that every page and Save, Use and Cancel stay on the screen) a checkbox
  for all three keys, then one field per key: `Rectangle` (default `ctrl alt s`), `Whole screen`
  (`ctrl alt f`) and `Active window` (`ctrl alt w`). Each is a Commodities
  input description, for example `ctrl alt s`, `lcommand f10` or
  `shift help`; an empty field switches only that key off. A key you set
  for the single hotkey up to 0.9.36 (`HOTKEY=`) is kept as the rectangle
  key. `Use`/`Save` refuse a text that commodities.library does not accept
  (`The screenshot hotkey for Active window is not a valid key description`) and
  two fields for the same key (`Two screenshot hotkeys name the same
  key`), and apply valid keys at once. If an older settings file has two
  equal keys, the first one (rectangle, then whole screen, then window)
  works and the status line says so. If the keys cannot be registered at
  all, the status line says why (`Screenshot hotkeys unavailable: another
  AmiCrab already owns them`, `Screenshot hotkeys unavailable
  (commodities.library)`).

### Page `Display`

Separate presentation for your own messages (`You`) and the assistant's
(`Assistant`): a color chosen from the screen palette (shown as
`Screen palette colours, exactly as they are drawn` — at most the
first 16 pens), `Bold`, `Italic`, and `System colour` (use the
system text color instead of a palette pen). Colors are stored as RGB and
mapped to the nearest pen of the current screen at runtime.

### Page `Terminal`

Since 1.0.20: the defaults of new Gateway terminal windows.
`Scrollback` — `256 lines`, `1000 lines` (default), `5000 lines` or
`10000 lines`; `Colours` — `Workbench colours` (default), `Light
background` or `Dark background`. Below: `Defaults for new terminal
windows.` and `Open windows keep their own settings.` A change reaches
terminal windows opened after `Use` or `Save`; windows already open keep
theirs (their `Settings` menu, `Restore defaults`). `Cancel` discards it.
`Use` holds until the Amiga starts again: quitting AmiCrab writes only its
window position into each settings file and never turns a `Use` into a
saved setting.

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

## Online update

AmiCrab can update itself, without the Gateway, the paired node or the
node's trust settings: the update has its own connection to its own
source.

**When.** At its start AmiCrab looks in the background when it is due
(the chat window opens and works meanwhile). `Project` / `Update options
...` / `Check`: `At every start`, `Daily, at the start` (the default),
`Weekly, at the start` or `Only from the menu`. `Project` / `Check for
updates ...` (Right-Amiga U) looks at any time. An automatic check that
finds nothing, or cannot reach its source, says so only in the status
line.

**Where.** `Source`: `GitHub releases` (the AmiCrab releases on
`github.com/chklinger/AmiCrab`, the default; needs AmiSSL 5 and its
certificates), `Web server (URL)` (a drawer on a web server in your
network, for example `http://192.0.2.10:8080/amicrab/` on a NAS; `http://`
or `https://`, never with a user name or password), or `Drawer (e.g. a
NAS)` (any AmigaDOS drawer, for example a mounted share `NAS:Updates`, a
CD, `Work:Updates`). A web server or drawer holds the two files of a
release: `AmiCrab-Update.txt` and the `.lha` archive it names.

**The offer.** A newer version opens a small window: its version and
build, what you have installed, the download size, the date, the source,
and what is new. `Update` downloads and installs it (the only way it is
ever downloaded); a gauge shows the download, `Cancel` stops it and
changes nothing. `Later` closes the window; the next check shows it
again. `Ignore` makes the automatic check skip this version (and older
ones); a newer version is offered again, `Check for updates ...` always
shows it, and `Update options ...` / `Reset ignored` forgets it.

**What is checked.** Every release comes with `AmiCrab-Update.txt`, a
description signed with Ed25519. AmiCrab checks it with the public key
built into the program before it shows anything: version, build, archive
size and SHA-256, the files and their SHA-256 and the notes are all
covered by the signature. An unsigned, changed, foreign or older
description is refused (an older or the same version is never offered).
The archive must have exactly the signed size and SHA-256. Its table is
read before it is unpacked: every name must stay inside the archive's
drawer. Only after that `LhA` unpacks it, into a new private drawer
`AmiCrabUpdate.<number>` in the AmiCrab drawer, and every unpacked file
is compared with the description.

**What is replaced.** `AmiCrab`, `OpenClawNode`, `OpenClawStart`,
`README.txt`, `AmiCrab.guide`, `Help/deutsch/AmiCrab.guide`,
`Catalogs/deutsch/OpenClaw.catalog`, `LICENSE` and
`THIRD-PARTY-NOTICES.txt`. Never: your icon `AmiCrab.info` (its position
and tool types stay), the installers, the settings in `ENVARC:`,
`OpenClawNode.prefs`, the identity, pairing, tokens and credentials. The
previous files stay as `<name>.bak` until the next update.

**Needed.** `LhA` (in `C:`, `SYS:C`, `SYS:Utilities` or `SYS:Tools`, or
where `LHA=` in `ENVARC:OpenClaw/AmiCrabUpdate.prefs` says), and free
space on the AmiCrab volume for the archive and its contents (AmiCrab
checks both before the download). Pictures and files attached to a draft
live only in memory: `Update` waits until they are sent or removed. The
text of the draft is kept, as at every `Quit`.

**Restart and the way back.** After the swap AmiCrab quits and
`OpenClawStart` (the previous one) starts the new AmiCrab. Once its window
is open, the new AmiCrab confirms the update and says so. If it does not
within 90 seconds, the files are put back, the previous AmiCrab starts
again and tells you. An update interrupted by a reset or a power cut is
finished or undone at the next start of AmiCrab, without any network.

Do not start AmiCrab yourself while this runs. The previous AmiCrab gets
up to 60 seconds to end; an AmiCrab that is still running after that (the
previous one ending slowly, or one you started from Workbench, WBDock or a
Shell) gets 90 seconds more to confirm the update by its own start, so up
to 150 seconds in all. `OpenClawStart` never sends CTRL-C to an AmiCrab it
did not start itself: if that one neither confirms nor quits, nothing is
started and nothing is undone (`NOT UNDONE:`), and the next start of
AmiCrab decides. Only the new AmiCrab that `OpenClawStart` started gets
**CTRL-C** when it has not confirmed within the 90 seconds (as `Quit`
would; it then has 30 seconds to end). Files are only put back while no
AmiCrab runs; if another one runs then, it gets 60 seconds to end first.
It never starts a second AmiCrab. Whatever happened is written to
`AmiCrabUpdate.result` in the AmiCrab drawer and shown at the next start;
the line begins with `UNDONE:` (the previous version is back), `UNDO
FAILED:` (see `AmiCrabUpdate.pending` and `T:AmiCrabUpdate.log`) or `NOT
UNDONE:` (an AmiCrab kept running; quit every AmiCrab and start it again
to finish the update), says whether the new AmiCrab could not be
started, ended without confirming, or did not confirm in time, and names
CTRL-C only when it was really sent.

`OpenClawNode` uses its new version from its next start. Should the new
AmiCrab never start at all: `OpenClawStart UPDATEROLLBACK
UPDATEDIR=<AmiCrab drawer>` in a Shell undoes the recorded update.

**Settings file.** `ENVARC:OpenClaw/AmiCrabUpdate.prefs` (`CHECK=`,
`SOURCE=`, `URL=`, `DRAWER=`, `LHA=`, `IGNORE=`, `LAST=`), apart from the
other settings.

**Before the release key.** The first version with the updater (0.9.38)
was built before the publisher made the release key: such an AmiCrab makes no
automatic check, `Check for updates ...` says "this AmiCrab has no update
key", and no source is asked until a version with the key is installed by
hand.

## Remote update

Updates are delivered through the Gateway (`app.update`), normally driven by
`scripts/remote-update.mjs` from the development machine. The node verifies
every uploaded file's size and SHA-256 before anything is swapped, keeps
`.bak` copies, and rolls back automatically if the new node does not come
online in time. Your identity, credentials, tokens, and
`OpenClawNode.prefs` are never touched by an update. After a confirmed
update, an open chat window is restarted automatically; an unsent composer
draft and unsent messages survive the restart.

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

## Composer trace: `COMPOSERLOG=`

For a bug report about the message composer (the caret drawn in another
line than where typing goes, clicks or Up/Down landing elsewhere), start
AmiCrab from a Shell with `COMPOSERLOG=RAM:composer-trace`, show the
problem and attach the file. It records only numbers (cursor column and
paragraph, first shown line, line count, click positions), never the
text and never a key; without the argument nothing is recorded. The
record format is in `docs/COMPOSER-TRACE.md`.

## Shell commands

- `Execute Start-OpenClawNode` — start the background node (detached; the
  Shell window may be closed afterwards).
- `Execute Stop-OpenClawNode` — stop it (CTRL-C, clean WebSocket close).
- `OpenClawStart STATUS` — return code 0 if the node runs, 5 otherwise.

## Gateway display name

A saved Gateway node name takes precedence over the live name. On Gateway 2026.12.14 an operator can align it with the local name using the exact device ID and node.rename. The chat does not request operator.pairing.

## Reading code

Fenced code blocks have a bar on the left and use a fixed-width font (Topaz 8 where needed and space permits). Copy omits the fences. Tabs expand to four-column stops. Diagram borders become ASCII characters.
