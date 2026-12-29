/*
 * F-H1: the shared C heap (src/oc_heap.c) against a fake pool.
 *
 * The fake pool is, like exec's, a plain list without any locking of its
 * own, and it checks that every pool call happens with the heap lock held.
 * The threaded part lets several threads allocate, grow and free at once
 * with a deliberate yield inside the list update. Without the heap lock the
 * list or the byte counters break; with it they stay exact.
 *
 * Contention is shown, not assumed. The fake lock first tries
 * pthread_mutex_trylock() and counts each failure. For the first
 * FORCE_ROUNDS pool allocations, the holder waits (bounded by
 * FORCE_SECONDS) until another thread, after a failed try, is blocked on
 * the lock it holds. A pool-entry
 * counter records any two pool calls that overlap, which must never happen.
 *
 * "test_heap --no-lock-control" is the negative control: the same churn
 * with a lock that does nothing. The pool then sees overlapping calls (the
 * holder waits, bounded, for one). It reports them and exits 1. To keep the
 * control from damaging memory, its fake pool guards its own list with a
 * private mutex and the pool exists before the threads start; only the
 * overlap counter shows the missing exclusion.
 */
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "openclaw/oc_heap.h"

static unsigned int failures;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        printf("FAIL: %s\n", name);
        failures++;
    }
}

typedef struct fake_block {
    struct fake_block *next;
    unsigned long size;
} fake_block;

typedef struct fake_pool {
    fake_block *blocks;
    unsigned long live_blocks;
    unsigned long live_bytes;
} fake_pool;

typedef struct fake_env {
    pthread_mutex_t mutex;
    int threaded;
    pthread_t owner;
    int depth;
    int yield_inside;
    unsigned long unlocked_calls;
    unsigned long creates;
    unsigned long deletes;
    unsigned long allocs;
    unsigned long frees;
    unsigned long size_mismatches;
    unsigned long deleted_blocks;
    int fail_create;
    long fail_allocs_after;
    fake_pool *last_pool;
    /* Threaded runs: counters below are under stats, not the heap lock. */
    pthread_mutex_t stats;
    unsigned long contended;  /* failed trylocks */
    unsigned long waiting;    /* threads blocked on the heap lock now */
    int in_pool;              /* pool calls running right now */
    unsigned long overlaps;   /* pool calls entered while another ran */
    /* Under the heap lock: allocations that still wait for a contender. */
    int force_left;
    unsigned long force_met;
    unsigned long force_timeouts;
    /* Negative control: the heap lock does nothing; guard keeps the fake
     * pool's own data intact so that the run fails safely. */
    int no_lock;
    pthread_mutex_t guard;
} fake_env;

#define FORCE_ROUNDS 8
#define FORCE_SECONDS 10
#define CONTROL_ROUNDS 4

static unsigned long stats_read(fake_env *env, unsigned long *value)
{
    unsigned long result;
    pthread_mutex_lock(&env->stats);
    result = *value;
    pthread_mutex_unlock(&env->stats);
    return result;
}

/* Waits, bounded, until *value is no longer start; 1 when it did. */
static int stats_wait_past(fake_env *env, unsigned long *value, unsigned long start)
{
    time_t begin = time(NULL);
    while (stats_read(env, value) == start) {
        if (time(NULL) - begin > FORCE_SECONDS) return 0;
        sched_yield();
    }
    return 1;
}

static int held(fake_env *env)
{
    if (env->no_lock) return 1;
    if (env->depth <= 0) return 0;
    return !env->threaded || pthread_equal(env->owner, pthread_self());
}

static void fake_lock(void *user)
{
    fake_env *env = (fake_env *)user;
    if (env->no_lock) return;
    /* The heap never nests its lock; depth > 1 would be a bug. */
    if (env->threaded) {
        if (pthread_mutex_trylock(&env->mutex) != 0) {
            pthread_mutex_lock(&env->stats);
            env->contended++;
            env->waiting++;
            pthread_mutex_unlock(&env->stats);
            pthread_mutex_lock(&env->mutex);
            pthread_mutex_lock(&env->stats);
            env->waiting--;
            pthread_mutex_unlock(&env->stats);
        }
        env->owner = pthread_self();
    }
    env->depth++;
    if (env->depth != 1) env->unlocked_calls++;
}

static void fake_unlock(void *user)
{
    fake_env *env = (fake_env *)user;
    if (env->no_lock) return;
    if (!held(env)) {
        env->unlocked_calls++;
        return;
    }
    env->depth--;
    if (env->threaded && env->depth == 0) pthread_mutex_unlock(&env->mutex);
}

/* Every pool callback runs between pool_enter and pool_leave. */
static void pool_enter(fake_env *env)
{
    if (!env->threaded) return;
    pthread_mutex_lock(&env->stats);
    env->in_pool++;
    if (env->in_pool > 1) env->overlaps++;
    pthread_mutex_unlock(&env->stats);
    if (env->no_lock) pthread_mutex_lock(&env->guard);
}

static void pool_leave(fake_env *env)
{
    if (!env->threaded) return;
    if (env->no_lock) pthread_mutex_unlock(&env->guard);
    pthread_mutex_lock(&env->stats);
    env->in_pool--;
    pthread_mutex_unlock(&env->stats);
}

/* At the start of an allocation, outside pool_enter: make the collision the
 * run is about happen within a bound, not by chance. */
static void force_collision(fake_env *env)
{
    int force;
    int met;
    if (!env->threaded) return;
    /* In the control the force_* fields have no heap lock: guard them. */
    if (env->no_lock) pthread_mutex_lock(&env->guard);
    force = env->force_left > 0;
    if (force) env->force_left--;
    if (env->no_lock) pthread_mutex_unlock(&env->guard);
    if (!force) return;
    if (env->no_lock) {
        /* No exclusion: stay inside the pool until another call enters. */
        unsigned long start;
        pthread_mutex_lock(&env->stats);
        start = env->overlaps;
        env->in_pool++;
        if (env->in_pool > 1) env->overlaps++;
        pthread_mutex_unlock(&env->stats);
        met = stats_wait_past(env, &env->overlaps, start);
        pthread_mutex_lock(&env->stats);
        env->in_pool--;
        pthread_mutex_unlock(&env->stats);
    } else {
        /* Heap lock held: wait until another thread, its trylock failed,
         * is blocked on this very lock. */
        met = stats_wait_past(env, &env->waiting, 0UL);
    }
    if (env->no_lock) pthread_mutex_lock(&env->guard);
    if (met) env->force_met++;
    else env->force_timeouts++;
    if (env->no_lock) pthread_mutex_unlock(&env->guard);
}

static void *fake_create(void *user)
{
    fake_env *env = (fake_env *)user;
    fake_pool *pool;
    if (!held(env)) env->unlocked_calls++;
    if (env->fail_create) return NULL;
    pool_enter(env);
    pool = (fake_pool *)calloc(1U, sizeof(*pool));
    if (pool != NULL) env->creates++;
    env->last_pool = pool;
    pool_leave(env);
    return pool;
}

static void fake_delete(void *user, void *memory)
{
    fake_env *env = (fake_env *)user;
    fake_pool *pool = (fake_pool *)memory;
    fake_block *block;
    if (!held(env)) env->unlocked_calls++;
    pool_enter(env);
    while (pool->blocks != NULL) {
        block = pool->blocks;
        pool->blocks = block->next;
        free(block);
        env->deleted_blocks++;
    }
    free(pool);
    env->deletes++;
    if (env->last_pool == pool) env->last_pool = NULL;
    pool_leave(env);
}

static void *fake_alloc(void *user, void *memory, unsigned long size)
{
    fake_env *env = (fake_env *)user;
    fake_pool *pool = (fake_pool *)memory;
    fake_block *block;
    fake_block *head;
    if (!held(env)) env->unlocked_calls++;
    force_collision(env);
    pool_enter(env);
    if (env->fail_allocs_after == 0L) {
        pool_leave(env);
        return NULL;
    }
    if (env->fail_allocs_after > 0L) env->fail_allocs_after--;
    block = (fake_block *)malloc(sizeof(*block) + size);
    if (block == NULL) {
        pool_leave(env);
        return NULL;
    }
    block->size = size;
    /* Unprotected read-modify-write, as in exec's pool lists. */
    head = pool->blocks;
    if (env->yield_inside) sched_yield();
    block->next = head;
    pool->blocks = block;
    pool->live_blocks++;
    pool->live_bytes += size;
    env->allocs++;
    pool_leave(env);
    return block + 1;
}

static void fake_free(void *user, void *memory, void *pointer, unsigned long size)
{
    fake_env *env = (fake_env *)user;
    fake_pool *pool = (fake_pool *)memory;
    fake_block *block = (fake_block *)pointer - 1;
    fake_block **link;
    if (!held(env)) env->unlocked_calls++;
    pool_enter(env);
    if (block->size != size) env->size_mismatches++;
    for (link = &pool->blocks; *link != NULL; link = &(*link)->next) {
        if (*link == block) {
            if (env->yield_inside) sched_yield();
            *link = block->next;
            break;
        }
    }
    pool->live_blocks--;
    pool->live_bytes -= block->size;
    free(block);
    env->frees++;
    pool_leave(env);
}

static void env_destroy(fake_env *env)
{
    pthread_mutex_destroy(&env->mutex);
    pthread_mutex_destroy(&env->stats);
    pthread_mutex_destroy(&env->guard);
}

static void env_init(fake_env *env, oc_heap_ops *ops, oc_heap *heap)
{
    memset(env, 0, sizeof(*env));
    pthread_mutex_init(&env->mutex, NULL);
    pthread_mutex_init(&env->stats, NULL);
    pthread_mutex_init(&env->guard, NULL);
    env->fail_allocs_after = -1L;
    ops->pool_create = fake_create;
    ops->pool_delete = fake_delete;
    ops->pool_alloc = fake_alloc;
    ops->pool_free = fake_free;
    ops->lock = fake_lock;
    ops->unlock = fake_unlock;
    ops->user = env;
    oc_heap_init(heap, ops);
}

static void test_basic(void)
{
    fake_env env;
    oc_heap_ops ops;
    oc_heap heap;
    unsigned char *a;
    unsigned char *b;
    env_init(&env, &ops, &heap);

    expect_true(oc_heap_alloc(&heap, 0U) == NULL, "malloc(0) returns NULL like vc.lib");
    expect_true(env.creates == 0UL, "malloc(0) creates no pool");
    a = (unsigned char *)oc_heap_alloc(&heap, 100U);
    expect_true(a != NULL && env.creates == 1UL, "first allocation creates the pool");
    memset(a, 0x5a, 100U);
    b = (unsigned char *)oc_heap_alloc(&heap, 7U);
    expect_true(b != NULL && env.creates == 1UL, "later allocations reuse the pool");
    expect_true(((unsigned long *)a)[-1] == 100UL, "header keeps the requested size");
    expect_true(env.last_pool->live_bytes == 100UL + 7UL + 2UL * OC_HEAP_HEADER_SIZE,
        "pool gets size plus header");
    oc_heap_free(&heap, a);
    oc_heap_free(&heap, b);
    oc_heap_free(&heap, NULL);
    expect_true(env.frees == 2UL && env.size_mismatches == 0UL, "free returns the exact pool size");
    expect_true(env.last_pool->live_blocks == 0UL, "all blocks back in the pool");
    expect_true(env.depth == 0 && env.unlocked_calls == 0UL, "every pool call ran under the lock");
    oc_heap_close(&heap);
    expect_true(env.deletes == 1UL, "close deletes the pool");
}

static void test_overflow(void)
{
    fake_env env;
    oc_heap_ops ops;
    oc_heap heap;
    void *p;
    env_init(&env, &ops, &heap);

    expect_true(oc_heap_alloc(&heap, (size_t)-1) == NULL, "SIZE_MAX is refused");
    expect_true(oc_heap_alloc(&heap, (size_t)((unsigned long)-1 - OC_HEAP_HEADER_SIZE + 1UL)) == NULL,
        "size whose header wraps is refused");
    expect_true(env.allocs == 0UL, "no wrapped request reaches the pool");
    expect_true(oc_heap_calloc(&heap, (size_t)-1 / 2U + 1U, 2U) == NULL, "calloc overflow is refused");
    expect_true(oc_heap_calloc(&heap, 0U, 16U) == NULL, "calloc of nothing returns NULL like malloc(0)");
    p = oc_heap_calloc(&heap, 8U, 4U);
    expect_true(p != NULL, "calloc allocates");
    if (p != NULL) {
        static const unsigned char zero[32];
        expect_true(memcmp(p, zero, sizeof(zero)) == 0, "calloc clears");
    }
    oc_heap_free(&heap, p);
    expect_true(env.depth == 0 && env.unlocked_calls == 0UL, "overflow paths keep the lock balanced");
    oc_heap_close(&heap);
}

static void test_realloc(void)
{
    fake_env env;
    oc_heap_ops ops;
    oc_heap heap;
    char *p;
    char *q;
    env_init(&env, &ops, &heap);

    p = (char *)oc_heap_realloc(&heap, NULL, 6U);
    expect_true(p != NULL, "realloc(NULL) allocates");
    memcpy(p, "hello", 6U);
    q = (char *)oc_heap_realloc(&heap, p, 64U);
    expect_true(q != NULL && strcmp(q, "hello") == 0, "growing keeps the contents");
    expect_true(env.last_pool->live_blocks == 1UL, "growing frees the old block");
    p = (char *)oc_heap_realloc(&heap, q, 3U);
    expect_true(p != NULL && memcmp(p, "hel", 3U) == 0, "shrinking keeps the prefix");

    env.fail_allocs_after = 0L;
    q = (char *)oc_heap_realloc(&heap, p, 4096U);
    expect_true(q == NULL, "realloc reports low memory");
    expect_true(memcmp(p, "hel", 3U) == 0 && env.last_pool->live_blocks == 1UL,
        "failed realloc keeps the old block");
    env.fail_allocs_after = -1L;
    expect_true(oc_heap_realloc(&heap, p, 0U) == NULL && env.last_pool->live_blocks == 1UL,
        "realloc(p, 0) keeps p like vc.lib");
    oc_heap_free(&heap, p);
    expect_true(env.depth == 0 && env.unlocked_calls == 0UL, "realloc keeps the lock balanced");
    oc_heap_close(&heap);
}

static void test_low_memory(void)
{
    fake_env env;
    oc_heap_ops ops;
    oc_heap heap;
    void *p;
    env_init(&env, &ops, &heap);

    env.fail_create = 1;
    expect_true(oc_heap_alloc(&heap, 10U) == NULL, "no pool: malloc returns NULL");
    expect_true(env.depth == 0, "lock released after a failed pool creation");
    env.fail_create = 0;
    p = oc_heap_alloc(&heap, 10U);
    expect_true(p != NULL && env.creates == 1UL, "pool creation is retried later");
    env.fail_allocs_after = 0L;
    expect_true(oc_heap_alloc(&heap, 10U) == NULL, "full pool: malloc returns NULL");
    expect_true(oc_heap_calloc(&heap, 2U, 5U) == NULL, "full pool: calloc returns NULL");
    expect_true(env.depth == 0 && env.unlocked_calls == 0UL, "lock released after failed allocations");
    env.fail_allocs_after = -1L;
    oc_heap_free(&heap, p);
    expect_true(env.last_pool->live_blocks == 0UL, "nothing leaks across failures");
    oc_heap_close(&heap);
}

static void test_close(void)
{
    fake_env env;
    oc_heap_ops ops;
    oc_heap heap;
    void *kept;
    void *dropped;
    env_init(&env, &ops, &heap);

    kept = oc_heap_alloc(&heap, 32U);
    dropped = oc_heap_alloc(&heap, 32U);
    (void)oc_heap_alloc(&heap, 32U);
    oc_heap_free(&heap, dropped);
    oc_heap_close(&heap);
    expect_true(env.deletes == 1UL && env.deleted_blocks == 2UL, "close releases blocks still allocated");
    expect_true(heap.pool == NULL && heap.closed, "close forgets the pool and stays closed");
    /* kept went with the pool (freed memory under ASan): a late free or
     * realloc must neither read its header nor reach the pool. */
    env.frees = 0UL;
    env.allocs = 0UL;
    oc_heap_free(&heap, kept);
    expect_true(env.frees == 0UL, "late free of a non-NULL block after close does nothing");
    expect_true(oc_heap_realloc(&heap, kept, 64U) == NULL, "realloc of an old block after close returns NULL");
    expect_true(oc_heap_alloc(&heap, 16U) == NULL, "malloc after close returns NULL");
    expect_true(oc_heap_calloc(&heap, 2U, 8U) == NULL, "calloc after close returns NULL");
    expect_true(oc_heap_realloc(&heap, NULL, 16U) == NULL, "realloc(NULL) after close returns NULL");
    expect_true(env.creates == 1UL && heap.pool == NULL, "no pool is created again after close");
    expect_true(env.allocs == 0UL && env.frees == 0UL, "nothing reaches the pool after close");
    oc_heap_free(&heap, NULL);
    oc_heap_close(&heap);
    expect_true(env.deletes == 1UL && env.frees == 0UL, "second close does nothing");
    expect_true(env.depth == 0 && env.unlocked_calls == 0UL, "close runs under the lock");

    env_destroy(&env);

    /* Closing a heap that never allocated is final as well. */
    env_init(&env, &ops, &heap);
    oc_heap_close(&heap);
    expect_true(oc_heap_alloc(&heap, 8U) == NULL && env.creates == 0UL && env.deletes == 0UL,
        "close before first use: no pool, ever");
    env_destroy(&env);
}

/* --- several tasks at once ----------------------------------------------- */

#define STRESS_THREADS 6
#define STRESS_ROUNDS 4000
#define STRESS_SLOTS 16

typedef struct stress_arg {
    oc_heap *heap;
    unsigned int seed;
    unsigned long corrupt;
} stress_arg;

static unsigned int next_random(unsigned int *seed)
{
    *seed = *seed * 1103515245U + 12345U;
    return (*seed >> 16) & 0x7fffU;
}

static void *stress_thread(void *user)
{
    stress_arg *arg = (stress_arg *)user;
    unsigned char *slots[STRESS_SLOTS];
    size_t sizes[STRESS_SLOTS];
    unsigned char tag = (unsigned char)(arg->seed & 0xffU);
    int round;
    int i;
    memset(slots, 0, sizeof(slots));
    memset(sizes, 0, sizeof(sizes));
    for (round = 0; round < STRESS_ROUNDS; round++) {
        i = (int)(next_random(&arg->seed) % STRESS_SLOTS);
        if (slots[i] != NULL) {
            size_t k;
            for (k = 0; k < sizes[i]; k++)
                if (slots[i][k] != tag) arg->corrupt++;
            if (next_random(&arg->seed) & 1U) {
                size_t grown = sizes[i] + 1U + next_random(&arg->seed) % 200U;
                unsigned char *q = (unsigned char *)oc_heap_realloc(arg->heap, slots[i], grown);
                if (q != NULL) {
                    memset(q + sizes[i], tag, grown - sizes[i]);
                    slots[i] = q;
                    sizes[i] = grown;
                }
                continue;
            }
            oc_heap_free(arg->heap, slots[i]);
            slots[i] = NULL;
            continue;
        }
        sizes[i] = 1U + next_random(&arg->seed) % 300U;
        slots[i] = (unsigned char *)(round & 1 ? oc_heap_calloc(arg->heap, 1U, sizes[i]) :
            oc_heap_alloc(arg->heap, sizes[i]));
        if (slots[i] != NULL) memset(slots[i], tag, sizes[i]);
    }
    for (i = 0; i < STRESS_SLOTS; i++) oc_heap_free(arg->heap, slots[i]);
    return NULL;
}

static void test_threads(void)
{
    fake_env env;
    oc_heap_ops ops;
    oc_heap heap;
    pthread_t threads[STRESS_THREADS];
    stress_arg args[STRESS_THREADS];
    unsigned long corrupt = 0UL;
    int started = 0;
    int i;
    env_init(&env, &ops, &heap);
    env.threaded = 1;
    env.yield_inside = 1;
    env.force_left = FORCE_ROUNDS;

    for (i = 0; i < STRESS_THREADS; i++) {
        args[i].heap = &heap;
        args[i].seed = 0x1234U + (unsigned int)i * 77U;
        args[i].corrupt = 0UL;
        if (pthread_create(&threads[i], NULL, stress_thread, &args[i]) == 0) started++;
        else break;
    }
    for (i = 0; i < started; i++) {
        pthread_join(threads[i], NULL);
        corrupt += args[i].corrupt;
    }
    expect_true(started == STRESS_THREADS, "stress threads start");
    expect_true(env.creates == 1UL, "concurrent first use creates one pool");
    expect_true(env.unlocked_calls == 0UL, "no pool call without the lock under contention");
    expect_true(env.size_mismatches == 0UL, "headers stay intact under contention");
    expect_true(corrupt == 0UL, "no block is overwritten by another thread");
    expect_true(env.last_pool != NULL && env.last_pool->blocks == NULL &&
        env.last_pool->live_blocks == 0UL && env.last_pool->live_bytes == 0UL,
        "pool list and counters exact after contention");
    expect_true(env.allocs == env.frees && env.allocs > 0UL, "every allocation freed once");
    expect_true(env.force_met == FORCE_ROUNDS && env.force_timeouts == 0UL,
        "every forced round saw another thread blocked on the held lock");
    expect_true(env.contended >= FORCE_ROUNDS, "contention actually happened");
    expect_true(env.overlaps == 0UL, "no two pool calls ever overlapped");
    printf("heap: %lu lock collisions (%lu forced), 0 overlapping pool calls\n",
        env.contended, env.force_met);
    oc_heap_close(&heap);
    env_destroy(&env);
}

/* Negative control: the same churn without exclusion must be caught. */
static int run_no_lock_control(void)
{
    fake_env env;
    oc_heap_ops ops;
    oc_heap heap;
    pthread_t threads[STRESS_THREADS];
    stress_arg args[STRESS_THREADS];
    int started = 0;
    int i;
    env_init(&env, &ops, &heap);
    env.no_lock = 1;
    /* Create the pool before the threads, so that the unprotected heap
     * fields are only read while they run. */
    oc_heap_free(&heap, oc_heap_alloc(&heap, 1U));
    env.threaded = 1;
    env.yield_inside = 1;
    env.force_left = CONTROL_ROUNDS;
    for (i = 0; i < STRESS_THREADS; i++) {
        args[i].heap = &heap;
        args[i].seed = 0x1234U + (unsigned int)i * 77U;
        args[i].corrupt = 0UL;
        if (pthread_create(&threads[i], NULL, stress_thread, &args[i]) == 0) started++;
        else break;
    }
    for (i = 0; i < started; i++) pthread_join(threads[i], NULL);
    env.threaded = 0;
    oc_heap_close(&heap);
    env_destroy(&env);
    printf("no-lock control: %d threads, %lu overlapping pool calls, %lu of %d forced overlaps met\n",
        started, env.overlaps, env.force_met, CONTROL_ROUNDS);
    if (started == STRESS_THREADS && env.overlaps > 0UL) {
        printf("no-lock control: FAILED as expected (pool calls ran concurrently)\n");
        return 1;
    }
    printf("no-lock control: missing exclusion NOT detected\n");
    return 2;
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--no-lock-control") == 0) return run_no_lock_control();
    test_basic();
    test_overflow();
    test_realloc();
    test_low_memory();
    test_close();
    test_threads();
    if (failures != 0U) {
        printf("%u heap check(s) failed\n", failures);
        return 1;
    }
    printf("heap: all checks passed\n");
    return 0;
}
