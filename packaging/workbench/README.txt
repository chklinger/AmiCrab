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
SAFE: Shell commands other than a short read-only list need approval on
the Gateway; fs.rename, fs.delete, overwriting and app.update need
"approved":true. TRUSTED: every agent with access to this node may run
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
