#include <string.h>

#include <dos/dos.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include "openclaw/oc_sha256.h"
#include "openclaw/oc_update_amiga.h"

#define OC_UPDATE_AMIGA_BLOCK 8192L

int oc_update_amiga_hash(const char *path, char hex[OC_UPDATE_SHA256_HEX], unsigned long *size)
{
    static const char digits[] = "0123456789abcdef";
    oc_sha256 sha;
    unsigned char digest[OC_SHA256_DIGEST_BYTES];
    unsigned char *block;
    unsigned long total;
    BPTR file;
    LONG got;
    unsigned int i;
    int error;
    block = (unsigned char *)AllocVec((ULONG)OC_UPDATE_AMIGA_BLOCK, MEMF_ANY);
    if (block == NULL) return ERROR_NO_FREE_STORE;
    file = Open((STRPTR)path, MODE_OLDFILE);
    if (file == 0) {
        error = (int)IoErr();
        FreeVec(block);
        return error;
    }
    oc_sha256_init(&sha);
    total = 0UL;
    error = 0;
    for (;;) {
        got = Read(file, block, OC_UPDATE_AMIGA_BLOCK);
        if (got < 0L) { error = (int)IoErr(); break; }
        if (got == 0L) break;
        oc_sha256_update(&sha, block, (size_t)got);
        total += (unsigned long)got;
    }
    Close(file);
    FreeVec(block);
    if (error != 0) return error;
    oc_sha256_final(&sha, digest);
    for (i = 0U; i < OC_SHA256_DIGEST_BYTES; i++) {
        hex[i * 2U] = digits[digest[i] >> 4];
        hex[i * 2U + 1U] = digits[digest[i] & 15U];
    }
    hex[64] = '\0';
    *size = total;
    return 0;
}

static int amiga_hash(void *user, const char *path, char hex[OC_UPDATE_SHA256_HEX], unsigned long *size)
{
    (void)user;
    return oc_update_amiga_hash(path, hex, size);
}

static int amiga_exists(void *user, const char *path)
{
    BPTR lock;
    (void)user;
    lock = Lock((STRPTR)path, ACCESS_READ);
    if (lock == 0) return 0;
    UnLock(lock);
    return 1;
}

static int amiga_rename(void *user, const char *from_path, const char *to_path)
{
    (void)user;
    return Rename((STRPTR)from_path, (STRPTR)to_path) ? 0 : (int)IoErr();
}

static int amiga_remove(void *user, const char *path)
{
    (void)user;
    if (DeleteFile((STRPTR)path)) return 0;
    /* A delete-protected old backup: clear the bits once and retry. */
    if (IoErr() == ERROR_DELETE_PROTECTED && SetProtection((STRPTR)path, 0L) && DeleteFile((STRPTR)path))
        return 0;
    return (int)IoErr();
}

/* Protection bits RWED are active low (set = denied); SCRIPT is active high. */
static int amiga_protect(void *user, const char *path, oc_update_kind kind)
{
    LONG bits;
    (void)user;
    bits = 0L;
    if (kind == OC_UPDATE_KIND_SCRIPT) bits = FIBF_SCRIPT;
    else if (kind == OC_UPDATE_KIND_DATA) bits = FIBF_EXECUTE;
    return SetProtection((STRPTR)path, bits) ? 0 : (int)IoErr();
}

static int amiga_write_text(void *user, const char *path, const char *text, size_t length)
{
    BPTR file;
    LONG written;
    int error;
    (void)user;
    file = Open((STRPTR)path, MODE_NEWFILE);
    if (file == 0) return (int)IoErr();
    written = Write(file, (APTR)text, (LONG)length);
    error = written == (LONG)length ? 0 : (int)IoErr();
    if (!Close(file) && error == 0) error = (int)IoErr();
    if (error == 0 && written != (LONG)length) error = ERROR_DISK_FULL;
    return error;
}

static int amiga_read_text(void *user, const char *path, char *out, size_t cap, size_t *length)
{
    BPTR file;
    LONG got;
    int error;
    (void)user;
    file = Open((STRPTR)path, MODE_OLDFILE);
    if (file == 0) return (int)IoErr();
    got = Read(file, out, (LONG)cap);
    error = got < 0L ? (int)IoErr() : 0;
    Close(file);
    if (error != 0) return error;
    *length = (size_t)got;
    return 0;
}

void oc_update_amiga_ops(oc_update_ops *ops)
{
    ops->user = NULL;
    ops->hash = amiga_hash;
    ops->exists = amiga_exists;
    ops->rename = amiga_rename;
    ops->remove = amiga_remove;
    ops->protect = amiga_protect;
    ops->write_text = amiga_write_text;
    ops->read_text = amiga_read_text;
}
