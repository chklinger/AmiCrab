#!/bin/sh
# #117: regenerates tests/cred117_fixtures.h with the AmiCrab 1.0.20 code
# itself (tag forgejo-amiga-v1.0.20), so the format-1 fixtures are real
# 1.0.20 files. Synthetic data only. Scratch goes to $TMPDIR.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/cred117.XXXXXX")
trap 'rm -rf "$work"' EXIT
git -C "$here" archive forgejo-amiga-v1.0.20 src include | tar -x -C "$work"
cc -std=c89 -pedantic -Wall -Wextra -D_POSIX_C_SOURCE=200112L -I"$work/include" \
    "$here/tests/gen_cred117_fixtures.c" \
    "$work/src/oc_credstore.c" "$work/src/oc_sha256.c" "$work/src/oc_config.c" \
    "$work/src/oc_device_name.c" "$work/src/oc_screen_mode.c" "$work/src/oc_shot.c" \
    "$work/src/oc_tls.c" "$work/src/oc_text.c" "$work/src/oc_text_builtin.c" -o "$work/gen"
"$work/gen" "$work" > "$here/tests/cred117_fixtures.h"
