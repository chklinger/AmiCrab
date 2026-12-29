#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <exec/types.h>
#include <exec/tasks.h>
#include <dos/dosextens.h>
#include <dos/dostags.h>
#include <proto/exec.h>
#include <proto/dos.h>

#include "openclaw/oc_heap.h"

/*
 * Native proof for F-H1: malloc/free/realloc/calloc come from
 * src/oc_heap_amiga.c (one pool under a SignalSemaphore), built here with
 * OC_HEAP_TEST_HOOKS (see oc_heap.h; the programs are built without it).
 *
 * - Forced contention (deterministic): the main task holds the heap
 *   semaphore and starts a process that calls malloc(). The test waits,
 *   bounded, until that process's AttemptSemaphore() has failed. It then
 *   checks that the malloc has not returned while the semaphore is held,
 *   releases the semaphore and waits, bounded, for the malloc to finish.
 *   This repeats CONTENTION_ROUNDS times.
 * - Churn: the main task and two processes at the same priority allocate,
 *   grow and free at the same time. Every block carries its owner's
 *   pattern, which must survive. How often they collide depends on the
 *   scheduler, so it is reported, not required.
 * - Every pool call in all of the above must come from the semaphore's
 *   owner (oc_heap_amiga_test_foreign() == 0).
 * - Close, on a private heap with the real exec pool and semaphore: no new
 *   pool after close, and a late free/realloc of an old block touches
 *   nothing.
 * The stdio part only runs in the main task (the chat serialises stdio with
 * its own file semaphore; that is not the heap's job).
 */

#define CHILDREN 2
#define ROUNDS 3000
#define SLOTS 12
#define CONTENTION_ROUNDS 4
/* Upper bound per wait, in ticks (50 per second): 10 s. */
#define WAIT_TICKS 500

static int failures = 0;
static struct Task *parent_task = NULL;
static volatile int children_done = 0;
static volatile unsigned long child_corrupt = 0UL;
static volatile unsigned long child_rounds = 0UL;
static volatile int child_index = 0;
static volatile int contender_returned = 0;
static volatile int contender_got_block = 0;
static volatile int contender_done = 0;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        printf("FAIL: %s\n", name);
        failures++;
    }
}

static unsigned long next_random(unsigned long *seed)
{
    *seed = *seed * 1103515245UL + 12345UL;
    return (*seed >> 16) & 0x7fffUL;
}

static unsigned long churn(unsigned char tag, unsigned long seed)
{
    unsigned char *slots[SLOTS];
    size_t sizes[SLOTS];
    unsigned long corrupt = 0UL;
    int round;
    int i;
    memset(slots, 0, sizeof(slots));
    memset(sizes, 0, sizeof(sizes));
    for (round = 0; round < ROUNDS; round++) {
        i = (int)(next_random(&seed) % SLOTS);
        if (slots[i] != NULL) {
            size_t k;
            for (k = 0; k < sizes[i]; k++)
                if (slots[i][k] != tag) corrupt++;
            if (next_random(&seed) & 1UL) {
                size_t grown = sizes[i] + 1U + (size_t)(next_random(&seed) % 200UL);
                unsigned char *q = (unsigned char *)realloc(slots[i], grown);
                if (q != NULL) {
                    memset(q + sizes[i], tag, grown - sizes[i]);
                    slots[i] = q;
                    sizes[i] = grown;
                }
            } else {
                free(slots[i]);
                slots[i] = NULL;
            }
            continue;
        }
        sizes[i] = 1U + (size_t)(next_random(&seed) % 300UL);
        slots[i] = (unsigned char *)(round & 1 ? calloc(1U, sizes[i]) : malloc(sizes[i]));
        if (slots[i] != NULL) memset(slots[i], tag, sizes[i]);
    }
    for (i = 0; i < SLOTS; i++) free(slots[i]);
    return corrupt;
}

static void child_entry(void)
{
    int index;
    unsigned long corrupt;
    Forbid();
    index = child_index++;
    Permit();
    corrupt = churn((unsigned char)(0x40 + index), 0x9e37UL * (unsigned long)(index + 1));
    /* Under Forbid until this process is gone, so the parent cannot end first. */
    Forbid();
    child_corrupt += corrupt;
    child_rounds += ROUNDS;
    children_done++;
    Signal(parent_task, SIGBREAKF_CTRL_F);
}

static void contender_entry(void)
{
    void *memory;
    memory = malloc(64U);
    Forbid();
    contender_returned = 1;
    contender_got_block = memory != NULL;
    Permit();
    free(memory);
    /* Under Forbid until this process is gone, so the parent cannot end first. */
    Forbid();
    contender_done = 1;
    Signal(parent_task, SIGBREAKF_CTRL_E);
}

static int read_flag(volatile int *flag)
{
    int value;
    Forbid();
    value = *flag;
    Permit();
    return value;
}

static void test_forced_contention(void)
{
    struct TagItem tags[4];
    int round;
    int met = 0;
    int waited = 0;
    int finished = 0;
    int got = 0;
    parent_task = FindTask(NULL);
    tags[0].ti_Tag = NP_Entry;
    tags[0].ti_Data = (ULONG)contender_entry;
    tags[1].ti_Tag = NP_StackSize;
    tags[1].ti_Data = 8192UL;
    tags[2].ti_Tag = NP_Name;
    tags[2].ti_Data = (ULONG)"oc_heap_test contender";
    tags[3].ti_Tag = TAG_DONE;
    tags[3].ti_Data = 0UL;
    for (round = 0; round < CONTENTION_ROUNDS; round++) {
        unsigned long before;
        int ticks;
        int started;
        contender_returned = 0;
        contender_got_block = 0;
        contender_done = 0;
        SetSignal(0UL, SIGBREAKF_CTRL_E);
        /* No heap call (and no printf) while this task holds the semaphore. */
        oc_heap_amiga_test_hold();
        before = oc_heap_amiga_test_contended();
        started = CreateNewProc(tags) != NULL;
        for (ticks = 0; started && ticks < WAIT_TICKS; ticks++) {
            if (oc_heap_amiga_test_contended() != before) break;
            Delay(1);
        }
        if (started && oc_heap_amiga_test_contended() != before) met++;
        /* Grace period: had the semaphore not excluded it, the malloc
         * would have returned by now. */
        if (started) Delay(5);
        if (started && !read_flag(&contender_returned)) waited++;
        oc_heap_amiga_test_release();
        if (!started) break;
        for (ticks = 0; ticks < WAIT_TICKS; ticks++) {
            if (read_flag(&contender_done)) break;
            Delay(1);
        }
        if (read_flag(&contender_done)) finished++;
        /* The process runs this program's code. Never end before it has,
         * even after the bound above has failed the check. */
        while (!read_flag(&contender_done)) Wait(SIGBREAKF_CTRL_E);
        if (contender_got_block) got++;
    }
    expect_true(round == CONTENTION_ROUNDS, "contender processes start");
    expect_true(met == CONTENTION_ROUNDS, "every contender's AttemptSemaphore failed on the held semaphore");
    expect_true(waited == CONTENTION_ROUNDS, "no contender's malloc returned while the semaphore was held");
    expect_true(finished == CONTENTION_ROUNDS, "every contender finished within the bound after release");
    expect_true(got == CONTENTION_ROUNDS, "every contender got its block after release");
}

static void test_close(void)
{
    oc_heap private_heap;
    unsigned char *kept;
    unsigned char *dropped;
    oc_heap_init(&private_heap, oc_heap_amiga_test_ops());
    kept = (unsigned char *)oc_heap_alloc(&private_heap, 32U);
    dropped = (unsigned char *)oc_heap_alloc(&private_heap, 40000U);
    expect_true(kept != NULL && dropped != NULL && private_heap.pool != NULL,
        "private heap allocates from its own exec pool");
    if (dropped != NULL) oc_heap_free(&private_heap, dropped);
    oc_heap_close(&private_heap);
    expect_true(private_heap.pool == NULL && private_heap.closed, "close deletes the pool");
    /* kept went with the pool: neither call may read or free it. */
    oc_heap_free(&private_heap, kept);
    expect_true(oc_heap_realloc(&private_heap, kept, 64U) == NULL, "realloc of an old block after close returns NULL");
    expect_true(oc_heap_alloc(&private_heap, 16U) == NULL, "malloc after close returns NULL");
    expect_true(oc_heap_calloc(&private_heap, 2U, 8U) == NULL, "calloc after close returns NULL");
    expect_true(oc_heap_realloc(&private_heap, NULL, 16U) == NULL, "realloc(NULL) after close returns NULL");
    expect_true(private_heap.pool == NULL, "no pool is created again after close");
    oc_heap_close(&private_heap);
    expect_true(private_heap.pool == NULL, "second close does nothing");
}

static void test_semantics(void)
{
    char *p;
    char *q;
    unsigned char *z;
    size_t k;
    int zero = 1;

    expect_true(malloc(0U) == NULL, "malloc(0) returns NULL like vc.lib");
    expect_true(malloc((size_t)-1) == NULL, "SIZE_MAX is refused");
    expect_true(calloc((size_t)-1 / 2U + 1U, 2U) == NULL, "calloc overflow is refused");
    z = (unsigned char *)calloc(16U, 8U);
    expect_true(z != NULL, "calloc allocates");
    if (z != NULL) {
        for (k = 0; k < 128U; k++) if (z[k] != 0U) zero = 0;
        expect_true(zero, "calloc clears");
    }
    free(z);
    free(NULL);
    p = (char *)realloc(NULL, 6U);
    expect_true(p != NULL, "realloc(NULL) allocates");
    if (p != NULL) {
        memcpy(p, "hello", 6U);
        q = (char *)realloc(p, 40000U);
        expect_true(q != NULL && strcmp(q, "hello") == 0, "realloc beyond the puddle keeps the contents");
        if (q != NULL) p = q;
        expect_true(realloc(p, 0U) == NULL, "realloc(p, 0) returns NULL like vc.lib");
        expect_true(strcmp(p, "hello") == 0, "realloc(p, 0) keeps p like vc.lib");
        free(p);
    }
}

static void test_stdio(void)
{
    FILE *file;
    char line[32];
    file = fopen("T:oc_heap_test", "w");
    expect_true(file != NULL, "fopen uses the heap");
    if (file == NULL) return;
    expect_true(setvbuf(file, NULL, _IOFBF, 4096U) == 0, "setvbuf buffer from the heap");
    fputs("heap\n", file);
    fclose(file);
    file = fopen("T:oc_heap_test", "r");
    expect_true(file != NULL && fgets(line, sizeof(line), file) != NULL && strcmp(line, "heap\n") == 0,
        "stdio round trip");
    if (file != NULL) fclose(file);
    DeleteFile((CONST_STRPTR)"T:oc_heap_test");
}

static void test_tasks(void)
{
    struct TagItem tags[4];
    unsigned long corrupt;
    int started = 0;
    int i;
    parent_task = FindTask(NULL);
    SetSignal(0UL, SIGBREAKF_CTRL_F);
    tags[0].ti_Tag = NP_Entry;
    tags[0].ti_Data = (ULONG)child_entry;
    tags[1].ti_Tag = NP_StackSize;
    tags[1].ti_Data = 8192UL;
    tags[2].ti_Tag = NP_Name;
    tags[2].ti_Data = (ULONG)"oc_heap_test child";
    tags[3].ti_Tag = TAG_DONE;
    tags[3].ti_Data = 0UL;
    for (i = 0; i < CHILDREN; i++) {
        if (CreateNewProc(tags) != NULL) started++;
    }
    expect_true(started == CHILDREN, "child processes start");
    corrupt = churn(0x3aU, 0x1234UL);
    for (;;) {
        int done;
        Forbid();
        done = children_done;
        Permit();
        if (done >= started) break;
        Wait(SIGBREAKF_CTRL_F);
    }
    expect_true(corrupt == 0UL, "main task blocks intact under contention");
    expect_true(child_corrupt == 0UL, "child blocks intact under contention");
    expect_true(child_rounds == (unsigned long)started * ROUNDS, "children completed every round");
}

static void test_owner(void)
{
    expect_true(oc_heap_amiga_test_foreign() == 0UL, "every pool call came from the semaphore's owner");
}

int main(void)
{
    unsigned long forced;
    test_semantics();
    test_stdio();
    test_close();
    forced = oc_heap_amiga_test_contended();
    test_forced_contention();
    forced = oc_heap_amiga_test_contended() - forced;
    {
        unsigned long churn_before = oc_heap_amiga_test_contended();
        test_tasks();
        printf("heap: %lu forced and %lu churn lock collisions\n", forced,
            oc_heap_amiga_test_contended() - churn_before);
    }
    test_owner();
    if (failures != 0) {
        printf("%d heap check(s) failed\n", failures);
        return 20;
    }
    printf("heap: all checks passed\n");
    return 0;
}
