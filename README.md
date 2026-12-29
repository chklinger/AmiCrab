# AmiCrab - an OpenClaw Companion for AmigaOS

Chat with your own [OpenClaw](https://github.com/openclaw/openclaw) assistant from the Amiga Workbench. AmiCrab is a native ReAction program for classic 68k Amigas. It connects to your own OpenClaw Gateway; the assistant runs there, not on the Amiga.

AmiCrab is an independent companion for OpenClaw, not an official OpenClaw release. Developed by Christian Klinger and Dobby, his OpenClaw Assistant.

## What you get

- **AmiCrab**, the chat program with its own Workbench icon: browse, search and rename sessions, start new chats, scroll back through the history, copy and paste; attach up to four screenshots and files per message (drag & drop from Workbench), and open up to four Gateway terminal windows (a shell on the Gateway host, approved once on the Gateway).
- **OpenClawNode**, an optional background node. Once paired and approved on your Gateway, it lets the Gateway read and write files, run commands or take screenshots on the Amiga. You do not need it to chat.

## Requirements

- A 68020 or better, at least 4 MiB Fast RAM, AmigaOS 3.x with ReAction.
- A TCP/IP stack with `bsdsocket.library` (tested with Roadshow 1.15).
- An OpenClaw Gateway the Amiga can reach. No Gateway address is built in.
- For encrypted `wss://` connections: AmiSSL 5.27 and the SHA-256 fingerprint of the Gateway's TLS certificate.

## Download

Each release offers two archives and one checksum file:

| File | For |
|---|---|
| `AmiCrab-<version>-Workbench.lha` | **Users.** The ready-to-run programs, Installer, help and licences. |
| `AmiCrab-<version>-src.lha` | Developers. The complete source of this repository at that release. |
| `SHA256SUMS` | SHA-256 checksums of both archives. |

Each archive unpacks into one drawer named like the archive and contains its own `SHA256SUMS` of every file in it. On a computer you can check a download with `shasum -a 256 -c SHA256SUMS`.

## Install and connect

1. Unpack the Workbench archive completely, for example `lha x AmiCrab-<version>-Workbench.lha RAM:`, and open the drawer.
2. Double-click **Install** (Commodore Installer). Choose where AmiCrab should go: it gets its own drawer `AmiCrab` in the drawer you pick (proposed: `SYS:Tools`, giving `SYS:Tools/AmiCrab`); any volume works, spaces in names too. Without the Installer, open a Shell in the package drawer and type `Execute Install-AmiCrab` or `Execute Install-AmiCrab "Work:My Tools/AmiCrab"`.
3. Double-click **AmiCrab** in the installed drawer. Under **Project → Settings … → Connection** enter your Gateway address and port; for `wss://` also enable AmiSSL and enter the certificate fingerprint.
4. Pair the device as described in the [user guide](docs/USER-GUIDE.md#pairing-with-one-token) and approve it on your Gateway. Chat and background node are authorized separately.

A German walkthrough is in the package as `AmiCrab-Install.guide`. The full help is `AmiCrab.guide` in the installed drawer (German: `Help/deutsch/AmiCrab.guide`); **Project → About AmiCrab … → Open guide …** opens it in the language of the user interface.

**Updating:** run the Installer of the new package and choose the drawer of your installation (up to 0.9.21 that was `SYS:Tools/OpenClaw`). Identity, credentials, node settings and `ENVARC:OpenClaw/Companion.prefs` are kept. Coming from 0.9.25, the last public 0.9 release, this step is made once by hand (see [Updating from 0.9.25 by hand](docs/USER-GUIDE.md#updating-from-0925-by-hand)); later versions can also update themselves with **Project → Check for updates …** (see [Online update](docs/USER-GUIDE.md#online-update)). **Removing:** `Execute Uninstall-AmiCrab` in the installed drawer removes AmiCrab from that drawer only.

The user interface is English by default and German when German is the preferred language in **Prefs/Locale** (the catalog is installed into the program drawer; the installers never change your Locale settings).

## Hardware and feedback

AmiCrab is tested in FS-UAE with AmigaOS 3.2; earlier versions have run on an Amiga 1200 with PiStorm and an Amiga 4000. Other configurations may behave differently. Reports from real hardware are welcome: include Amiga model and CPU, AmigaOS and Gateway versions, TCP/IP stack and the steps to reproduce. Leave credentials out of screenshots and logs.

## Build from source

The programs are plain C89. The same portable core is compiled on your computer for the tests and with vbcc for AmigaOS 3.x/m68k. All commands run in the source drawer (the one with the `Makefile`).

**Test** (needs a C compiler, `make`, Node.js ≥ 20 and Python 3):

```sh
make test            # version check, catalogs, all unit tests, icon check
make test-sanitize   # the unit tests again with ASan + UBSan
```

**Build the Amiga programs** (needs vbcc 0.9h patch 2 with the m68k-amigaos target, the AmigaOS 3.2 NDK and the AmiSSL 5.27 SDK; neither SDK is included):

```sh
make amiga VBCC_ROOT=/path/to/vbcc NDK_INC=/path/to/NDK3.2/Include_H AMISSL_SDK=/path/to/AmiSSL-5.27
make amiga-test      # m68k unit-test runners, each runs standalone on an Amiga
```

The programs land in `build/amiga/` (`AmiCrab`, `OpenClawNode`, `OpenClawStart`). With the same toolchain they are byte-identical to the ones in the Workbench archive of the same release. A native build on the Amiga with amake is described in [docs/BUILDING.md](docs/BUILDING.md), as is staging your own Workbench package.

## Documentation

- [User guide](docs/USER-GUIDE.md) · [Troubleshooting](docs/TROUBLESHOOTING.md) · [Changelog](CHANGELOG.md)
- For developers: [Building](docs/BUILDING.md) · [Testing](docs/TESTING.md) · [Architecture](docs/ARCHITECTURE.md) · [Releases](docs/RELEASE.md) · [Development notes](DEVELOPMENT.md)
- [MIT license](LICENSE) · [Third-party notices](THIRD-PARTY-NOTICES.md) · Application icon sources: [assets/](assets/README.md)
