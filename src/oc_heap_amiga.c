/*
 * The program's C heap under one SignalSemaphore (F-H1).
 *
 * This object defines malloc, free, realloc and calloc. Linked in front of
 * vc.lib, it replaces stdlib/malloc.c and stdlib/calloc.c there (neither is
 * pulled in any more), so vc.lib's stdio and every task of the program use
 * this heap. Pool and sizes are those of vc.lib: LibCreatePool(MEMF_ANY,
 * 16384, 16384). The pool is deleted by the last destructor, as vc.lib does.
 *
 * Lock order: the heap semaphore is a leaf (see oc_heap.h). A caller may
 * hold any other semaphore (for example the chat's file semaphore) while it
 * allocates, because nothing that runs under the heap semaphore takes
 * another lock. Do not allocate inside Forbid()/Disable(): a blocking
 * ObtainSemaphore() would break the Forbid. No such caller exists. Out of
 * memory, LibAllocPooled() fails, the semaphore is released and NULL is
 * returned, as before.
 *
 * Built with OC_HEAP_TEST_HOOKS (tests/test_heap_amiga.c only), the lock
 * path also counts failed AttemptSemaphore() calls, the pool callbacks
 * check that the caller owns the semaphore, and the test can hold the
 * semaphore to force contention. The programs are built without it.
 */
#include <stdlib.h>
#include <string.h>

#include <exec/types.h>
#include <exec/memory.h>
#include <exec/semaphores.h>
#include <clib/alib_protos.h>
#include <proto/exec.h>

#include "openclaw/oc_heap.h"

#define HEAP_PUDDLE_SIZE 16384UL
#define HEAP_THRESH_SIZE 16384UL

static struct SignalSemaphore heap_semaphore;
static volatile int heap_semaphore_ready;

#ifdef OC_HEAP_TEST_HOOKS
static volatile unsigned long heap_test_contended;
static volatile unsigned long heap_test_foreign;

static void heap_test_check_owner(void)
{
    if (heap_semaphore.ss_Owner != FindTask(NULL)) {
        Forbid();
        heap_test_foreign++;
        Permit();
    }
}
#define HEAP_CHECK_OWNER() heap_test_check_owner()
#else
#define HEAP_CHECK_OWNER()
#endif

static void heap_lock(void *user)
{
    (void)user;
    /* The first allocation may come before any constructor has run. Set up
     * the semaphore exactly once, even if two tasks get here together.
     * Forbid() needs only SysBase, which the startup code has already set. */
    if (!heap_semaphore_ready) {
        Forbid();
        if (!heap_semaphore_ready) {
            memset(&heap_semaphore, 0, sizeof(heap_semaphore));
            InitSemaphore(&heap_semaphore);
            heap_semaphore_ready = 1;
        }
        Permit();
    }
#ifdef OC_HEAP_TEST_HOOKS
    if (!AttemptSemaphore(&heap_semaphore)) {
        Forbid();
        heap_test_contended++;
        Permit();
        ObtainSemaphore(&heap_semaphore);
    }
#else
    ObtainSemaphore(&heap_semaphore);
#endif
}

static void heap_unlock(void *user)
{
    (void)user;
    ReleaseSemaphore(&heap_semaphore);
}

static void *heap_pool_create(void *user)
{
    (void)user;
    HEAP_CHECK_OWNER();
    return LibCreatePool(MEMF_ANY, HEAP_PUDDLE_SIZE, HEAP_THRESH_SIZE);
}

static void heap_pool_delete(void *user, void *pool)
{
    (void)user;
    HEAP_CHECK_OWNER();
    LibDeletePool(pool);
}

static void *heap_pool_alloc(void *user, void *pool, unsigned long size)
{
    (void)user;
    HEAP_CHECK_OWNER();
    return LibAllocPooled(pool, (ULONG)size);
}

static void heap_pool_free(void *user, void *pool, void *memory, unsigned long size)
{
    (void)user;
    HEAP_CHECK_OWNER();
    LibFreePooled(pool, memory, (ULONG)size);
}

static const oc_heap_ops heap_ops = {
    heap_pool_create,
    heap_pool_delete,
    heap_pool_alloc,
    heap_pool_free,
    heap_lock,
    heap_unlock,
    NULL
};

static oc_heap heap = { &heap_ops, NULL, 0 };

void *malloc(size_t size)
{
    return oc_heap_alloc(&heap, size);
}

void free(void *memory)
{
    oc_heap_free(&heap, memory);
}

void *realloc(void *memory, size_t size)
{
    return oc_heap_realloc(&heap, memory, size);
}

void *calloc(size_t count, size_t size)
{
    return oc_heap_calloc(&heap, count, size);
}

/* Priority 1 runs last, after vc.lib's fopen (2) and stdio (3) destructors
 * have released their buffers, exactly where vc.lib deletes its pool. By
 * then every worker has ended. The close is final: a late straggler's
 * malloc gets NULL instead of a new pool that nobody would delete, and its
 * free does nothing. */
void _EXIT_1_oc_heap(void)
{
    oc_heap_close(&heap);
}

#ifdef OC_HEAP_TEST_HOOKS
const oc_heap_ops *oc_heap_amiga_test_ops(void)
{
    return &heap_ops;
}

void oc_heap_amiga_test_hold(void)
{
    heap_lock(NULL);
}

void oc_heap_amiga_test_release(void)
{
    heap_unlock(NULL);
}

unsigned long oc_heap_amiga_test_contended(void)
{
    unsigned long value;
    Forbid();
    value = heap_test_contended;
    Permit();
    return value;
}

unsigned long oc_heap_amiga_test_foreign(void)
{
    unsigned long value;
    Forbid();
    value = heap_test_foreign;
    Permit();
    return value;
}
#endif
