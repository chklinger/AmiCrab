#include <string.h>

#include <dos/dos.h>
#include <dos/var.h>

#include <proto/dos.h>

#include "openclaw/oc_roster_fill.h"
#include "openclaw/oc_roster_fill_amiga.h"

/* The store's global variable (ENV:, and ENVARC: on every save). */
#define ROSTER_VAR "OpenClaw/AmiCrabRoster.prefs"
#define ROSTER_ENVARC_FILE "ENVARC:OpenClaw/AmiCrabRoster.prefs"

/* Only the window's task uses these: no stack for them. */
static oc_roster_fill_store store;
static char text[OC_ROSTER_FILL_STORE_TEXT_CAPACITY];

static void load_store(void)
{
    LONG length;
    length = GetVar((CONST_STRPTR)ROSTER_VAR, (STRPTR)text, (LONG)sizeof(text),
        (LONG)(GVF_GLOBAL_ONLY | GVF_BINARY_VAR | GVF_DONT_NULL_TERM));
    if (length < 0L) {
        /* ENV: may not have been filled from ENVARC: (a fresh RAM disk). */
        BPTR file;
        file = Open((CONST_STRPTR)ROSTER_ENVARC_FILE, MODE_OLDFILE);
        length = -1L;
        if (file != (BPTR)0) {
            length = Read(file, (APTR)text, (LONG)sizeof(text));
            Close(file);
        }
    }
    if (length > (LONG)sizeof(text)) length = (LONG)sizeof(text);
    if (length <= 0L) {
        oc_roster_fill_store_init(&store);
        return;
    }
    (void)oc_roster_fill_store_parse(&store, text, (size_t)length);
}

static void make_drawer(const char *path)
{
    BPTR lock;
    lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (lock == (BPTR)0) lock = CreateDir((CONST_STRPTR)path);
    if (lock != (BPTR)0) UnLock(lock);
}

unsigned int oc_roster_fill_amiga_get(const char *gateway)
{
    if (gateway == NULL || gateway[0] == '\0') return 1U;
    load_store();
    return oc_roster_fill_store_get(&store, gateway);
}

int oc_roster_fill_amiga_put(const char *gateway, unsigned int pages)
{
    size_t length;
    load_store();
    if (oc_roster_fill_store_get(&store, gateway) == pages &&
        store.count != 0U && strcmp(store.gateway[0], gateway) == 0)
        return 1;
    if (!oc_roster_fill_store_put(&store, gateway, pages)) return 0;
    length = oc_roster_fill_store_format(&store, text, sizeof(text));
    if (length == 0U) return 0;
    make_drawer("ENV:OpenClaw");
    make_drawer("ENVARC:OpenClaw");
    return SetVar((CONST_STRPTR)ROSTER_VAR, (CONST_STRPTR)text, (LONG)length,
        (LONG)(GVF_GLOBAL_ONLY | GVF_BINARY_VAR | GVF_DONT_NULL_TERM | GVF_SAVE_VAR)) != FALSE;
}
