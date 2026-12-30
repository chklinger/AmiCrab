AmiCrab @VERSION@ - an OpenClaw Companion for AmigaOS
=====================================================

AmiCrab lets you chat with your own OpenClaw assistant from
the Workbench. The assistant runs on your OpenClaw Gateway, not on the
Amiga. An optional background node gives the Gateway separately authorized
access to files, commands and screenshots on this Amiga.

Developed by Christian Klinger and Dobby, his OpenClaw Assistant.
AmiCrab is an independent companion for OpenClaw; it is not an official
OpenClaw release.
The MIT licence is in LICENSE, the third-party notices are in
THIRD-PARTY-NOTICES.txt; Credits.txt holds both for the About page.

Full help: double-click AmiCrab.guide or choose Project > About
AmiCrab ... > Open guide ... in the chat window. A German guide is in
Help/deutsch/AmiCrab.guide.

In either guide, choose a chapter from the contents:
  4c Resizing the window areas
  4d Attachments and drag & drop
  4e Screenshots
  4f The Gateway terminal

Changes in 1.0.26
-----------------
The masked Gateway token field now keeps all characters as you type.
On a fresh installation, the optional node now submits its first
pairing request even if chat is already connected. Existing pairings
are preserved. GitHub updates can reuse verified connections between
the update check and the download, reducing repeated TLS setup.

Changes in 1.0.25
-----------------
Both guides, English and German, now have their own chapters for
sending and unsent messages, the chat list, resizing the window areas,
attachments and drag & drop, screenshots, the Gateway terminal,
Settings, menus and keyboard shortcuts, and the update from 0.9.25 by
hand. The readmes state the SAFE rules and the Cancel behaviour
correctly. The programs are unchanged apart from their version.

Changes in 1.0.24
-----------------
A further message in the same chat now goes out at once, also while the
previous reply is still running; messages are still written one at a
time and in order, and one whose delivery is unclear is never sent
again. Cancel only stops the running reply or send; the new Edit >
Unsent message to input puts an unsent message back into an empty input.
Messages the Gateway has not confirmed survive quitting AmiCrab: they
are kept with their attachments in T: and come back at the next start
in the same profile and chat. They are sent only when you press Send,
and one shown as "You (not confirmed)" is never sent again. The chat
list reaches more main chats: after a start it loads as many pages as
you used last time on that Gateway, or one more while the first page
holds fewer than 16 main chats, at most 256 rows; a full list says so.
The setting is now called "Messages per history page". The Settings
window fits NTSC 640x200 (there the screenshot hotkeys are on the page
Display). Uninstall-AmiCrab also removes AmiCrab's own leftovers of an
interrupted write or update. Fixed: after a lost connection, a released
reply could block later ones until AmiCrab was restarted; the node
keeps all its start arguments after an update (or refuses an update it
could not restart); picture downloads and the node LED keep time when
the Amiga's tick counter wraps (30.12.2026).

Changes in 1.0.23
-----------------
The update watchdog recognises its own AmiCrab on AmigaOS 3.2 too and
still never touches a foreign process. Save, Use and Cancel stay
visible on PAL screens with tall fonts. Archiving refuses a chat that
changed while the question was open ("Not archived: the chat list
changed meanwhile; try again") and never retries by itself. A chat
keeps its hourglass while the Gateway still counts another job of it as
running; activity whose run is not known shows an outline hourglass.

Changes in 1.0.22
-----------------
A stabilisation release. Node commands (system.run) run under a time
limit (the request's, otherwise 120 s), the node stays reachable
meanwhile, and a command in a working directory is supported. SAFE asks
more often: without an approval only C:Version without arguments and
C:List without TO run; in SAFE, writing, renaming and deleting in
system locations, on the node's own programs and app.update are
refused; in both modes the node keeps its own identity, token,
credential and prefs files to itself. A failed Save leaves the saved
settings as they were and says what was not saved. Questions (archive,
ScreenMode) no longer hold the chat, and a context menu closes after
30 s. Pairings are bound to their Gateway and transport; a pending
token goes only to its own Gateway. The token field shows only "*",
and Re-pair needs a second click within 10 s. Every window label has
its own keyboard shortcut. Online update, shutdown, terminal and
screenshots are more robust (HAM and Extra Half-Brite in their real
colours; longer limits for slow TLS handshakes).

Changes in 1.0.20
-----------------
The defaults for new terminal windows now have their own page in
Project / Settings: Terminal (scrollback 256, 1000, 5000 or 10000 lines;
Workbench colours, a light or a dark background), with Save, Use and
Cancel like every other page. New terminal windows start with them; open
windows keep their own. The Settings menu of a terminal window now
changes only that window and never the defaults; its new Restore
defaults item gives the window the current defaults. Use holds until
the Amiga starts again; quitting AmiCrab no longer saves it for good.

Changes in 1.0.19
-----------------
The terminal's scrollback is no longer cut at 256 lines: choose 256, 1000
(the default), 5000 or 10000 lines in the new Settings menu of any
terminal window. Long output such as `openclaw status` stays complete
from its first line, and new output no longer moves what you are reading.
The scrollback takes memory only as lines arrive and never the last
512 KiB of the Amiga; short of memory it keeps fewer lines. Text is now
always readable on its background (cyan or white on the grey Workbench
before), and Settings > Colours offers Workbench colours, a light or a
dark background. The choices apply to all terminal windows and are kept.

Changes in 1.0.18
-----------------
The Gateway terminal now opens on a Gateway with several agents. Each
terminal window belongs to the agent of the chat it was opened from (its
shell starts in that agent's workspace), so windows of different agents
can run side by side. Before, such a Gateway refused with "Multiple agents
are configured, but this operation has no explicit owner", or it gave the
window its default agent. A chat without an agent of its own leaves the
choice to the Gateway, and a refusal says in plain words what to do.

Changes in 1.0.17
-----------------
A Gateway terminal: the new icon at the end of the attachment row (or
Project > Gateway terminal ..., Right-Amiga T) opens a resizable window
with a shell on the Gateway host, the Gateway's own terminal. Up to four
windows, each with its own session; VT100/xterm colours on the screen's
pens, UTF-8, scrollback, Ctrl keys, cursor and function keys, copy and
paste through the clipboard. It uses the chat's connection and needs no
login; the first time the Gateway owner approves administrator access for
this Amiga (the window shows the command). The chat keeps read and write
access only.

Changes in 1.0.16
-----------------
Long replies stay at their first line once it reaches the top of the
window. Progress messages and the final refresh no longer scroll the
view back and forth. Click the down arrow to jump to the latest text.

Larger icons on wide rectangular buttons: the camera (Screenshot), the
pages (File...) and the trash can (Remove) are drawn anew at 30 x 12
pixels in the four Workbench colours, with their pressed look, and the
buttons are wider and easier to hit. On a 640x256 PAL screen the window
keeps all its transcript lines; on RTG and interlace screens the icons
are drawn taller so they keep their shape. Hover hints, attachments,
Right-Amiga O and the hotkeys work as before.
Versions are now Major.Minor.Build. The builds 0.9.26 to 0.9.40 belong to
the 1.0 cycle as 1.0.1 to 1.0.15 (their packages keep their names); the
online update sees every 1.0 build as newer than any 0.9.x.

Changes in 0.9.40
-----------------
A simpler screenshot requester: only its controls, then Capture (one
picture, nothing saved), Save (the defaults, no picture) and Cancel; what
they do is in the AmigaGuide. "Show hotkeys ..." lists the three
screenshot keys as they are set and whether each works (own key, switched
off, invalid, the same key twice, off in Exchange). The attachment row
shows classic Workbench icons instead of words: a camera (Screenshot),
two pages (File...) and, beside the attachments, a trash can (Remove),
ghosted while there is nothing to remove. Each has its pressed look;
resting the pointer on one explains it in the status line, and the
status comes back when the pointer leaves.

Changes in 0.9.39
-----------------
Signed releases: this version carries the AmiCrab release key, so it
offers online updates that are signed with it (and refuses everything
else, as before). The update window is clearer: three plain lines with
the new and the installed version, size, date and source, then all
release notes in one scrollable field, then Update, Later or Ignore; it
fits a 640x256 screen. A successful update shows only the new version.

Changes in 0.9.38
-----------------
Online update: AmiCrab can look for a new version itself, at its start
(daily by default; or at every start, weekly, only from the menu) or with
Project > Check for updates ... (Right-Amiga U). Sources: the GitHub
releases (default), a web server in your network, or any drawer such as a
mounted NAS share (Project > Update options ...). A new version is shown
with its size and notes: Update downloads and installs it, Later, or
Ignore. Every update is signed; AmiCrab checks the signature, the
archive's SHA-256 and every file before it replaces anything, needs LhA,
keeps your icon, settings and pairing, keeps the old files as *.bak and
undoes the update by itself if the new version does not start. This
version contains no release key yet: until one exists it says so and asks
no source. Neither the Gateway nor the node is needed for an update.

Changes in 0.9.37
-----------------
Screenshot defaults without a picture: the Screenshot requester now has
Capture (one picture with what it shows, nothing saved), Apply (saves it
as the defaults, takes no picture) and Cancel (changes nothing). Apply
rewrites only the three screenshot lines of the settings; everything
else, the pane layout and the unsent text stay. Project > Screenshot
options ... (Right-Amiga O) opens it at any time, also with four
attachments (Capture is off then, Apply works). Three global hotkeys,
always at once and whatever the defaults say: Ctrl Alt S a rectangle,
Ctrl Alt F the whole screen, Ctrl Alt W the active window. A key set for
the one hotkey up to 0.9.36 stays the rectangle's; each key can be
changed or switched off on its own in Settings > Chat.

Changes in 0.9.36
-----------------
The file requester stays in reach: when it is hidden behind the chat
window, File... shows it again (AmiCrab moves its window back, never a
second requester), and quitting while it is open no longer freezes the
window: AmiCrab quits once the requester is closed. It opens larger, sized
for the screen and fully on it, and keeps the size you give it until
AmiCrab quits. Title and status line mention Shift-click for several files.

Changes in 0.9.35
-----------------
Files in the message: drag icons from a Workbench drawer onto the chat
window, or press File... beside Screenshot and choose one or several
(Shift-click). Up to four attachments per message (files and screenshots
mixed), each file up to 4 MiB; drawers, empty and larger files are
refused with their own message, naming the file only. Nothing is sent
until you press Send; then text and attachments go as one message.

Changes in 0.9.34
-----------------
Long messages in the composer: after Return and Backspace in the last
shown line of a scrolled message the caret could stand a line below its
text, clicks and typing went into another line and Up or Down jumped
elsewhere (seen with texteditor.gadget 47.69). Lines shown, caret and
typing agree again. New for bug reports: AmiCrab COMPOSERLOG=RAM:file
records the composer's cursor and scroll numbers, never the text.

Changes in 0.9.33
-----------------
A fifth screenshot (hotkey or Screenshot button with four pictures in the
message) is now answered by a short note on the screen in front, "Max. 4
screenshots: remove one or send", also while AmiCrab is iconified. It
takes no input and is never part of a picture; nothing is captured and
the draft stays as it was.

Changes in 0.9.32
-----------------
Up to four screenshots per message: each new picture is appended to the
draft instead of replacing it. Small previews side by side below the
composer, in the order they will be sent; click one and Remove takes out
just that picture. A fifth picture, or one without memory left, is
refused with a message and the draft stays as it was. Send transmits text
and all pictures together in one message; the transcript shows every
picture in order, also after the reply and after a restart.

Changes in 0.9.31
-----------------
Fixed: a screenshot's preview in the chat disappeared as soon as the
assistant answered. Previews now stay, matched to exactly the message they
were sent with.
History pictures (after a restart, from another Amiga or a PC upload) are
loaded from the Gateway when they come into view: PNG and JPEG, at most
1 MiB, through the Gateway's own authenticated media route.

Changes in 0.9.30
-----------------
Screenshots in the chat: a message sent with a screenshot shows the small
preview of the review below its [Screenshot] line, also for a picture sent
without text, for several screenshots in a row and after the history has
been loaded again. It scrolls and redraws with the text, on the chipset
and on RTG screens. Previews live in memory only (at most eight); nothing
more is written to disk or sent. A history message with pictures but no
text is now shown too, as [Image].

Changes in 0.9.29
-----------------
Screenshots answer at once. Ctrl Alt S and the Screenshot button now show
a small notice ("Screenshot taken - preview follows") on the screen as soon
as the picture is safe, also while AmiCrab is hidden or iconified; the
notice is never part of the picture and does not take the input away from
the program in front. For a rectangle or a window, a hint ("Drag an area
Esc: Cancel") and a crosshair pointer appear before the first click and
leave nothing behind.

Changes in 0.9.28
-----------------
Screenshots: on fast Amigas (for example with a PiStorm and Picasso96) the
review window opened behind the chat window, so Ctrl Alt S seemed to do
nothing and a dragged rectangle had no review. The review now always opens
in front. If AmiCrab's window cannot come back after "Hide AmiCrab", it is
iconified instead of disappearing, and a screenshot that does not finish
is given up after 45 seconds with a message in the chat.

Changes in 0.9.27
-----------------
Screenshots for the chat. The new Screenshot button below the message
field takes a picture of the whole screen, one window or a rectangle,
optionally after a delay and with AmiCrab out of the way. The global
hotkey Ctrl Alt S (Settings > Chat; AmiCrab is a Commodity now) does the
same from anywhere, also while AmiCrab is iconified: the picture is taken
first, then AmiCrab comes to the front. Every picture is shown for review:
Attach puts it into the message you are writing, Discard drops it. Nothing
is sent until you press Send; Remove takes an attached picture away again.
Pictures are kept in memory only and never written to disk.

Changes in 0.9.26
-----------------
Deleting a blank line with Backspace after two Returns in a wrapped
message no longer leaves the cursor one line below the text.

The chat window reconnects by itself after the TCP/IP stack was shut down
and started again (for example by WHDLoad's NetShutdown/NetStartup), like
the node already did; before, sending failed until AmiCrab was restarted.
A message whose delivery was unclear when the network went away is still
never sent again.

Changes in 0.9.25
-----------------
The Install icon no longer names a fixed place for Installer: Workbench
finds it in SYS:System (AmigaOS 3.2) as well as in C: (earlier or
updated systems). Both installers give the AmiCrab drawer a drawer icon
when it has none, on a fresh install and on an update, so Workbench
shows it; an existing drawer icon, also your own, is kept.

Changes in 0.9.24
-----------------
Both installers now copy LICENSE and THIRD-PARTY-NOTICES.txt into the
installed drawer, on a fresh install and on an update; Uninstall-AmiCrab
removes them again.

Changes in 0.9.23
-----------------
The help is now called AmiCrab.guide (German: Help/deutsch/AmiCrab.guide);
an update removes the old OpenClaw.guide. The German installation
walkthrough in the package is AmiCrab-Install.guide.

Changes in 0.9.22
-----------------
AmiCrab is now the program itself: the drawer holds the program AmiCrab
with its own tool icon AmiCrab.info (the same picture as before). Start it
from the icon, from a Shell, from a dock or from WBStartup.

You choose where AmiCrab is installed. The Installer creates the drawer
AmiCrab in the drawer you pick (proposed: SYS:Tools, so SYS:Tools/AmiCrab);
any volume works, also with spaces in names. The Shell installer takes the
complete drawer. The installers write the node's start and stop scripts and the
uninstaller for exactly that drawer.

Updating 0.9.21 or older: run the Installer and choose the drawer of the
existing installation (SYS:Tools/OpenClaw up to 0.9.21). Identity,
credentials, node trust mode and Companion.prefs are kept; the old OpenClaw
chat program and its launch scripts are replaced by AmiCrab and the new
scripts. Own icons, dock entries or WBStartup entries that started the old
OpenClaw program must now point to the AmiCrab program in that drawer. The autostart line "Execute <drawer>/Start-OpenClawNode" keeps
working.

Changes since 0.9.18
--------------------
0.9.21 renamed the companion to AmiCrab; 0.9.20 updated the documentation
and author credits.

If a message cannot be sent, Cancel brings it back to an empty input
field. If you have already started another draft, the message stays
on hold and your draft stays intact. Nothing is sent automatically.
(Since 1.0.24 Cancel only stops; Edit > Unsent message to input brings
an unsent message back into an empty input.)

Incoming replies no longer wait for the sidebar menu to close.
The menu closes automatically when a reply arrives.

The interface defaults to English. To use the included German
catalog, select German as your preferred language in Prefs/Locale.

Older release notes are in CHANGELOG.md in the source archive.

Requirements
------------
* AmigaOS 3.x with ReAction, a 68020 or better, at least 4 MiB Fast RAM
* A TCP/IP stack with bsdsocket.library (Roadshow 1.15 tested), online
* A reachable OpenClaw Gateway (no address is built in)
* For wss:// only: AmiSSL 5.27 and the SHA-256 fingerprint of the
  Gateway's TLS certificate
* Optional: locale.library and German as preferred language for the
  German user interface; SYS:Utilities/MultiView for the About buttons

Installation / update
---------------------
1. Copy the complete package drawer to the Amiga.
2. Double-click "Install", choose the user level and Pretend or Install,
   then where to install: AmiCrab gets its own drawer AmiCrab in the drawer
   you pick (proposed SYS:Tools, so SYS:Tools/AmiCrab; any volume). For an
   update pick the drawer of the existing installation itself; it is
   updated in place. The Installer says whether the drawer is new or
   updated.

Without the Commodore Installer, open a Shell in the package drawer and
type one of:

      Execute Install-AmiCrab
      Execute Install-AmiCrab "Work:My Tools/AmiCrab"

The first installs into SYS:Tools/AmiCrab, the second into the drawer you
name (quote names with spaces).

Updates keep an installed identity, the node and chat credentials, and
OpenClawNode.prefs. Companion.prefs in ENVARC:OpenClaw stays as it is.

Installed files in the chosen drawer
------------------------------------
AmiCrab, AmiCrab.info        the chat program and its icon (double-click)
OpenClawNode, OpenClawStart  background node and its launcher
Start-OpenClawNode, Stop-OpenClawNode, Uninstall-AmiCrab
                             written by the installer for this drawer
README.txt, AmiCrab.guide, Credits.txt, LICENSE, THIRD-PARTY-NOTICES.txt
Help/deutsch/AmiCrab.guide, Catalogs/deutsch/OpenClaw.catalog

Start
-----
The examples use the proposed drawer SYS:Tools/AmiCrab; put your drawer in
its place, in quotes. After a reboot, start the background node first:

      Execute "SYS:Tools/AmiCrab/Start-OpenClawNode"

To start it automatically, add that line to S:User-Startup. Check its
status or stop it:

      "SYS:Tools/AmiCrab/OpenClawStart" STATUS
      Execute "SYS:Tools/AmiCrab/Stop-OpenClawNode"

Then open the drawer and double-click AmiCrab, or start it from a Shell:

      "SYS:Tools/AmiCrab/AmiCrab"

The window shows the session list on the left and the conversation with
the message field, Send, Cancel and Clear on the right.

First pairing: in the chat window choose Project > Settings ... >
Connection, enter the Gateway address, port and the Gateway token, and
press Use or Save. The token applies to the chat and the node; a node that
is not paired yet is started. Then approve the pairing requests on the
Gateway. Settings are stored in ENVARC:OpenClaw/Companion.prefs (Save) or
ENV: only (Use).

Node trust mode
---------------
OpenClawNode.prefs holds EXEC=SAFE (default) or EXEC=TRUSTED.
SAFE: Shell commands other than C:Version without arguments and C:List
without TO need approval on the Gateway; fs.rename, fs.delete and
overwriting need "approved":true; writing, renaming and deleting in
system locations (C:, S:, LIBS:, ENVARC: ...), on the node's own
programs and app.update are refused. In both modes the node keeps its
own identity, token, credential and prefs files to itself. TRUSTED: every agent with access to this node may run
every command and change files without approval. Change it in the
Installer (Average/Expert), in Settings > Amiga, or by editing the file;
it applies after the node restarts. Every command is logged in
T:OpenClawNode.log.

Security
--------
* Absolute AmigaDOS paths only; traversal and changes to volume roots are
  refused.
* Deleting, renaming, overwriting and unknown commands stay protected.
* ws:// without encryption is meant for a trusted home network only. For
  wss:// AmiCrab checks the certificate fingerprint before any token is
  sent and never falls back to ws://.
* OpenClaw.identity and the *.credentials files are private. Leave tokens
  out of screenshots and logs.

Uninstall
---------
Quit AmiCrab, then run the uninstaller in the installed drawer; it stops
the node and removes only what AmiCrab installed or created there
(including identity and credentials), then the drawer if it is empty:

      Execute "SYS:Tools/AmiCrab/Uninstall-AmiCrab"

ENVARC:OpenClaw/Companion.prefs and lines you added to S:User-Startup
stay; remove them yourself if you no longer need them.
