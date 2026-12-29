#include <string.h>

#include <dos/dos.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <exec/semaphores.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include "openclaw/oc_token_store_amiga.h"

#define FFS_NAME_MAX 30U
#define LOCK_WAIT_STEP 5UL

extern struct ExecBase *SysBase;

typedef struct token_semaphore {
    struct SignalSemaphore semaphore;
    char name[sizeof(OC_TOKEN_STORE_SEMAPHORE)];
} token_semaphore;

/* Found or added once per program; the system list keeps it. */
static struct SignalSemaphore *shared_lock;

/*
 * exec.library autodoc (NDK 3.2): AddSemaphore initialises the semaphore
 * and adds it to the public list (it does not work before V36; AmiCrab
 * needs AmigaOS 3.x, older Exec fails closed here). FindSemaphore does
 * not arbitrate: Forbid around it. The memory is allocated before Forbid
 * (AllocMem may break a Forbid) and freed after Permit when another
 * program published its semaphore first; finding and adding happen in one
 * Forbid, so two programs never publish two semaphores of that name. Only
 * the documented calls touch the list. Never removed (another program may
 * be about to obtain it), so the pointer stays valid outside Forbid.
 */
static struct SignalSemaphore *find_lock(void)
{
    struct SignalSemaphore *found;
    token_semaphore *spare;
    if (shared_lock != NULL) return shared_lock;
    if (SysBase->LibNode.lib_Version < 36) return NULL;
    spare = (token_semaphore *)AllocMem((ULONG)sizeof(*spare), MEMF_PUBLIC | MEMF_CLEAR);
    if (spare != NULL) {
        strcpy(spare->name, OC_TOKEN_STORE_SEMAPHORE);
        spare->semaphore.ss_Link.ln_Name = spare->name;
        spare->semaphore.ss_Link.ln_Pri = 0;
    }
    Forbid();
    found = FindSemaphore((STRPTR)OC_TOKEN_STORE_SEMAPHORE);
    if (found == NULL && spare != NULL) {
        AddSemaphore(&spare->semaphore);
        found = &spare->semaphore;
        spare = NULL;
    }
    Permit();
    if (spare != NULL) FreeMem(spare, (ULONG)sizeof(*spare));
    /* Only this program's tasks write it; the value is the same for all. */
    shared_lock = found;
    return found;
}

/* user: the wait in ticks (see oc_token_store_amiga_ops). */
static int amiga_lock(void *user)
{
    struct SignalSemaphore *lock;
    unsigned long limit;
    unsigned long waited;
    limit = (unsigned long)user;
    lock = find_lock();
    if (lock == NULL) return 0;
    for (waited = 0UL;; waited += LOCK_WAIT_STEP) {
        if (AttemptSemaphore(lock)) return 1;
        if (waited >= limit) return 0;
        Delay((LONG)LOCK_WAIT_STEP);
    }
}

static void amiga_unlock(void *user)
{
    (void)user;
    if (shared_lock != NULL) ReleaseSemaphore(shared_lock);
}

static int not_there(LONG error)
{
    return error == ERROR_OBJECT_NOT_FOUND || error == ERROR_DIR_NOT_FOUND;
}

/* 1, 0, or -1 when it cannot be told (in use, device error, ...). */
static int amiga_exists(void *user, const char *path)
{
    BPTR lock;
    (void)user;
    lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (lock == (BPTR)0) return not_there(IoErr()) ? 0 : -1;
    UnLock(lock);
    return 1;
}

static int amiga_read(void *user, const char *path, char *data, size_t capacity, size_t *length)
{
    BPTR file;
    LONG got;
    LONG extra;
    char probe;
    (void)user;
    *length = 0U;
    if (capacity < 2U) return -1;
    file = Open((CONST_STRPTR)path, MODE_OLDFILE);
    /* Only a missing file is "none"; in use or unreadable fails closed. */
    if (file == (BPTR)0) return not_there(IoErr()) ? 0 : -1;
    got = Read(file, (APTR)data, (LONG)(capacity - 1U));
    extra = got >= 0 && (size_t)got == capacity - 1U ? Read(file, (APTR)&probe, 1L) : 0L;
    Close(file);
    if (got < 0 || extra != 0L) {
        memset(data, 0, capacity);
        return -1;
    }
    data[got] = '\0';
    *length = (size_t)got;
    return 1;
}

static int amiga_write(void *user, const char *path, const char *data, size_t length)
{
    BPTR file;
    LONG put;
    int ok;
    (void)user;
    file = Open((CONST_STRPTR)path, MODE_NEWFILE);
    if (file == (BPTR)0) return 0;
    put = Write(file, (APTR)data, (LONG)length);
    ok = put >= 0 && (size_t)put == length;
    /* Close flushes; it reports a failed write on 2.0+. */
    if (!Close(file)) ok = 0;
    return ok;
}

static int amiga_rename(void *user, const char *from, const char *to)
{
    (void)user;
    return Rename((CONST_STRPTR)from, (CONST_STRPTR)to) != 0;
}

/* Gone afterwards: deleted, or it was not there. */
static int amiga_remove(void *user, const char *path)
{
    (void)user;
    if (DeleteFile((CONST_STRPTR)path)) return 1;
    return not_there(IoErr());
}

void oc_token_store_amiga_ops(oc_token_store_ops *ops, unsigned long wait_ticks)
{
    memset(ops, 0, sizeof(*ops));
    ops->user = (void *)wait_ticks;
    ops->lock = amiga_lock;
    ops->unlock = amiga_unlock;
    ops->exists = amiga_exists;
    ops->read = amiga_read;
    ops->write = amiga_write;
    ops->rename = amiga_rename;
    ops->remove = amiga_remove;
    ops->name_max = FFS_NAME_MAX;
}
