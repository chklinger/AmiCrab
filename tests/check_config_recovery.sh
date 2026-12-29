#!/bin/sh
# Exercise the exact Amiga adapter with fake DOS calls, not the host filesystem.
set -eu
mkdir -p build/host
for name in path_state recover_backup; do
    grep -q "^static int ${name}(" src/oc_config_amiga.c || {
        echo "Missing adapter function: $name" >&2
        exit 1
    }
done
{
cat <<'C'
#include <string.h>
#include <assert.h>
typedef long LONG;
typedef long BPTR;
typedef const char *CONST_STRPTR;
#define ACCESS_READ 0
#define ERROR_OBJECT_NOT_FOUND 205
#define ERROR_DIR_NOT_FOUND 204
#define CONFIG_PATH_CAPACITY 512U
#define OC_UPDATE_BACKUP_SUFFIX ".bak"
static int target, backup, error, success, attempts;
static LONG IoErr(void) { return error; }
static BPTR Lock(const char *p, int mode) {
    (void)mode;
    error = strcmp(p,"prefs")==0 ? target : backup;
    return error==0;
}
static void UnLock(BPTR lock) { assert(lock); }
static int Rename(const char *a, const char *b) {
    assert(!strcmp(a,"prefs.bak") && !strcmp(b,"prefs"));
    ++attempts;
    return success;
}
C
sed -n '/^static int path_state(/,/^}/p; /^static int recover_backup(/,/^}/p' src/oc_config_amiga.c
cat <<'C'
int main(void) {
    assert(recover_backup("prefs")==1);
    target=202;
    assert(recover_backup("prefs")==-1);
    target=205; backup=204;
    assert(recover_backup("prefs")==0);
    backup=202;
    assert(recover_backup("prefs")==-1 && attempts==0);
    backup=0;
    assert(recover_backup("prefs")==-1 && attempts==1);
    success=1;
    assert(recover_backup("prefs")==1 && attempts==2);
    return 0;
}
C
} | cc -std=c89 -pedantic -Wall -Werror -x c - -o build/host/check_config_recovery
build/host/check_config_recovery
