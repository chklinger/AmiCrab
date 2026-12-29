# Building AmiCrab

The Companion is plain C89. The same portable core (JSON, WebSocket framing,
Gateway protocol, history, session tree, credentials, update manifest) is
compiled twice: natively on the host for unit tests, and with vbcc for
AmigaOS 3.x/m68k. Amiga-only code lives in the `*_amiga.c` files and the three
programs `openclaw_app.c`, `openclaw_node.c` and `openclaw_start.c`.

All commands below run from the repository root (the directory containing
the `Makefile`).

## 1. Host build and unit tests

Requirements: a C compiler (`cc`, clang or gcc), `make`, Node.js (≥ 20) and
Python 3 for the checker scripts.

```sh
make test            # strict C89 (-std=c89 -pedantic -Werror)
make test-sanitize   # same suites with ASan + UBSan
make version-check   # version strings agree everywhere
```

`test` also runs `test-app-icon` (`tests/test_app_icon.py`), which rebuilds
the tool icon `AmiCrab.info` from `assets/icon/`, compares it with its
pinned SHA-256 and proves the art equals the hardware-accepted icon, and
`test_install`, the drawer-specific script generator of `OpenClawStart SETUP`.
It starts with `version-check` (`tests/check_version.sh`): the version is
defined once, in `include/openclaw/oc_version.h`, and the package texts carry
`@VERSION@`/`@DATE@` placeholders instead of a literal version.
Before that, `test` runs `test-node-results`: it dumps every JSON builder and
node result frame and checks them with `scripts/check-json-builders.mjs` and
`scripts/check-node-results.mjs` (also against an installed Gateway's schema
when one is available), and inflates every PNG the encoder produced
(`scripts/check-png-roundtrip.mjs`).

Each host and Amiga rule compiles and links in one step, so it lists every
source it compiles and every project header those sources include, directly
or through another header, as prerequisites (the `*_HEADERS` variables
follow the includes of their headers). A rule that misses one is not rebuilt
when that file changes. Check a rule with `make -n -W <file> <target>`: it
must print the target's compile command. On the host, `cc -MM` over a rule's
sources (with its `-I` flags) lists the headers it needs.

## 2. Cross-build for AmigaOS 3.x/m68k

### Toolchain

| Component | Version used | Make variable | Default |
|---|---|---|---|
| vbcc with m68k-amigaos target | 0.9h patch 2 | `VBCC_ROOT` | `~/Developer/toolchains/vbcc-amigaos-0.9hP2` |
| AmigaOS 3.2 NDK (`Include_H`) | 3.2 Release 1 | `NDK_INC` | `$(VBCC_ROOT)/NDK3.2/Include_H` |
| AmiSSL SDK | 5.27 | `AMISSL_SDK` | `$(VBCC_ROOT)/AmiSSL-5.27` |

The NDK is published by Hyperion Entertainment and the AmiSSL SDK by the
AmiSSL team; neither is redistributed here. vbcc's `vc` frontend must be
configured for the `aos68k` target (`+aos68k`).

### Targets

```sh
make amiga \
  VBCC_ROOT=/path/to/vbcc NDK_INC=/path/to/NDK3.2/Include_H \
  AMISSL_SDK=/path/to/AmiSSL-5.27
```

| Target | Produces (in `build/amiga/`) |
|---|---|
| `amiga` | the shipped programs `AmiCrab`, `OpenClawNode`, `OpenClawStart`, the native Installer-icon tool `MakeInstallerIcon`, the catalogs, `Credits.txt` and the host-built `build/generated/AmiCrab.info` |
| `amiga-package-binaries` | the same: everything the package stager needs |
| `amiga-test` | m68k builds of the unit-test runners; each runs standalone on an Amiga (68020+, AmigaOS 3.x) and exits with RC 0 on success |

Online-update test builds: compiled with `-DOC_UPDATE_TEST_BUILD`, the
include path of an `oc_update_test_key.h` made by `node
scripts/update-manifest.mjs keygen --out build/<dir>` and `header`, and
`-DOC_APP_BUILD=<n>`, a program trusts only that disposable key (and
never the release key). The internal QA rules build such pairs for the
update proofs; the package stager refuses them.

Compiler flags: `+aos68k -cpu=68020 -O2`. The programs therefore need a 68020
or better. They are Amiga Hunk executables; `tests/check_version.sh` verifies
that each embedded `$VER:` string matches `include/openclaw/oc_version.h`.

### Client ids

The Gateway expects a client id per program. The Makefile injects them as
`OC_CLIENT_ID_TOKEN` (chat) and `OC_NODE_CLIENT_ID_TOKEN` (node).

## 3. Packaging

```sh
make build/amiga/MakeInstallerIcon
# on an Amiga:  MakeInstallerIcon RAM:Install   (writes RAM:Install.info)
INSTALL_INFO=/path/to/Install.info ./scripts/stage-workbench-package.sh
```

stages `build/package/AmiCrab-<version>-Workbench/`. The program `AmiCrab`
and its tool icon `AmiCrab.info` (`PROGDIR:` ToolTypes) are the chat; the
icon is generated on the host from `assets/icon/` by `scripts/iconkit.py`
(`make app-icon`, Python 3 standard library only) and must match the pinned
SHA-256 in `assets/icon/AmiCrab.info.sha256`; see
[assets/README.md](../assets/README.md). The icon of the Installer script
uses the system's default project image through `icon.library`, so it is
made on an Amiga with `MakeInstallerIcon` and handed to the stager; its
`APPNAME` ToolType must name the same version.

The stager fills the version and date from `oc_version.h` into the package
texts (`@VERSION@`, `@DATE@`), checks every `$VER:` string and writes a
`SHA256SUMS` manifest of all files. The node scripts and the uninstaller
are not package files: the installers generate them for the chosen drawer
(`OpenClawStart SETUP`). The package never contains an identity, a token,
credentials, or a Gateway address.

`scripts/make-source-package.sh` stages the source release
`build/package/AmiCrab-<version>-src/` from the committed tree. The release
archives and the checklist are described in [RELEASE.md](RELEASE.md).

## 4. Source layout

```
./
  include/openclaw/   public headers of the portable core and Amiga glue
  src/                implementation (see ARCHITECTURE.md for a module map)
  vendor/monocypher/  unmodified Monocypher 4.0.3 (Ed25519)
  tests/              unit tests (host and m68k) and the release checks
  scripts/            catalogs, icon, credits, JSON checkers, amake
                      generator, package stagers, remote update
  tools/              native Installer-icon tool (runs on the Amiga)
  catalogs/           catalog description and translations
  packaging/workbench/ Installer script, Shell installer, package README,
                      AmigaGuide help (English, Help/deutsch)
  Makefile.amake      native amake build (generated, section 5)
  amake/              its steps and vlink input lists (generated)
  assets/icon/        application icon sources (see assets/README.md)
  docs/               this documentation; docs/dist: install guide and
                      Aminet readmes
```

## Locale catalogs

The user interface is English (built in). Translations are standard
AmigaOS catalogs:

- `catalogs/OpenClaw.cd` — catalog description: one entry per message
  (`MSG_NAME (id//)`, the English text, `;`). IDs run 1..n in file order
  and never change meaning; new messages are appended.
- `catalogs/deutsch.ct` — the German translation (ISO-8859-1, FlexCat
  `.ct` syntax with `## version $VER: OpenClaw.catalog 1.0 (...)`,
  `## language deutsch`, `## codeset 0`).
- `python3 -I scripts/catalog.py gen` rewrites
  `include/openclaw/oc_text_ids.h` and `src/oc_text_builtin.c` after a
  change to the `.cd`; `make catalog-check` (part of `make test`) fails
  when they are stale, when a translation misses a key, changes the
  number of `%s`, uses another printf conversion, starts with `;`/`#` or
  a space, or is not Latin-1.
- `make catalogs` writes `build/generated/catalogs/<language>/OpenClaw.catalog`
  for every `.ct`; `scripts/stage-workbench-package.sh` copies them to
  `Catalogs/<language>/` in the package. `catalog.py dump FILE` lists a
  binary catalog.

A new language is a new `catalogs/<language>.ct` (the AmigaOS language
name, e.g. `francais`) plus its entries in the installers
(`packaging/workbench/Install*`, `src/oc_install.c`) and
`scripts/remote-update.mjs`. Text templates may only use `%s` (filled in
order) and `%%`. The catalog version (`OC_CATALOG_VERSION`) changes only
when an existing ID changes meaning.

## 5. Native build on AmigaOS with amake

`Makefile.amake` builds `AmiCrab`, `OpenClawNode` and `OpenClawStart` on the
Amiga itself with amake V1.0 (Alexis Wilke, Aminet `dev/c/amake_v1.00`) and
native vbcc 0.9h patch 2. It does not replace the GNU Makefile or require
any host tools on the Amiga. The compiler flags,
include order, client ids, sources and link order are the ones from the
Makefile. A host cross-build of the amake rules gives byte-identical
executables to `make` (see "Maintenance" below).

Requirements:

- AmigaOS 3.x, 68020 or better, `amake` in `C:`
- vbcc binaries and the m68k-amigaos target, with the assigns `vbcc:`,
  `vincludeos3:` and `vlibos3:` (from vbcc's `Setup-vbcc`)
- The checked-in `vendor/monocypher/` (unmodified Monocypher 4.0.3, also
  used by the cross-build)
- the SDK headers, by default in a drawer `OpenClawSDK` next to the checkout:

| Drawer | Contents | Name |
|---|---|---|
| `/OpenClawSDK/NDK` | NDK 3.2 `Include_H` | `NDKINC` |
| `/OpenClawSDK/Net` | NDK 3.2 `SANA+RoadshowTCP-IP/netinclude` | `NETINC` |
| `/OpenClawSDK/AmiSSL` | AmiSSL 5.27 SDK `include` | `SSLINC` |
| `vincludeos3:` | vbcc target includes | `VINC` |
| `vlibos3:` | vbcc target libraries | `VLIB` |

Build from the checkout drawer:

```
Stack 200000
UnSetEnv MAKEFLAGS
amake -f Makefile.amake all
```

Targets: `all`, `app`, `node`, `start`, `dirs`, `clean`. The programs are
written to `build/native/`. Only changed sources and the sources that include a
changed header are compiled again. Other drawers are set with local variables,
for example `Set NDKINC Work:NDK3.2/Include_H` before running amake.

Notes:

- Always give `-f Makefile.amake`. Without `-f`, amake reads `Makefile`, the
  GNU make file.
- amake ignores `NAME=value` on its command line. Use `Set`, as above.
- `MakeDir failed returncode 10` only means that a build drawer exists already.
- After a change to the build files or to flags, run the `clean` target first.
  amake does not track command lines.
- amake keeps the options of a run in `ENV:MAKEFLAGS`, and a second amake
  merges them over its own `-f`. `Makefile.amake` clears the variable before
  every step. After an aborted run, `UnSetEnv MAKEFLAGS` once by hand.
- amake handles only about 100 file names per run (beyond that it corrupts
  memory), and it deletes intermediate files that are not `.PRECIOUS`. That is
  why the work is split into the files in `amake/`, each with a `.PRECIOUS`
  list. Executables are linked with `vlink -F` and the lists `amake/*.lnk`,
  the same link step that vc's `aos68k` configuration runs, which keeps every
  command line short.

Maintenance: the files are generated from the Makefile, so change the
Makefile, then regenerate and check:

```sh
node scripts/gen-amake.mjs             # rewrite Makefile.amake and amake/*
node scripts/gen-amake.mjs --check     # fail if they no longer match
node scripts/gen-amake.mjs --build --vendor /path/to/vendor/monocypher
                                       # host vbcc: make and amake rules must
                                       # give byte-identical executables
```

A link rule names every object it depends on, and amake's limit applies
to it too. When a program has more objects than the generator's budget of
75 file names allows, the generator splits the check: `amake/<tag>-l<n>.amk`
names the first objects and keeps a stamp file
(`build/native/<tag>/link<n>.stamp`); an object newer than its stamp
deletes the executable, so the link step, which names the remaining
objects, links again. An unchanged tree still runs neither compiler nor
linker. `AmiCrab` needs one such step since the screenshot modules joined
it; `--check` fails when any generated file would exceed the budget.
