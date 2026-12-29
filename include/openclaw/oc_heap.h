#ifndef OPENCLAW_OC_HEAP_H
#define OPENCLAW_OC_HEAP_H

#include <stddef.h>

/*
 * One C heap shared by every task of a program (F-H1).
 *
 * vbcc's vc.lib malloc() keeps a single memory pool without any locking,
 * while the chat window, the chat/terminal/media workers and vc.lib's own
 * stdio (fopen, setvbuf, fclose) all allocate from it. src/oc_heap_amiga.c
 * replaces malloc/free/realloc/calloc with this heap: every pool operation
 * runs under one lock.
 *
 * The lock is a leaf: while it is held, only the pool callbacks and a
 * memcpy (realloc) run. That means no caller code, no other lock and no
 * heap call, so it cannot take part in a lock-order cycle. Pool callbacks
 * must not call back into the heap. The core takes the lock exactly once
 * per call and never nests it.
 *
 * Semantics follow vc.lib's malloc.c so that nothing changes for the
 * callers: a size header in front of each block, malloc(0) returns NULL,
 * realloc() keeps the old block when it fails, free(NULL) does nothing.
 * In addition, sizes whose header would wrap around and calloc() products
 * that overflow are refused with NULL.
 *
 * Stop and join all workers before closing: callers may still be writing
 * to freshly allocated blocks after releasing the pool lock.
 * oc_heap_close() is final: it deletes the pool with every block still in
 * it, and from then on no pool is created again. A later malloc, calloc or
 * realloc returns NULL. A later free (or realloc) of a block from before
 * the close does nothing: the block is gone, and its header is never read.
 */

typedef struct oc_heap_ops {
    /* Creates the pool on first use; NULL when out of memory. */
    void *(*pool_create)(void *user);
    void (*pool_delete)(void *user, void *pool);
    /* NULL when out of memory. */
    void *(*pool_alloc)(void *user, void *pool, unsigned long size);
    /* size is exactly the value given to pool_alloc for this block. */
    void (*pool_free)(void *user, void *pool, void *memory, unsigned long size);
    /* Guards every pool_* call and the heap's own fields. Must exclude
     * every other task. The core never nests it; an implementation may still
     * be recursive (exec's SignalSemaphore is). */
    void (*lock)(void *user);
    void (*unlock)(void *user);
    void *user;
} oc_heap_ops;

typedef struct oc_heap {
    const oc_heap_ops *ops;
    void *pool;   /* under the lock; NULL before first use and after close */
    int closed;   /* under the lock; set once by oc_heap_close() */
} oc_heap;

/* Size of the header that precedes every block. */
#define OC_HEAP_HEADER_SIZE ((unsigned long)sizeof(unsigned long))

void oc_heap_init(oc_heap *heap, const oc_heap_ops *ops);
void *oc_heap_alloc(oc_heap *heap, size_t size);
void oc_heap_free(oc_heap *heap, void *memory);
void *oc_heap_realloc(oc_heap *heap, void *memory, size_t size);
void *oc_heap_calloc(oc_heap *heap, size_t count, size_t size);
/* Deletes the pool (and with it every block still allocated); final. */
void oc_heap_close(oc_heap *heap);

#ifdef OC_HEAP_TEST_HOOKS
/*
 * Test-only instrumentation of src/oc_heap_amiga.c, compiled solely into
 * tests/test_heap_amiga.c's build. The programs are built without
 * OC_HEAP_TEST_HOOKS: these symbols do not exist there, and their lock path
 * is a plain ObtainSemaphore() with no extra calls and no delay.
 */
/* The real exec pool callbacks and semaphore, for a private oc_heap. */
const oc_heap_ops *oc_heap_amiga_test_ops(void);
/* Takes / releases the heap semaphore as the heap does (forced contention). */
void oc_heap_amiga_test_hold(void);
void oc_heap_amiga_test_release(void);
/* Lock requests whose AttemptSemaphore() failed (another task held it). */
unsigned long oc_heap_amiga_test_contended(void);
/* Pool calls made by a task that did not own the heap semaphore (must be 0). */
unsigned long oc_heap_amiga_test_foreign(void);
#endif

#endif
