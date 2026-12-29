#include <string.h>

#include "openclaw/oc_heap.h"

void oc_heap_init(oc_heap *heap, const oc_heap_ops *ops)
{
    if (heap == NULL) return;
    heap->ops = ops;
    heap->pool = NULL;
    heap->closed = 0;
}

/* Lock held. The pool is created on first use, never again after close. */
static unsigned long *heap_alloc_locked(oc_heap *heap, unsigned long total)
{
    const oc_heap_ops *ops = heap->ops;
    if (heap->closed) return NULL;
    if (heap->pool == NULL) heap->pool = ops->pool_create(ops->user);
    if (heap->pool == NULL) return NULL;
    return (unsigned long *)ops->pool_alloc(ops->user, heap->pool, total);
}

/* Lock held; the heap is open, so the pool still owns the block. */
static void heap_free_locked(oc_heap *heap, unsigned long *block)
{
    const oc_heap_ops *ops = heap->ops;
    ops->pool_free(ops->user, heap->pool, block, block[0] + OC_HEAP_HEADER_SIZE);
}

static int heap_total(size_t size, unsigned long *total)
{
    if (size == 0U) return 0;
    if ((unsigned long)size > (unsigned long)-1 - OC_HEAP_HEADER_SIZE) return 0;
    *total = (unsigned long)size + OC_HEAP_HEADER_SIZE;
    return 1;
}

void *oc_heap_alloc(oc_heap *heap, size_t size)
{
    const oc_heap_ops *ops;
    unsigned long total;
    unsigned long *block;
    if (heap == NULL || heap->ops == NULL || !heap_total(size, &total)) return NULL;
    ops = heap->ops;
    ops->lock(ops->user);
    block = heap_alloc_locked(heap, total);
    ops->unlock(ops->user);
    if (block == NULL) return NULL;
    /* The new block belongs to the caller: its header needs no lock. */
    block[0] = (unsigned long)size;
    return block + 1;
}

void oc_heap_free(oc_heap *heap, void *memory)
{
    const oc_heap_ops *ops;
    if (heap == NULL || heap->ops == NULL || memory == NULL) return;
    ops = heap->ops;
    ops->lock(ops->user);
    /* After close the block went with the pool: do not even read its
     * header. A pool is only ever absent before the first allocation (no
     * block can exist then) or after close. */
    if (!heap->closed && heap->pool != NULL) heap_free_locked(heap, (unsigned long *)memory - 1);
    ops->unlock(ops->user);
}

void *oc_heap_realloc(oc_heap *heap, void *memory, size_t size)
{
    const oc_heap_ops *ops;
    unsigned long total;
    unsigned long old_size;
    unsigned long *old_block;
    unsigned long *block;
    if (memory == NULL) return oc_heap_alloc(heap, size);
    if (heap == NULL || heap->ops == NULL) return NULL;
    /* As in vc.lib: for size 0 (and on failure) the old block stays valid. */
    if (!heap_total(size, &total)) return NULL;
    ops = heap->ops;
    old_block = (unsigned long *)memory - 1;
    /* One lock hold for allocate, copy and free, so that a close in
     * between cannot leave the copy reading a deleted block. */
    ops->lock(ops->user);
    block = heap_alloc_locked(heap, total);
    if (block != NULL) {
        old_size = old_block[0];
        block[0] = (unsigned long)size;
        memcpy(block + 1, memory, (size_t)(old_size < (unsigned long)size ? old_size : (unsigned long)size));
        heap_free_locked(heap, old_block);
    }
    ops->unlock(ops->user);
    return block != NULL ? block + 1 : NULL;
}

void *oc_heap_calloc(oc_heap *heap, size_t count, size_t size)
{
    void *memory;
    if (count != 0U && size > (size_t)-1 / count) return NULL;
    memory = oc_heap_alloc(heap, count * size);
    if (memory != NULL) memset(memory, 0, count * size);
    return memory;
}

void oc_heap_close(oc_heap *heap)
{
    const oc_heap_ops *ops;
    if (heap == NULL || heap->ops == NULL) return;
    ops = heap->ops;
    ops->lock(ops->user);
    if (heap->pool != NULL) ops->pool_delete(ops->user, heap->pool);
    heap->pool = NULL;
    heap->closed = 1;
    ops->unlock(ops->user);
}
