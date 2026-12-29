#!/bin/sh
# Stages the Workbench package of the current version:
#   build/package/AmiCrab-<version>-Workbench/
#
#   INSTALL_INFO=/path/to/Install.info ./scripts/stage-workbench-package.sh
#
# The version and date come only from include/openclaw/oc_version.h. The
# package texts in packaging/workbench/ and docs/dist/ carry the
# placeholders @VERSION@ and @DATE@, which are filled in here; no staged
# file may keep a placeholder.
#
# The program icon AmiCrab.info is built on the host from assets/icon/
# (scripts/iconkit.py) and must match its pinned SHA-256. The icon of the
# Installer script uses the system's default project image and is therefore
# made on an Amiga: copy build/amiga/MakeInstallerIcon there, run
#   MakeInstallerIcon RAM:Install
# and pass the resulting RAM:Install.info as INSTALL_INFO. It must name the
# same version (ToolType APPNAME=AmiCrab <version>).
#
# The package never contains an identity, a token, credentials or a Gateway
# address. Node scripts and the uninstaller are not package files either:
# the installers generate them for the chosen drawer (OpenClawStart SETUP).
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
APP_DIR=$(dirname "$SCRIPT_DIR")
cd "$APP_DIR"
VERSION=$(sed -n 's/^#define OC_APP_VERSION "\([^"]*\)"$/\1/p' include/openclaw/oc_version.h)
DATE=$(sed -n 's/^#define OC_APP_DATE "\([^"]*\)"$/\1/p' include/openclaw/oc_version.h)
test -n "$VERSION" && test -n "$DATE"
PACKAGE_DIR=${PACKAGE_DIR:-$APP_DIR/build/package/AmiCrab-$VERSION-Workbench}
INSTALL_INFO=${INSTALL_INFO:-}
if [ -z "$INSTALL_INFO" ] || [ ! -f "$INSTALL_INFO" ]; then
    echo "INSTALL_INFO must name the Install.info made by MakeInstallerIcon on an Amiga" >&2
    echo "(make build/amiga/MakeInstallerIcon; see the comment at the top of this script)" >&2
    exit 1
fi
grep -aq "APPNAME=AmiCrab $VERSION" "$INSTALL_INFO" || {
    echo "$INSTALL_INFO is not the Installer icon of AmiCrab $VERSION" >&2
    exit 1
}

sh tests/check_version.sh >/dev/null
make amiga-package-binaries >/dev/null
python3 -I -B scripts/iconkit.py check build/generated/AmiCrab.info >/dev/null

# Copies a package text and fills in the version from oc_version.h.
fill()
{
    LC_ALL=C sed -e "s/@VERSION@/$VERSION/g" -e "s/@DATE@/$DATE/g" "$1" >"$2"
    if LC_ALL=C grep -q '@VERSION@\|@DATE@' "$2"; then
        echo "placeholder left in $2" >&2
        exit 1
    fi
}

rm -rf "$PACKAGE_DIR"
mkdir -p "$PACKAGE_DIR/Help/deutsch" "$PACKAGE_DIR/Catalogs/deutsch"
cp build/amiga/AmiCrab build/amiga/OpenClawNode build/amiga/OpenClawStart "$PACKAGE_DIR/"
cp build/generated/AmiCrab.info "$PACKAGE_DIR/AmiCrab.info"
cp "$INSTALL_INFO" "$PACKAGE_DIR/Install.info"
fill packaging/workbench/Install "$PACKAGE_DIR/Install"
fill packaging/workbench/Install-AmiCrab "$PACKAGE_DIR/Install-AmiCrab"
fill packaging/workbench/README.txt "$PACKAGE_DIR/README.txt"
fill packaging/workbench/AmiCrab.guide "$PACKAGE_DIR/AmiCrab.guide"
fill packaging/workbench/Help/deutsch/AmiCrab.guide "$PACKAGE_DIR/Help/deutsch/AmiCrab.guide"
fill docs/dist/AmiCrab-Install.guide "$PACKAGE_DIR/AmiCrab-Install.guide"
cp LICENSE "$PACKAGE_DIR/LICENSE"
cp THIRD-PARTY-NOTICES.md "$PACKAGE_DIR/THIRD-PARTY-NOTICES.txt"
cp build/generated/Credits.txt "$PACKAGE_DIR/Credits.txt"
cp build/generated/catalogs/deutsch/OpenClaw.catalog "$PACKAGE_DIR/Catalogs/deutsch/OpenClaw.catalog"
python3 -I -B scripts/catalog.py dump "$PACKAGE_DIR/Catalogs/deutsch/OpenClaw.catalog" >/dev/null

# Never an internal online-update test build (0.9.38): those trust only a
# disposable test key (include/openclaw/oc_update_keys.h).
for program in AmiCrab OpenClawNode OpenClawStart; do
    if LC_ALL=C grep -aq 'AmiCrab-Update-Test-Build' "$PACKAGE_DIR/$program"; then
        echo "$program is an internal update test build; it is never packaged" >&2
        exit 1
    fi
done

# The release trust key (scripts/release-key.mjs): once it is set up
# (scripts/release-sign.mjs init), AmiCrab must embed exactly it. Without one
# the package can be tested on hardware but is never signed or promoted.
RELEASE_KEY=absent
key_rc=0
node scripts/release-key.mjs check --require >/dev/null || key_rc=$?
case $key_rc in
0)  node scripts/release-key.mjs binary --file "$PACKAGE_DIR/AmiCrab" >/dev/null
    RELEASE_KEY=present ;;
3)  echo "note: no release key set up; this package is never signed or promoted (docs/RELEASE.md)" >&2 ;;
*)  exit 1 ;;
esac

# Every identity string names this version.
strings "$PACKAGE_DIR/AmiCrab" | grep -q "^\$VER: AmiCrab $VERSION ($DATE)\$"
strings "$PACKAGE_DIR/OpenClawStart" | grep -q "$VERSION"
strings "$PACKAGE_DIR/OpenClawNode" | grep -q "$VERSION"
head -n 1 "$PACKAGE_DIR/Install" | grep -Fqx "; \$VER: Install AmiCrab $VERSION ($DATE)"
LC_ALL=C grep -aFq "@\$VER: AmiCrab.guide $VERSION ($DATE)" "$PACKAGE_DIR/AmiCrab.guide"
LC_ALL=C grep -aFq "@\$VER: AmiCrab.guide $VERSION ($DATE)" "$PACKAGE_DIR/Help/deutsch/AmiCrab.guide"
head -n 1 "$PACKAGE_DIR/README.txt" | grep -Fq "AmiCrab $VERSION "
cmp build/generated/AmiCrab.info "$PACKAGE_DIR/AmiCrab.info"
# The licence texts both installers copy into the drawer (0.9.24).
cmp LICENSE "$PACKAGE_DIR/LICENSE"
cmp THIRD-PARTY-NOTICES.md "$PACKAGE_DIR/THIRD-PARTY-NOTICES.txt"
# No payload of earlier versions.
for retired in OpenClaw OpenClaw.info OpenClaw.guide OpenClaw-Install.guide Help/deutsch/OpenClaw.guide \
        Start-OpenClaw Start-OpenClawNode Stop-OpenClawNode Uninstall-OpenClaw Uninstall-AmiCrab Install-OpenClaw; do
    test ! -e "$PACKAGE_DIR/$retired"
done

(cd "$PACKAGE_DIR" && find . -type f ! -name SHA256SUMS | sed 's|^\./||' | LC_ALL=C sort |
    while IFS= read -r f; do shasum -a 256 "$f"; done >SHA256SUMS)
test "$(wc -l <"$PACKAGE_DIR/SHA256SUMS" | tr -d ' ')" = 15
printf 'PACKAGE_STAGED version=%s dir=%s release_key=%s\n' "$VERSION" "$PACKAGE_DIR" "$RELEASE_KEY"
