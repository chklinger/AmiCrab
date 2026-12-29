#!/bin/sh
set -eu

VERSION=$(sed -n 's/^#define OC_APP_VERSION "\([^"]*\)"$/\1/p' include/openclaw/oc_version.h)
DATE=$(sed -n 's/^#define OC_APP_DATE "\([^"]*\)"$/\1/p' include/openclaw/oc_version.h)
test -n "$VERSION"
test -n "$DATE"
grep -q '#define OC_APP_VERSTAG "\$VER:' include/openclaw/oc_version.h
# Product identity (0.9.21): AmiCrab, with the exact project/window title.
grep -Fxq '#define OC_APP_NAME "AmiCrab"' include/openclaw/oc_version.h
grep -Fxq '#define OC_APP_TITLE "AmiCrab - an OpenClaw Companion for AmigaOS"' include/openclaw/oc_version.h
grep -Fq '#define OC_APP_VERSTAG "$VER: " OC_APP_NAME " " OC_APP_VERSION " (" OC_APP_DATE ")"' include/openclaw/oc_version.h
grep -Fq 'WA_Title, OC_APP_TITLE,' src/oc_chat_window_amiga.c
grep -Fq 'WINDOW_IconTitle, OC_APP_NAME,' src/oc_chat_window_amiga.c
grep -Fxq 'AmiCrab - an OpenClaw Companion for AmigaOS' catalogs/OpenClaw.cd

# The version is maintained only in oc_version.h. Package texts carry the
# placeholders @VERSION@ and @DATE@, which scripts/stage-workbench-package.sh
# fills in; none of them may name the current version literally (older
# version numbers in update hints and release notes are history and stay).
head -n 1 packaging/workbench/README.txt | grep -Fq "AmiCrab @VERSION@ "
sed -n 5p packaging/workbench/Install-AmiCrab | grep -Fq "; AmiCrab @VERSION@ fallback shell installer"
grep -Fxq '; $VER: Install AmiCrab @VERSION@ (@DATE@)' packaging/workbench/Install
grep -Fq 'Echo "AmiCrab @VERSION@ was installed in' packaging/workbench/Install-AmiCrab
grep -aFxq '@$VER: AmiCrab.guide @VERSION@ (@DATE@)' packaging/workbench/AmiCrab.guide
grep -aFxq '@$VER: AmiCrab.guide @VERSION@ (@DATE@)' packaging/workbench/Help/deutsch/AmiCrab.guide
grep -Fxq 'Version:      @VERSION@' docs/dist/Workbench.readme
grep -Fxq 'Version:      @VERSION@' docs/dist/Source.readme
grep -aFq 'AmiCrab-@VERSION@-Workbench.lha' docs/dist/AmiCrab-Install.guide
grep -Fq 's/@VERSION@/$VERSION/g' scripts/stage-workbench-package.sh
VERSION_RE=$(printf '%s' "$VERSION" | sed 's/\./\\./g')
if LC_ALL=C grep -anE "(^|[^0-9.])$VERSION_RE([^0-9]|$)" packaging/workbench/Install packaging/workbench/Install-AmiCrab \
        packaging/workbench/README.txt packaging/workbench/AmiCrab.guide packaging/workbench/Help/deutsch/AmiCrab.guide \
        docs/dist/AmiCrab-Install.guide README.md DEVELOPMENT.md docs/ARCHITECTURE.md docs/BUILDING.md docs/TESTING.md \
        docs/RELEASE.md docs/USER-GUIDE.md docs/TROUBLESHOOTING.md assets/README.md |
        grep -Ev 'Changes in |[Ss]ince |[Ss]eit |[Uu]p to |[Bb]is |\(AmiCrab\.guide$'; then
    echo "the current version belongs only in oc_version.h (and the changelog)" >&2
    exit 1
fi
grep -Fq '(set knowhow @user-level)' packaging/workbench/Install
grep -Fq '(if @pretend' packaging/workbench/Install
grep -Fq '(if (= @language "deutsch")' packaging/workbench/Install

# 0.9.22: the user chooses the install drawer; SYS:Tools/AmiCrab is only
# proposed. Nothing in the package, the installers or the programs names a
# fixed drawer, and the old fixed drawer SYS:Tools/OpenClaw is mentioned only
# as the place of earlier installations to update.
grep -Fxq '#define OC_INSTALL_DEFAULT_DRAWER "SYS:Tools/AmiCrab"' include/openclaw/oc_version.h
# The Installer's askdir picks an existing drawer (it falls back to the
# nearest existing one for a new path): AmiCrab gets its own drawer there,
# SYS:Tools proposed, unless the choice already holds an installation.
grep -Fq '(set default-parent "SYS:Tools")' packaging/workbench/Install
grep -Fq '(set default-drawer (tackon default-parent "AmiCrab"))' packaging/workbench/Install
grep -Fq '(set place (askdir' packaging/workbench/Install
grep -Fq '(default default-parent)' packaging/workbench/Install
grep -Fq '(set target (tackon place "AmiCrab"))' packaging/workbench/Install
grep -Fq '(if (<> (exists (tackon place "OpenClawNode")) 0)' packaging/workbench/Install
if grep -Fq '(newpath)' packaging/workbench/Install; then
    echo "askdir must not offer new paths: Installer substitutes an existing ancestor" >&2
    exit 1
fi
grep -Fxq '.key DRAWER' packaging/workbench/Install-AmiCrab
grep -Fxq '.def DRAWER SYS:Tools/AmiCrab' packaging/workbench/Install-AmiCrab
if grep -n 'SYS:Tools/OpenClaw' src/*.c include/openclaw/*.h tools/*.c assets/icon/*.py scripts/iconkit.py \
        packaging/workbench/Install-AmiCrab packaging/workbench/README.txt | grep -v 'up to 0\.9\.21'; then
    echo "no fixed drawer may be named outside update hints" >&2
    exit 1
fi
if iconv -f latin1 -t utf-8 packaging/workbench/Install | grep -n 'SYS:Tools/OpenClaw' | grep -v 'up to 0\.9\.21\|bis 0\.9\.21'; then
    echo "the Installer may name the old drawer only as an update hint" >&2
    exit 1
fi
# The drawer-specific scripts are generated (OpenClawStart SETUP), never
# shipped; both installers run SETUP after copying.
for generated in Start-OpenClawNode Stop-OpenClawNode Uninstall-AmiCrab Start-OpenClaw Uninstall-OpenClaw AmiCrab; do
    test ! -e "packaging/workbench/$generated"
done
grep -Fq '"\" SETUP DRAWER=\"" target "\"" exec-arg' packaging/workbench/Install
# The trust mode never rewrites the whole node prefs (the chat keeps the
# Gateway address there): SETUP EXEC= replaces only the EXEC= line.
if grep -Fq '(textfile (dest prefs-file)' packaging/workbench/Install; then
    echo "the Installer must not overwrite OpenClawNode.prefs" >&2
    exit 1
fi
grep -Fq 'oc_install_set_exec(old_text' src/openclaw_start.c
grep -Fq 'AmiCrabInstall:OpenClawStart SETUP DRAWER=AmiCrabInstall:' packaging/workbench/Install-AmiCrab
grep -Fq 'Assign AmiCrabInstall: REMOVE' packaging/workbench/Install-AmiCrab
grep -Fq 'SETUP/S,DRAWER/K' src/openclaw_start.c
grep -Fq 'oc_install_script_text(script, drawer, OC_APP_VERSION' src/openclaw_start.c
grep -Fq '"Start-OpenClawNode", "Stop-OpenClawNode", "Uninstall-AmiCrab"' src/oc_install.c
# The chat program is AmiCrab with its own WBTOOL icon; the node keeps its
# OpenClaw names. Every installer copies, protects and stops them the same way.
grep -Fq '(copyfiles (source (tackon source-dir "AmiCrab"))' packaging/workbench/Install
grep -Fq '(copyfiles (source (tackon source-dir "AmiCrab.info"))' packaging/workbench/Install
grep -Fq '(protect (tackon target "AmiCrab") "+rwed")' packaging/workbench/Install
grep -Fq '(protect (tackon target "OpenClawNode") "+rwed")' packaging/workbench/Install
grep -Fq '(protect (tackon target "OpenClawStart") "+rwed")' packaging/workbench/Install
grep -Fq '(protect (tackon target "AmiCrab.info") "+rwd-e")' packaging/workbench/Install
grep -Fq 'Copy AmiCrab TO AmiCrabInstall:AmiCrab CLONE' packaging/workbench/Install-AmiCrab
grep -Fq 'Copy AmiCrab.info TO AmiCrabInstall:AmiCrab.info CLONE' packaging/workbench/Install-AmiCrab
grep -Fq 'Copy OpenClawNode TO AmiCrabInstall:OpenClawNode CLONE' packaging/workbench/Install-AmiCrab
grep -Fq 'Copy OpenClawStart TO AmiCrabInstall:OpenClawStart CLONE' packaging/workbench/Install-AmiCrab
grep -Fq '(run (cat "\"" (tackon target "OpenClawStart") "\" STOP"))' packaging/workbench/Install
grep -Fq '    AmiCrabInstall:OpenClawStart STOP' packaging/workbench/Install-AmiCrab
if grep -Fq '(copyfiles (source (tackon source-dir "OpenClaw"))' packaging/workbench/Install ||
        grep -Fq 'Copy OpenClaw TO' packaging/workbench/Install-AmiCrab; then
    echo "the retired OpenClaw chat program must not be installed" >&2
    exit 1
fi
grep -Fq '#define CHAT_NAME "AmiCrab"' src/openclaw_start.c
grep -Fq '#define CHAT_PROGRAM "AmiCrab"' src/openclaw_start.c
grep -Fq '#define OC_APP_ICON "PROGDIR:AmiCrab"' include/openclaw/oc_version.h
grep -Fq 'long __stack = 65536L;' src/openclaw_app.c
grep -Fq '{ "AmiCrab", OC_UPDATE_KIND_PROGRAM },' src/oc_update.c
grep -Fq '{ "AmiCrab.info", OC_UPDATE_KIND_DATA },' src/oc_update.c
for retired in '"OpenClaw"' '"OpenClaw.info"' '"Start-OpenClaw"' '"Uninstall-OpenClaw"' '"Start-OpenClawNode"' '"Stop-OpenClawNode"'; do
    if grep -Fq "{ $retired," src/oc_update.c; then
        echo "remote updates must not replace $retired" >&2
        exit 1
    fi
done
grep -Fq 'const UPDATABLE = ["AmiCrab", "AmiCrab.info", "OpenClawNode", "OpenClawStart", "README.txt"];' scripts/remote-update.mjs
# The release source holds no internal QA material, and nothing in it
# refers to the internal qa/ area (which is export-ignored).
grep -Fxq '/qa export-ignore' .gitattributes
if grep -rIl --exclude-dir=build --exclude-dir=.git --exclude-dir=qa --exclude=.gitattributes --exclude=check_version.sh 'qa/' . | grep -v '^./CHANGELOG.md$'; then
    echo "the product tree must not depend on qa/" >&2
    exit 1
fi
# 0.9.0 generic package: no compiled-in or shipped Gateway address. The
# node's endpoint comes only from OpenClawNode.prefs ("-" on the launcher).
grep -Fq '" - 18789 "' src/oc_install.c
if grep -En '192\.168\.|\.home\.arpa' packaging/workbench/Install packaging/workbench/Install-AmiCrab \
        packaging/workbench/README.txt src/*.c include/openclaw/*.h tools/*.c \
        assets/icon/amicrab_icon_meta.py; then
    echo "shipped code and package must not name an owner-specific host" >&2
    exit 1
fi
if grep -Eq '"GATEWAY(_ID)?=' assets/icon/amicrab_icon_meta.py; then
    echo "the shipped icon must not carry a Gateway address" >&2
    exit 1
fi
# The application icon is generated from assets/icon/ and pinned by hash.
grep -Eq '^[0-9a-f]{64}  AmiCrab\.info$' assets/icon/AmiCrab.info.sha256
test ! -e assets/icon/OpenClaw.info.sha256
grep -Fq 'ICON_NAME = "AmiCrab"' assets/icon/amicrab_icon_meta.py
grep -Fq '"IDENTITY=PROGDIR:OpenClaw.identity",' assets/icon/amicrab_icon_meta.py
if grep -Eq '^(ALIAS_|.*WBPROJECT)' assets/icon/amicrab_icon_meta.py; then
    echo "AmiCrab.info is a tool icon, not a launcher alias" >&2
    exit 1
fi
# Trust mode: chosen in the Installer (Average/Expert), kept on update,
# SAFE for new installs; documented for the owner.
grep -Fq 'EXEC=TRUSTED' packaging/workbench/Install
grep -Fq 'EXEC=SAFE' packaging/workbench/Install
grep -Fq '(askchoice' packaging/workbench/Install
grep -Fq 'Echo "EXEC=SAFE" >AmiCrabInstall:OpenClawNode.prefs' packaging/workbench/Install-AmiCrab
grep -Fq 'EXEC=TRUSTED' packaging/workbench/README.txt
grep -Fq '"OpenClawNode.prefs"' src/oc_install.c
# Remote updates never touch installation state.
for state in OpenClaw.identity credentials.occr OpenClawChat.credentials OpenClaw.token gateway-token OpenClawNode.prefs; do
    if grep -Fq "{ \"$state\"," src/oc_update.c; then
        echo "remote update must not replace $state" >&2
        exit 1
    fi
done

# 0.7.0 native settings: ENV:/ENVARC: persistence, the production menu, and
# the About/Info page share the one version definition.
grep -Fq 'ENV:OpenClaw/Companion.prefs' include/openclaw/oc_config_amiga.h
grep -Fq 'ENVARC:OpenClaw/Companion.prefs' include/openclaw/oc_config_amiga.h
# 1.0.20 (B-W5, #11): every save goes through the oc_config_save
# transaction (ENV: and ENVARC: snapshot, put back on failure), and a failed
# put-back is shown and logged, never dropped: Settings, Screenshot options
# and the window box on quit.
grep -Fq 'saved = oc_config_save_full(&save_io, OC_CONFIG_AMIGA_ENV_PATH,' src/oc_config_amiga.c
grep -Fq 'saved = oc_config_save_part(&save_io, OC_CONFIG_AMIGA_ENV_PATH,' src/oc_config_amiga.c
grep -Fq 'save_io_set_env, save_io_remove_env' src/oc_config_amiga.c
# #11: the save tells a missing file from one it cannot read; an ENV: in
# an unknown state stops Use and Save before any write.
grep -Fq 'read = read_file_strict_locked(path, output, capacity, length);' src/oc_config_amiga.c
grep -Fq 'return error == ERROR_OBJECT_NOT_FOUND || error == ERROR_DIR_NOT_FOUND ? 0 : -1;' src/oc_config_amiga.c
grep -Fq 'if (take_snapshot(io, env_path, &env_old) < 0) return OC_CONFIG_SAVE_INVALID;' src/oc_config_save.c
grep -Fq 'written->rollback_failed = saved == OC_CONFIG_AMIGA_ROLLBACK_FAILED;' src/oc_app_settings_amiga.c
grep -Fq 'write_failure = MSG_PREFS_ROLLBACK_FAILED;' src/openclaw_app.c
grep -Fq 'if (saved == OC_CONFIG_AMIGA_ROLLBACK_FAILED) settings_rollback_failed(app, 1UL);' src/openclaw_app.c
grep -Fq 'if (oc_config_amiga_save_window_box(&app->settings) == OC_CONFIG_AMIGA_ROLLBACK_FAILED)' src/openclaw_app.c
grep -Fq 'set_status(app, oc_text(MSG_PREFS_ROLLBACK_FAILED));' src/openclaw_app.c
if grep -En '\(void\)oc_config_amiga_save(_window_box|_shot_defaults)?\(' src/*.c; then
    echo "a settings save result must not be dropped: ROLLBACK_FAILED is shown (B-W5)" >&2
    exit 1
fi
if grep -En 'SetVar\(' src/oc_config_amiga.c | grep -v 'ENV_VAR_NAME'; then
    echo "ENV: is set only through set_env, inside the save transaction (B-W5)" >&2
    exit 1
fi
grep -Fq 'WINDOW_NewMenu, spec->menu->items' src/oc_chat_window_amiga.c
grep -Fq 'oc_text(MSG_MENU_SETTINGS)' src/oc_chat_window_amiga.c
grep -Fq 'oc_chat_window_amiga_menu_init(&app->menu);' src/openclaw_app.c
grep -Fq 'OC_PREFS_PAGE_INFO' src/openclaw_app.c
grep -Fq 'OC_APP_VERSION, OC_APP_DATE' src/openclaw_prefs.c
grep -Fq 'Companion.prefs' packaging/workbench/README.txt
grep -Fq 'Project > Settings' packaging/workbench/README.txt

# 0.9.18 localization: English is built in; the German catalog, help and
# credits are installed into the program drawer by every installer, removed
# by the uninstaller, and no installer writes LOCALE: or Locale settings.
grep -Fq 'oc_text_amiga_open()' src/openclaw_app.c
grep -Fq 'OC_BuiltInLanguage, (ULONG)"english"' src/oc_text_amiga.c
grep -Fq 'Settings ...' catalogs/OpenClaw.cd
grep -Fq 'Einstellungen ...' catalogs/deutsch.ct
grep -Fq "## version \$VER: OpenClaw.catalog 1." catalogs/deutsch.ct
# The help is AmiCrab.guide (0.9.23); every installer, the uninstaller, the
# stager, the remote updater and the About page use that name, and updates
# remove the OpenClaw.guide of earlier versions.
for doc in AmiCrab.guide Credits.txt Help/deutsch/AmiCrab.guide Catalogs/deutsch/OpenClaw.catalog; do
    grep -Fq "$doc" packaging/workbench/Install-AmiCrab
    grep -Fq "\"$doc\"" src/oc_install.c
    grep -Fq "$doc" scripts/stage-workbench-package.sh
    grep -Fq "$doc" scripts/remote-update.mjs
done
grep -Fq '(tackon source-dir "Catalogs/deutsch/OpenClaw.catalog")' packaging/workbench/Install
grep -Fq '(tackon source-dir "Help/deutsch/AmiCrab.guide")' packaging/workbench/Install
grep -Fq '(tackon source-dir "AmiCrab.guide")' packaging/workbench/Install
grep -Fq '(delete (tackon target "OpenClaw.guide"))' packaging/workbench/Install
grep -Fq '(delete (tackon target "Help/deutsch/OpenClaw.guide"))' packaging/workbench/Install
grep -Fq 'Delete AmiCrabInstall:OpenClaw.guide QUIET' packaging/workbench/Install-AmiCrab
grep -Fq 'Delete AmiCrabInstall:Help/deutsch/OpenClaw.guide QUIET' packaging/workbench/Install-AmiCrab
grep -Fq '"OpenClaw.guide", "Help/deutsch/OpenClaw.guide", NULL' src/oc_install.c
grep -Fq '(tackon source-dir "Credits.txt")' packaging/workbench/Install
# 0.9.24: both installers copy the licence texts of the package into the
# drawer (fresh and update), SETUP protects them, the uninstaller and the
# remote updater know them, and the stager ships them under these names.
for doc in LICENSE THIRD-PARTY-NOTICES.txt; do
    grep -Fq "(copyfiles (source (tackon source-dir \"$doc\"))" packaging/workbench/Install
    grep -Fq "(protect (tackon target \"$doc\") \"+rwd-e\")" packaging/workbench/Install
    grep -Fqx "Copy $doc TO AmiCrabInstall:$doc CLONE" packaging/workbench/Install-AmiCrab
    grep -Fqx "If NOT EXISTS $doc" packaging/workbench/Install-AmiCrab
    grep -Fq "\"$doc\"" src/oc_install.c
    grep -Fq "\"$doc\"" scripts/remote-update.mjs
    grep -Fq "\"\$PACKAGE_DIR/$doc\"" scripts/stage-workbench-package.sh
    grep -Fq "$doc" packaging/workbench/README.txt
done
# 0.9.25: the Install icon names Installer without a drawer (Workbench
# finds SYS:System/Installer of AmigaOS 3.2 and C:Installer of earlier or
# updated systems through its command path), and OpenClawStart SETUP gives
# the drawer a drawer icon when it has none, never replacing one.
grep -Fxq '#define INSTALLER_DEFAULT_TOOL "Installer"' tools/make_installer_icon_amiga.c
grep -Fq 'object->do_DefaultTool = INSTALLER_DEFAULT_TOOL;' tools/make_installer_icon_amiga.c
if grep -En '^[^/]*"[A-Za-z]*:[^"]*Installer"' tools/make_installer_icon_amiga.c; then
    echo "the Install icon must not name a fixed Installer drawer" >&2
    exit 1
fi
grep -Fq 'object = GetDefDiskObject(WBDRAWER);' src/openclaw_start.c
grep -Fq 'if (path_exists(icon)) {' src/openclaw_start.c
grep -Fq '    ensure_drawer_icon(drawer);' src/openclaw_start.c
grep -Fq 'If NOT EXISTS *' src/oc_install.c
if grep -En '^[^;]*(LOCALE:|ENVARC:Sys|ENV:Sys)' packaging/workbench/Install packaging/workbench/Install-AmiCrab \
        src/oc_install.c; then
    echo "installers must not touch the user's locale settings" >&2
    exit 1
fi
test -f packaging/workbench/AmiCrab.guide
test -f packaging/workbench/Help/deutsch/AmiCrab.guide
test ! -e packaging/workbench/OpenClaw.guide
grep -aFxq '@database AmiCrab.guide' packaging/workbench/AmiCrab.guide
grep -aFxq '@database AmiCrab.guide' packaging/workbench/Help/deutsch/AmiCrab.guide
grep -Fq 'PREFS_CREDITS_PATH "PROGDIR:Credits.txt"' src/openclaw_prefs.c
grep -Fq 'PREFS_GUIDE_NAME "AmiCrab.guide"' src/openclaw_prefs.c

# Release texts: Aminet-style readmes and the German install guide
# (installed with the package as AmiCrab-Install.guide).
test "$(ls docs/dist | LC_ALL=C sort | tr '\n' ' ')" = "AmiCrab-Install.guide Source.readme Workbench.readme "
grep -aFxq '@database AmiCrab-Install.guide' docs/dist/AmiCrab-Install.guide
# The changelog has an entry for the current version, under its
# Major.Minor (1.0.16: "## 1.0 ..." then "### 1.0.16 - ..."), and only
# three-part versions (no fourth component for users).
MAJOR_MINOR=$(printf '%s' "$VERSION" | sed 's/^\([0-9]*\.[0-9]*\)\..*$/\1/' | sed 's/\./\\./g')
printf '%s\n' "$VERSION" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+$'
grep -q "^## $MAJOR_MINOR " CHANGELOG.md
grep -q "^### $VERSION_RE " CHANGELOG.md
FIRST_GROUP=$(grep -m1 '^## ' CHANGELOG.md)
case "$FIRST_GROUP" in
    "## $(printf '%s' "$VERSION" | sed 's/^\([0-9]*\.[0-9]*\)\..*$/\1/') "*) ;;
    *) echo "the current Major.Minor must come first in CHANGELOG.md" >&2; exit 1 ;;
esac
FIRST_BUILD=$(grep -m1 '^### ' CHANGELOG.md)
case "$FIRST_BUILD" in
    "### $VERSION "*) ;;
    *) echo "the current build must be the first entry in CHANGELOG.md" >&2; exit 1 ;;
esac
# Native LhA (68k) stores file names longer than 37 characters under a wrong
# path; keep every name in the source tree at or below 37. Build output and
# the Git repository's own metadata (.git: a directory, or a file in a
# worktree) are never packaged; every other file, tracked or not, is checked.
LONG=$(find . \( -path ./build -o -path ./.git -o -path ./qa \) -prune -o -type f -print | awk -F/ 'length($NF) > 37')
if [ -n "$LONG" ]; then
    echo "file names longer than 37 characters: $LONG" >&2
    exit 1
fi
grep -Fq 'AmiCrab-$VERSION-Workbench' scripts/stage-workbench-package.sh
grep -Fq 'AmiCrab-$VERSION-src' scripts/make-source-package.sh
grep -Fq '"APPNAME=" OC_APP_NAME " " OC_APP_VERSION' tools/make_installer_icon_amiga.c
# TextEditor performs nondestructive dynamic wrapping at the visible gadget
# edge by default. WrapBorder is a hard column number, not a pixel margin.
if grep -Eq 'GA_TEXTEDITOR_(WrapBorder|HorizontalScroll)' src/openclaw_app.c src/oc_chat_window_amiga.c; then
    echo "chat TextEditors must use dynamic wrapping at the gadget edge" >&2
    exit 1
fi
grep -Fq 'current gadget edge' src/oc_chat_window_amiga.c
# Deferred layout is safe only while both NDK-mandated notifications are
# requested and serviced in the application task.
grep -Fq 'LAYOUT_DeferLayout, TRUE' src/oc_chat_window_amiga.c
grep -Fq 'IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_IDCMPUPDATE' src/oc_chat_window_amiga.c
# The IDCMP hook reads the notifications through oc_chat_window_amiga.c and
# services them in the window (oc_chat_input_plan_message).
grep -Fq 'FindTagItem(LAYOUT_RequestRefresh' src/oc_chat_window_amiga.c
grep -Fq 'FindTagItem(LAYOUT_RequestLayout' src/oc_chat_window_amiga.c
grep -Fq 'oc_chat_input_plan_message(&event, &state, &plan);' src/openclaw_app.c
grep -Fq 'RefreshGList(app->gadgets[OC_GID_ROOT]' src/openclaw_app.c
grep -Fq 'RethinkLayout(app->gadgets[OC_GID_ROOT]' src/openclaw_app.c
grep -Fq 'GID_TRANSCRIPT_SCROLL' src/openclaw_app.c
grep -Fq '#define OC_APP_DEFAULT_HISTORY 200U' include/openclaw/oc_app_options.h
grep -Fq 'input.default_history = OC_APP_DEFAULT_HISTORY;' src/openclaw_app.c
# History is paged: a small newest page, older pages by Gateway offset, and
# no fixed display cap or count-based overflow advice.
grep -Fq '#define OC_CHAT_HISTORY_PAGE_BYTES 32768U' include/openclaw/oc_chat.h
grep -Fq 'maxBytes' src/oc_chat.c
grep -Fq '",\"offset\":"' src/oc_chat.c
grep -Fq 'OC_CHAT_AMIGA_JOB_OLDER' src/openclaw_app.c
grep -Fq 'IDCMP_NEWSIZE' src/oc_chat_window_amiga.c
grep -Fq 'WMHI_NEWSIZE' src/openclaw_app.c
if grep -q 'HISTORY-Anzahl verkleinern' src/*.c; then
    echo "history paging must not ask the user to shrink HISTORY" >&2
    exit 1
fi
if grep -q 'APP_TRANSCRIPT_CAPACITY' src/openclaw_app.c; then
    echo "the transcript must not have a fixed capacity" >&2
    exit 1
fi
# AmigaOS 3.2.3 lays out new transcript contents late: the view is checked
# on every tick, only explicit scroll input ends following, and the cursor
# is never moved (texteditor 47.69 shows a cursor it scrolled to as the top
# line).
grep -Fq 'IDCMP_INTUITICKS' src/oc_chat_window_amiga.c
grep -Fq 'oc_tv_wanted_first(&app->scroll, total, visible)' src/openclaw_app.c
# Reading the composer's cursor for the proof log is fine; setting one is not,
# except repair_composer_view putting the composer's cursor back exactly
# where it was (paragraph view[1], column view[0]) after its view repair.
# The COMPOSERLOG= trace (0.9.34) reads the cursor from the composer's own
# notifications through one table of tags, used only with FindTagItem.
grep -Fq 'SetGadgetAttrs(input, app->window, NULL, GA_TEXTEDITOR_CursorY, view[1],' src/openclaw_app.c
test "$(grep -c 'traced\[' src/openclaw_app.c)" = 2
grep -Fq 'tag = FindTagItem(traced[i], tags);' src/openclaw_app.c
if grep 'GA_TEXTEDITOR_Cursor[XY]' src/openclaw_app.c src/oc_chat_window_amiga.c |
        grep -v 'GetAttr(GA_TEXTEDITOR_Cursor[XY], (Object \*)app->gadgets\[OC_GID_INPUT\]' |
        grep -Fv 'SetGadgetAttrs(input, app->window, NULL, GA_TEXTEDITOR_CursorY, view[1],' |
        grep -Fxv 'src/openclaw_app.c:            GA_TEXTEDITOR_CursorX, GA_TEXTEDITOR_CursorY, GA_TEXTEDITOR_Prop_First,' |
        grep -Evq '^[^:]*: +GA_TEXTEDITOR_CursorX, view\[0\], TAG_END\);$'; then
    echo "the transcript cursor must not be moved to scroll" >&2
    exit 1
fi
# Messages of other clients: the idle window subscribes to its session.
grep -Fq 'sessions.messages.subscribe' src/oc_chat.c
# One persistent session worker owns the connection for the window's lifetime.
grep -Fq 'maybe_start_idle_session' src/openclaw_app.c
grep -Fq 'run_session' src/oc_chat_amiga.c
grep -Fq 'sessions.messages.unsubscribe' src/oc_chat.c
# The node LED reads the node's own published status.
grep -Fq 'oc_node_status_read' src/oc_node_led_amiga.c
grep -Fq 'oc_node_led_update(&app->node_led' src/openclaw_app.c
grep -Fq 'oc_node_status_publish' src/openclaw_node.c
grep -Fq 'note_foreign_event' src/oc_chat_amiga.c
# The worker is cancelled with Ctrl-C and shares vbcc's stdio state: the
# library's Ctrl-C exit stays disabled and file access is serialized.
grep -Fq 'void _chkabort(void)' src/oc_chat_amiga.c
grep -Fq 'oc_chat_amiga_files_init();' src/openclaw_app.c
# The composer keeps the established fixed height until its divider is
# moved (0.9.36): the default is box.composer_height as min and max.
grep -Fq 'split_metrics.composer_height = box.composer_height;' src/oc_chat_window_amiga.c
grep -Fq 'CHILD_MinHeight, oc_chat_split_amiga_composer_min(splits)' src/oc_chat_window_amiga.c
grep -Fq 'CHILD_MaxHeight, oc_chat_split_amiga_composer_max(splits)' src/oc_chat_window_amiga.c
grep -Fq ': (ULONG)split->composer_height;' src/oc_chat_split_amiga.c
if grep -q 'GID_INPUT_VSCROLL' src/openclaw_app.c include/openclaw/oc_chat_window.h src/oc_chat_window_amiga.c; then
    echo "composer must not have a separate scrollbar" >&2
    exit 1
fi
# A running reply occupies the single worker and therefore locks Send and
# session changes, but must not stop the user composing the next message.
grep -Fq 'disabled[0] = input->need_identity != 0;' src/oc_chat_window.c
grep -Fq 'OC_GID_INPUT, OC_GID_SEND, OC_GID_TREE, OC_GID_VIEW, OC_GID_ADD, OC_GID_REMOVE,' src/oc_chat_window.c
grep -Fq 'oc_chat_window_amiga_controls(app->gadgets, app->window, app->disabled_shown, &input);' src/openclaw_app.c
# The sidebar's + and - (successors of Neuer Thread) lock the same way.
grep -Fq 'disabled[4] = locked || input->archive_view;' src/oc_chat_window.c
grep -Fq 'disabled[5] = locked || input->archive_view;' src/oc_chat_window.c
grep -Fq 'input.archive_view = app->nav.view != APP_VIEW_ACTIVE;' src/openclaw_app.c
# Unchanged GA_Disabled values are not sent again on every reply event: the
# active composer lost its focus to them (user report, 2026-12-17).
grep -Fq 'if (shown[id] == want) continue;' src/oc_chat_window_amiga.c
grep -Fq 'Keep the composer editable while a reply is in flight.' src/oc_chat_window.c
# 0.7.5 update handoff: only a confirmed new node restarts a previously open
# chat, and the orderly CTRL-C exit carries an unfinished draft through T:.
grep -Fq 'chat_was_running = chat_running();' src/openclaw_start.c
grep -Fq 'if (chat_was_running) (void)restart_chat(dir);' src/openclaw_start.c
grep -Fq 'APP_COMPOSER_DRAFT "T:OpenClawComposer.draft"' src/openclaw_app.c
grep -Fq 'save_composer_draft(app);' src/openclaw_app.c
# The roster keeps the Mac Sessions window's content with a smaller wire
# projection; automation and agent-run rows must not be hidden.
grep -Fq '\"rowMode\":\"compact\"' src/oc_chat.c
grep -Fq '#define CHAT_GATEWAY_TOKEN_CAPACITY 16384U' src/oc_chat_amiga.c
grep -Fq 'dense 64-row sessions response fits production token workspace' tests/test_chat.c
grep -Fq 'tree->hidden[i] = 0U;' src/oc_session_tree.c
grep -Fq '"MINUSER=NOVICE"' tools/make_installer_icon_amiga.c
grep -Fq '"DEFUSER=AVERAGE"' tools/make_installer_icon_amiga.c
# 0.8.4: one system drawing path for the transcript. No private RGB pixel
# renderer, and the colour chooser offers exactly the screen pens it draws.
if grep -Eq 'WritePixelArray|cybergraphics|RECTFMT' src/openclaw_app.c src/oc_transcript_amiga.c src/oc_chat_window_amiga.c; then
    echo "the transcript must be drawn with Text() and screen pens" >&2
    exit 1
fi
if grep -Eq 'GETCOLOR_|GetColorObject' src/openclaw_prefs.c; then
    echo "the colour chooser must offer screen palette pens" >&2
    exit 1
fi
grep -Fq 'PALETTE_NumColours' src/openclaw_prefs.c
# The painter lives in oc_transcript_amiga.c since the window was split.
grep -Fq 'SetSoftStyle(rp, role_soft_style' src/oc_transcript_amiga.c
grep -Fq 'ScrollRaster(rp, 0,' src/oc_transcript_amiga.c
grep -Fq 'ReleasePen(t->pen_screen->ViewPort.ColorMap' src/oc_transcript_amiga.c
grep -Fq 'oc_tl_update_at(&t->layout' src/oc_transcript_amiga.c
grep -Fq 'SPACE_RenderHook, spec->transcript_hook' src/oc_chat_window_amiga.c
grep -Fq 'spec.transcript_hook = oc_transcript_amiga_hook(&app->transcript);' src/openclaw_app.c
# The session sidebar's rows and render hook live in oc_sidebar_amiga.c:
# every session row is hook-drawn (bold, activity symbol, hit records),
# and the window's list gadget shows the module's nodes.
grep -Fq 'LBNCA_RenderHook, (ULONG)&sidebar->render_hook' src/oc_sidebar_amiga.c
grep -Fq 'SetSoftStyle(rp, known && sidebar->bold[data - 1UL] ? FSF_BOLD' src/oc_sidebar_amiga.c
grep -Fq 'LISTBROWSER_Labels, spec->sidebar_labels' src/oc_chat_window_amiga.c
grep -Fq 'spec.sidebar_labels = oc_sidebar_amiga_labels(&app->sidebar);' src/openclaw_app.c
grep -Fq 'oc_sidebar_amiga_attach(&app->sidebar, app->gadgets[OC_GID_TREE])' src/openclaw_app.c
# The window builds the transcript text, coalesces live replies and reads
# worker events through the host-tested rules, not inline copies of them.
grep -Fq 'oc_ct_contents_with(&app->contents, &app->send.outbox,' src/openclaw_app.c
grep -Fq 'oc_live_plan(&app->live' src/openclaw_app.c
grep -Fq 'oc_ce_life_route(&app->life, event->kind, event->stage' src/openclaw_app.c
grep -Fq 'return oc_ce_route_event(kind, stage, life->session_running, life->command_active,' src/oc_chat_events.c
grep -Fq 'oc_ce_plan_job(&input, plan)' src/openclaw_app.c
grep -Fq 'plan_job_end(app, event, &plan);' src/openclaw_app.c
# Senden, Abbrechen and the queue follow oc_chat_send's tested rules.
grep -Fq 'oc_chat_send_abort_plan(&app->send, &input, &slot)' src/openclaw_app.c
grep -Fq 'oc_chat_send_next_abort(&app->send, &request)' src/openclaw_app.c
grep -Fq 'oc_chat_send_next(&app->send, outbox_now(), &slot)' src/openclaw_app.c
# Run events, a SEND's end, idle events, the session's end and the
# connection test follow oc_chat_events' plans; the sidebar's actions
# oc_sidebar_actions; window input, Copy and Paste oc_chat_window's input rules.
grep -Fq 'oc_ce_plan_run(&input, &plan);' src/openclaw_app.c
grep -Fq 'oc_ce_plan_send(&input, &plan);' src/openclaw_app.c
grep -Fq 'oc_ce_life_plan_idle(&app->life, event->kind, event->stage' src/openclaw_app.c
grep -Fq 'return oc_ce_plan_idle(kind, stage, life->command_active, live_open);' src/oc_chat_events.c
grep -Fq 'end = oc_ce_life_session_end(&app->life, event->outcome);' src/openclaw_app.c
grep -Fq 'end = oc_ce_plan_session_end(life->command_active, outcome);' src/oc_chat_events.c
# The worker's life (session, command, failure, link, refresh after a
# reply, jobs) is oc_ce_life; the reconnect and the test limit are
# oc_chat_retry and oc_chat_test_limit; the worker's system calls for
# start, post, abort, activity check and stop are oc_chat_amiga's.
grep -Fq 'oc_ce_life_link(&app->life, event->detail, &link);' src/openclaw_app.c
grep -Fq 'oc_chat_retry_tick(&app->retry, now, oc_chat_retry_due(&app->retry, now)' src/openclaw_app.c
grep -Fq 'delay = oc_chat_retry_failed(&app->retry, app_ticks());' src/openclaw_app.c
grep -Fq 'oc_chat_test_limit_tick(&app->test_limit, app_ticks(),' src/openclaw_app.c
grep -Fq 'if (!oc_chat_amiga_start(&app->worker, &app->turn)) return 0;' src/openclaw_app.c
# B-W1: every stop of the chat worker reports an overdue wait and takes
# back a stale "please wait"; the terminal's stop reports through the same
# callback. An overdue callback only shows the wait: no log, no file, no
# file lock (the stuck worker may hold the lock).
grep -Fq 'if (oc_chat_amiga_stop(&app->worker, app->worker_port, stop_overdue, app) != 0UL)' src/openclaw_app.c
grep -Fq '(void)oc_chat_amiga_stop(&app->worker, app->worker_port, stop_overdue, app);' src/openclaw_app.c
grep -Fq 'oc_term_amiga_free(app->term, stop_overdue, app);' src/openclaw_app.c
if grep -En 'oc_chat_amiga_stop\(&app->worker, app->worker_port\);|oc_term_amiga_free\(app->term\);' src/openclaw_app.c; then
    echo "every worker stop needs the overdue report (B-W1)" >&2
    exit 1
fi
for overdue in 'src/openclaw_app.c:stop_overdue' 'src/oc_shot_amiga.c:shot_stop_overdue'; do
    file=${overdue%%:*}
    name=${overdue#*:}
    body=$(sed -n "/^static void $name(/,/^}/p" "$file")
    test -n "$body"
    if printf '%s\n' "$body" | grep -En 'log_|_log\(|files_obtain|ObtainSemaphore|fopen|Open\(|Delay\('; then
        echo "$name must not block: no log, file or lock in an overdue callback" >&2
        exit 1
    fi
done
if grep -n 'term_stop_overdue' src/oc_term_amiga.c; then
    echo "the terminal's overdue wait is reported by the caller, not logged" >&2
    exit 1
fi
# F-H3: no keepalive PING over the blocking send; PING, PONG and CLOSE are
# bounded by a deadline on the clock, not by a count of predicate calls.
if grep -n 'ws_send(&rt->ws, OC_WS_OPCODE_PING' src/oc_term_amiga.c; then
    echo "terminal keepalive PINGs go through oc_term_ws_ping (bounded, F-H3)" >&2
    exit 1
fi
test "$(grep -c 'oc_term_ws_ping(&rt->ws,' src/oc_term_amiga.c)" -eq 2
grep -Fq 'if (oc_amiga_socket_clock_ms() - ws->control_started >= ws->control_limit_ms) return 1;' src/oc_ws_amiga.c
if grep -n 'control_polls\|SEND_POLLS' src/oc_ws_amiga.c include/openclaw/oc_ws_amiga.h; then
    echo "control frames are bounded by time, not by predicate calls" >&2
    exit 1
fi
if grep -En 'send_raw\(ws, [a-z_]+, NULL, NULL\)' src/oc_ws_amiga.c; then
    echo "control frames never use the blocking send (F-H3)" >&2
    exit 1
fi
for renamed in 'oc_socket_media_amiga.h:oc_media' 'oc_socket_update_amiga.h:oc_upd' 'oc_ws_term_amiga.h:oc_term'; do
    grep -Fq "#define oc_amiga_socket_clock_ms ${renamed#*:}_socket_clock_ms" "include/openclaw/${renamed%%:*}"
done
grep -Fq '#define oc_amiga_ws_ping oc_term_ws_ping' include/openclaw/oc_ws_term_amiga.h
if grep -Eq 'app->(session_running|command_active|session_failed|link_state|reconnect_|auto_reconnect|refresh_after_send|refreshing_after_send|jobs_started|test_deadline|test_timed_out)|Forbid\(\)|oc_amiga_worker_start\(' src/openclaw_app.c; then
    echo "the worker's life belongs to oc_ce_life, oc_chat_retry, oc_chat_test_limit and oc_chat_amiga" >&2
    exit 1
fi
grep -Fq 'oc_sa_plan_click(&click)' src/openclaw_app.c
grep -Fq 'oc_sa_plan_remove(app->nav.view' src/openclaw_app.c
grep -Fq 'oc_sa_plan_patch_result(target->archive' src/oc_sidebar_actions.c
# The sidebar's navigation state (view, list, pages, search, archive
# target, deferred switch, right button) lives in oc_sa_nav.
grep -Fq 'oc_sa_nav_patch_done(&app->nav, &app->sidebar.lists' src/openclaw_app.c
grep -Fq 'oc_sa_nav_job(&app->nav, job == OC_CHAT_AMIGA_JOB_SESSIONS' src/openclaw_app.c
grep -Fq 'oc_sa_nav_take_switch(&app->nav, key, sizeof(key))' src/openclaw_app.c
if grep -Eq 'pending_switch|want_view_load|sessions_more_offset|archive_query|context_pending' src/openclaw_app.c; then
    echo "the sidebar's navigation state belongs to oc_sa_nav (oc_sidebar_actions.h)" >&2
    exit 1
fi
# Unread markers, activity facts and title watches are coordinated by
# oc_sidebar_marks (one quiet roster check, one row sync, one timer need).
grep -Fq 'oc_sidebar_marks_sync_due(&app->marks, &app->send.outbox)' src/openclaw_app.c
grep -Fq 'oc_sidebar_marks_check(&app->marks, now,' src/openclaw_app.c
if grep -Eq 'oc_chat_(unread|activity|title)_[a-z_]+\(' src/openclaw_app.c; then
    echo "unread, activity and title rules are reached through oc_sidebar_marks" >&2
    exit 1
fi
# Scroll input between checks and the older-page decision belong to the
# view policy (oc_tv_follow) and the transcript's paging state.
grep -Fq 'oc_tv_follow_track(&app->scroll, first, total, visible, &want)' src/openclaw_app.c
grep -Fq 'oc_tv_follow_wants_older(&app->scroll, first, total, visible)' src/openclaw_app.c
grep -Fq 'app->turn.page_offset = oc_ct_older_begin(&app->contents);' src/openclaw_app.c
if grep -Eq 'app->(user_scroll|layout_changed)|contents\.older_(loading|failed) = ' src/openclaw_app.c; then
    echo "scroll input and paging state belong to oc_tv_follow and oc_chat_transcript" >&2
    exit 1
fi
grep -Fq 'oc_chat_copy_from(1, marked' src/openclaw_app.c
# The clipboard (iffparse.library only for one write) belongs to
# oc_chat_window_amiga.c; the window opens no IFF handle itself.
grep -Fq 'struct Library *IFFParseBase = NULL;' src/oc_chat_window_amiga.c
grep -Fq 'CloseLibrary(IFFParseBase);' src/oc_chat_window_amiga.c
if grep -Eq 'IFFParseBase|AllocIFF|OpenClipboard' src/openclaw_app.c; then
    echo "the clipboard belongs to oc_chat_window_amiga.c" >&2
    exit 1
fi
# #50: system.run's shell gets its stack explicitly, and its script comes
# from oc_ni_run_script (with the Stack line), not from hand-written FPuts.
grep -Fq 'tags[3].ti_Tag = NP_StackSize;' src/oc_node_platform_amiga.c
grep -Fq 'tags[3].ti_Data = OC_NI_RUN_STACK_BYTES;' src/oc_node_platform_amiga.c
grep -Fq 'oc_ni_run_script(script_text, sizeof(script_text), command_line, rc_path)' src/oc_node_platform_amiga.c
if grep -Fn 'FailAt 2147483647\n") != 0L' src/oc_node_platform_amiga.c; then
    echo "the system.run script is built by oc_ni_run_script (#50)" >&2
    exit 1
fi
# #51: the run's cwd is entered around SystemTagList and left again.
grep -Fq 'if (dir != 0) caller_dir = CurrentDir(dir);' src/oc_node_platform_amiga.c
grep -Fq '(void)CurrentDir(caller_dir);' src/oc_node_platform_amiga.c
# ... and the shell, which starts in that cwd, finds Execute by its path.
grep -Fq 'oc_buffer_append_text(&buffer, "C:Execute ");' src/oc_node_platform_amiga.c
if grep -Fn 'oc_buffer_append_text(&buffer, "Execute ");' src/oc_node_platform_amiga.c; then
    echo "system.run starts C:Execute by its path: the shell runs in the request's cwd (#51)" >&2
    exit 1
fi
# ... and with a cwd only while the script's helpers are resident and the
# program is absolute, checked before any file is made.
grep -Fq 'if (!oc_ni_run_line_cwd_ok(command_line)) return ERROR_BAD_TEMPLATE;' src/oc_node_platform_amiga.c
grep -Fq 'if (!amiga_run_helpers_resident()) return ERROR_OBJECT_NOT_FOUND;' src/oc_node_platform_amiga.c
grep -Fq 'name = oc_ni_run_script_helper(i)) != NULL' src/oc_node_platform_amiga.c
grep -Fq 'segment->seg_UC < CMD_INTERNAL' src/oc_node_platform_amiga.c
# #47: the dispatcher's clock is the E-clock (DateStamp only as a fallback
# through oc_ni_clock_coarse), also for a late answer (screen.snapshot).
test "$(grep -c 'oc_ni_dispatcher_set_now(&runtime->dispatcher, dispatcher_now(runtime));' src/oc_node_session_amiga.c)" -eq 2
if grep -Fn 'oc_ni_dispatcher_set_now(&runtime->dispatcher, now_ms());' src/oc_node_session_amiga.c; then
    echo "the dispatcher clock is monotonic (ReadEClock via dispatcher_now), not DateStamp (#47)" >&2
    exit 1
fi
grep -Fq 'frequency = ReadEClock(&value);' src/oc_node_session_amiga.c
grep -Fq 'return oc_ni_clock_eclock(&runtime->clock,' src/oc_node_session_amiga.c
if test -n "${PACKAGE_BASENAME:-}"; then
    test "$PACKAGE_BASENAME" = "AmiCrab-$VERSION-Workbench"
fi
printf 'version check passed: %s\n' "$VERSION"
