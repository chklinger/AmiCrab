#!/bin/sh
# Stages the source release of the current version from the committed tree:
#   build/package/AmiCrab-<version>-src/
# It holds the committed product tree exactly as `git archive` exports it
# (paths marked export-ignore in .gitattributes, the internal QA area, are
# left out; no build output, no untracked files) plus a SHA256SUMS manifest
# of every file. The same tree without SHA256SUMS is the public repository
# content. The script refuses to run while the tree has uncommitted changes,
# so the release always corresponds to a commit.
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
APP_DIR=$(dirname "$SCRIPT_DIR")
cd "$APP_DIR"
VERSION=$(sed -n 's/^#define OC_APP_VERSION "\([^"]*\)"$/\1/p' include/openclaw/oc_version.h)
test -n "$VERSION"

if [ -n "$(git status --porcelain -- .)" ]; then
    echo "the source tree has uncommitted changes; commit them first" >&2
    exit 1
fi

NAME=AmiCrab-$VERSION-src
OUT_DIR=${OUT_DIR:-$APP_DIR/build/package}
DRAWER=$OUT_DIR/$NAME
COMMIT=$(git rev-parse HEAD)

# git archive resolves HEAD:<path> relative to the repository root only when
# run there; from a subdirectory it would archive the wrong tree.
TOP=$(git rev-parse --show-toplevel)
SUBDIR=$(git rev-parse --show-prefix)
SUBDIR=${SUBDIR%/}
rm -rf "$DRAWER"
mkdir -p "$OUT_DIR"
if [ -n "$SUBDIR" ]; then TREE="HEAD:$SUBDIR"; else TREE=HEAD; fi
git -C "$TOP" archive --format=tar --prefix="$NAME/" "$TREE" | tar -x -C "$OUT_DIR"
test -f "$DRAWER/include/openclaw/oc_version.h"
test ! -e "$DRAWER/qa"
(
    cd "$DRAWER"
    find . -type f ! -name SHA256SUMS | sed 's|^\./||' | LC_ALL=C sort |
        while IFS= read -r file; do shasum -a 256 "$file"; done >SHA256SUMS
    shasum -a 256 -c SHA256SUMS >/dev/null
)
FILES=$(wc -l <"$DRAWER/SHA256SUMS" | tr -d ' ')
printf 'SOURCE_PACKAGE_OK drawer=%s commit=%s files=%s\n' "$DRAWER" "$COMMIT" "$FILES"
