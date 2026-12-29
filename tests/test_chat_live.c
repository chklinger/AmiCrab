#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_chat_timer.h"
#include "openclaw/oc_live_reply.h"

/*
 * Characterization of the live reply and the window timer's schedule, as
 * show_live_response, draw_live_response, clear_live_response,
 * live_timer_fired, arm_live_timer, start_test and the reconnect branch of
 * job_observer in src/openclaw_app.c decided them inline up to 0.9.18:
 * text storage and growth, when a delta is drawn at once or after the rest
 * of the 15-tick interval, what a timer tick draws, the timer.device time
 * split, the reconnect backoff and when a reconnect or test limit is due.
 */

static long fail_after = -1L;
static long allocations;

static void *test_realloc(void *block, size_t size)
{
    if (fail_after >= 0L && allocations++ >= fail_after) return NULL;
    return realloc(block, size);
}

#define realloc test_realloc
#include "../src/oc_live_reply.c"
#undef realloc

static unsigned int failures;
static unsigned int checks;

#define CHECK(condition) check((condition) != 0, #condition, __LINE__)

static void check(int ok, const char *text, int line)
{
    checks++;
    if (ok) return;
    failures++;
    printf("FAIL line %d: %s\n", line, text);
}

static void test_store(void)
{
    oc_live_reply live;
    static char big[5000];
    oc_live_init(&live);
    CHECK(strcmp(oc_live_text(&live), "") == 0);
    CHECK(!live.dirty && live.drawn_at == 0UL && live.events == 0UL && live.draws == 0UL);
    CHECK(oc_live_store(&live, "Hal"));
    CHECK(live.capacity == 1024U && live.dirty && live.events == 1UL);
    CHECK(strcmp(oc_live_text(&live), "Hal") == 0);
    /* Each delta is the whole reply so far: it replaces the text. */
    CHECK(oc_live_store(&live, "Hallo"));
    CHECK(strcmp(oc_live_text(&live), "Hallo") == 0 && live.events == 2UL);
    memset(big, 'y', sizeof(big) - 1U);
    big[sizeof(big) - 1U] = '\0';
    CHECK(oc_live_store(&live, big));
    CHECK(live.capacity == 8192U && strlen(oc_live_text(&live)) == 4999U);
    /* Exactly 1023 bytes fit the first capacity, 1024 do not. */
    oc_live_free(&live);
    oc_live_init(&live);
    big[1023] = '\0';
    CHECK(oc_live_store(&live, big) && live.capacity == 1024U);
    big[1023] = 'y';
    big[1024] = '\0';
    CHECK(oc_live_store(&live, big) && live.capacity == 2048U);
    /* No memory: the previous text, counters and dirty flag stay. */
    live.dirty = 0;
    big[1024] = 'y';
    fail_after = 0L;
    allocations = 0L;
    CHECK(!oc_live_store(&live, big));
    fail_after = -1L;
    CHECK(strlen(oc_live_text(&live)) == 1024U && live.events == 2UL && !live.dirty);
    /* A shorter text needs no allocation. */
    fail_after = 0L;
    allocations = 0L;
    CHECK(oc_live_store(&live, "kurz"));
    fail_after = -1L;
    oc_live_free(&live);
    oc_live_free(&live);
    CHECK(live.text == NULL && strcmp(oc_live_text(&live), "") == 0);
}

static void test_plan(void)
{
    oc_live_reply live;
    unsigned long delay;
    oc_live_init(&live);
    /* Nothing shown yet: the first delta is drawn at once. */
    delay = 99UL;
    CHECK(oc_live_plan(&live, 0, 1000UL, 1, &delay) == OC_LIVE_DRAW_NOW && delay == 0UL);
    oc_live_drawn(&live, 1000UL);
    CHECK(live.drawn_at == 1000UL && live.draws == 1UL);
    /* Within the interval: the rest of it. */
    CHECK(oc_live_plan(&live, 1, 1000UL, 1, &delay) == OC_LIVE_DRAW_LATER && delay == 15UL);
    CHECK(oc_live_plan(&live, 1, 1001UL, 1, &delay) == OC_LIVE_DRAW_LATER && delay == 14UL);
    CHECK(oc_live_plan(&live, 1, 1014UL, 1, &delay) == OC_LIVE_DRAW_LATER && delay == 1UL);
    /* Interval over: at once. */
    CHECK(oc_live_plan(&live, 1, 1015UL, 1, &delay) == OC_LIVE_DRAW_NOW);
    CHECK(oc_live_plan(&live, 1, 5000UL, 1, &delay) == OC_LIVE_DRAW_NOW);
    /* Without timer.device every delta is drawn at once. */
    CHECK(oc_live_plan(&live, 1, 1001UL, 0, &delay) == OC_LIVE_DRAW_NOW);
    /* A clock that went back counts as a passed interval. */
    CHECK(oc_live_plan(&live, 1, 999UL, 1, &delay) == OC_LIVE_DRAW_NOW);
    /* After a clear the interval restarts from tick 0. */
    live.dirty = 1;
    oc_live_clear(&live);
    CHECK(!live.dirty && live.drawn_at == 0UL && live.draws == 1UL);
    CHECK(oc_live_plan(&live, 1, 10UL, 1, &delay) == OC_LIVE_DRAW_LATER && delay == 5UL);
}

static void test_due(void)
{
    oc_live_reply live;
    oc_live_init(&live);
    CHECK(oc_live_store(&live, "x"));
    CHECK(oc_live_due(&live, 1));
    /* Not shown (cleared meanwhile): the tick draws nothing. */
    CHECK(!oc_live_due(&live, 0));
    /* Taken by a draw, even one that could not be shown. */
    oc_live_taken(&live);
    CHECK(!oc_live_due(&live, 1));
    CHECK(oc_live_store(&live, "xy"));
    CHECK(oc_live_due(&live, 1));
    oc_live_free(&live);
    CHECK(!oc_live_due(&live, 1));
}

static void test_timer(void)
{
    unsigned long seconds;
    unsigned long micros;
    oc_chat_timer_split(0UL, &seconds, &micros);
    CHECK(seconds == 0UL && micros == 0UL);
    oc_chat_timer_split(1UL, &seconds, &micros);
    CHECK(seconds == 0UL && micros == 20000UL);
    oc_chat_timer_split(49UL, &seconds, &micros);
    CHECK(seconds == 0UL && micros == 980000UL);
    oc_chat_timer_split(OC_CHAT_TIMER_OUTBOX_POLL_TICKS, &seconds, &micros);
    CHECK(seconds == 5UL && micros == 0UL);
    oc_chat_timer_split(OC_LIVE_INTERVAL_TICKS, &seconds, &micros);
    CHECK(seconds == 0UL && micros == 300000UL);
    oc_chat_timer_split(7551UL, &seconds, &micros);
    CHECK(seconds == 151UL && micros == 20000UL);
    CHECK(OC_CHAT_TIMER_POLL_TICKS == 250UL && OC_CHAT_TIMER_TEST_LIMIT_TICKS == 7500UL);
}

static void test_reconnect(void)
{
    CHECK(oc_chat_reconnect_delay(0U) == 500UL);
    CHECK(oc_chat_reconnect_delay(1U) == 1000UL);
    CHECK(oc_chat_reconnect_delay(2U) == 2000UL);
    CHECK(oc_chat_reconnect_delay(3U) == 3000UL);
    CHECK(oc_chat_reconnect_delay(4U) == 3000UL);
    CHECK(oc_chat_reconnect_delay(1000000U) == 3000UL);
    CHECK(oc_chat_reconnect_tick(0UL, 5000UL, 0) == OC_CHAT_TIMER_IDLE);
    CHECK(oc_chat_reconnect_tick(0UL, 5000UL, 1) == OC_CHAT_TIMER_IDLE);
    CHECK(oc_chat_reconnect_tick(5000UL, 4999UL, 0) == OC_CHAT_TIMER_WAIT);
    CHECK(oc_chat_reconnect_tick(5000UL, 5000UL, 0) == OC_CHAT_TIMER_ACT);
    CHECK(oc_chat_reconnect_tick(5000UL, 9000UL, 0) == OC_CHAT_TIMER_ACT);
    /* Due but a command runs, or no identity: keep polling. */
    CHECK(oc_chat_reconnect_tick(5000UL, 9000UL, 1) == OC_CHAT_TIMER_WAIT);
}

static void test_test_limit(void)
{
    CHECK(oc_chat_test_tick(0UL, 100UL, 1) == OC_CHAT_TIMER_IDLE);
    CHECK(oc_chat_test_tick(7600UL, 100UL, 0) == OC_CHAT_TIMER_IDLE);
    CHECK(oc_chat_test_tick(7600UL, 7599UL, 1) == OC_CHAT_TIMER_WAIT);
    CHECK(oc_chat_test_tick(7600UL, 7600UL, 1) == OC_CHAT_TIMER_ACT);
    CHECK(oc_chat_test_tick(7600UL, 99999UL, 1) == OC_CHAT_TIMER_ACT);
}

/*
 * The backoff as job_action and window_timer_fired applied it up to
 * 0.9.18: attempt n waits delay(n failures before it), the reset of a
 * completed command starts over at 10 s, and the tick compares absolute
 * times (an attempt overdue by far is still one attempt).
 */
static void test_backoff_sequence(void)
{
    unsigned long at;
    unsigned long now;
    unsigned int failures_seen;
    const unsigned long expected[6] = { 500UL, 1000UL, 2000UL, 3000UL, 3000UL, 3000UL };
    now = 1000UL;
    for (failures_seen = 0U; failures_seen < 6U; failures_seen++) {
        at = now + oc_chat_reconnect_delay(failures_seen);
        CHECK(at - now == expected[failures_seen]);
        CHECK(oc_chat_reconnect_tick(at, at - 1UL, 0) == OC_CHAT_TIMER_WAIT);
        CHECK(oc_chat_reconnect_tick(at, at, 1) == OC_CHAT_TIMER_WAIT);
        CHECK(oc_chat_reconnect_tick(at, at + 100000UL, 0) == OC_CHAT_TIMER_ACT);
        now = at;
    }
    /* Never more than the limit, never less than the first delay. */
    CHECK(oc_chat_reconnect_delay(~0U) == OC_CHAT_TIMER_RECONNECT_MAX_TICKS);
    CHECK(oc_chat_reconnect_delay(0U) == OC_CHAT_TIMER_RECONNECT_FIRST_TICKS);
    /* The test limit is not due without its worker, however late. */
    CHECK(oc_chat_test_tick(100UL, ~0UL, 0) == OC_CHAT_TIMER_IDLE);
}

/*
 * The reconnect state (oc_chat_retry) through the sequences the window
 * runs: window_timer_fired, job_action's RECONNECT, job_lists' reset and
 * job_finish's end of the attempt.
 */
static void test_retry(void)
{
    oc_chat_retry retry;
    memset(&retry, 0x5A, sizeof(retry));
    oc_chat_retry_init(&retry);
    CHECK(!oc_chat_retry_pending(&retry) && !oc_chat_retry_attempt(&retry));
    CHECK(!oc_chat_retry_due(&retry, ~0UL));
    CHECK(oc_chat_retry_tick(&retry, 5000UL, 0) == OC_CHAT_TIMER_IDLE);
    /* The start could not reach the Gateway: 10 s. */
    CHECK(oc_chat_retry_failed(&retry, 1000UL) == 500UL);
    CHECK(oc_chat_retry_pending(&retry) && !oc_chat_retry_attempt(&retry));
    CHECK(!oc_chat_retry_due(&retry, 1499UL) && oc_chat_retry_due(&retry, 1500UL));
    CHECK(oc_chat_retry_tick(&retry, 1499UL, 0) == OC_CHAT_TIMER_WAIT);
    /* Due while a command runs (or no identity): still scheduled. */
    CHECK(oc_chat_retry_tick(&retry, 1500UL, 1) == OC_CHAT_TIMER_WAIT);
    CHECK(oc_chat_retry_pending(&retry) && !oc_chat_retry_attempt(&retry));
    /* Due and free: the attempt runs, nothing scheduled meanwhile. */
    CHECK(oc_chat_retry_tick(&retry, 1600UL, 0) == OC_CHAT_TIMER_ACT);
    CHECK(!oc_chat_retry_pending(&retry) && oc_chat_retry_attempt(&retry));
    CHECK(oc_chat_retry_tick(&retry, 1601UL, 0) == OC_CHAT_TIMER_IDLE);
    /* The attempt could not be posted: again in 10 s, not counted. */
    oc_chat_retry_not_started(&retry, 1700UL);
    CHECK(!oc_chat_retry_attempt(&retry) && oc_chat_retry_due(&retry, 2200UL) &&
        !oc_chat_retry_due(&retry, 2199UL));
    CHECK(oc_chat_retry_tick(&retry, 2200UL, 0) == OC_CHAT_TIMER_ACT);
    /* The attempt failed again: 20 s; it ends with its command. */
    CHECK(oc_chat_retry_failed(&retry, 3000UL) == 1000UL);
    CHECK(oc_chat_retry_attempt(&retry));
    oc_chat_retry_attempt_done(&retry);
    CHECK(!oc_chat_retry_attempt(&retry) && oc_chat_retry_due(&retry, 4000UL));
    /* A user's NAVIGATE that fails meanwhile reschedules with the next
     * step of the same backoff (40 s). */
    CHECK(oc_chat_retry_failed(&retry, 3500UL) == 2000UL);
    CHECK(!oc_chat_retry_due(&retry, 5499UL) && oc_chat_retry_due(&retry, 5500UL));
    CHECK(oc_chat_retry_failed(&retry, 6000UL) == 3000UL);
    CHECK(oc_chat_retry_failed(&retry, 9000UL) == 3000UL);
    /* A completed command ends the backoff (the attempt flag is the
     * command's own and ends with it). */
    CHECK(oc_chat_retry_tick(&retry, 12000UL, 0) == OC_CHAT_TIMER_ACT);
    oc_chat_retry_reset(&retry);
    CHECK(!oc_chat_retry_pending(&retry) && oc_chat_retry_attempt(&retry));
    oc_chat_retry_attempt_done(&retry);
    CHECK(oc_chat_retry_failed(&retry, 20000UL) == 500UL);
    oc_chat_retry_reset(&retry);
    CHECK(!oc_chat_retry_pending(&retry) && oc_chat_retry_failed(&retry, 1UL) == 500UL);
}

/* The connection test's limit (oc_chat_test_limit): start_test,
 * window_timer_fired and test_observer. */
static void test_limit_state(void)
{
    oc_chat_test_limit limit;
    memset(&limit, 0x5A, sizeof(limit));
    oc_chat_test_limit_init(&limit);
    CHECK(!oc_chat_test_limit_armed(&limit));
    CHECK(oc_chat_test_limit_tick(&limit, ~0UL, 1) == OC_CHAT_TIMER_IDLE);
    CHECK(oc_chat_test_limit_end(&limit) == 0);
    oc_chat_test_limit_start(&limit, 100UL);
    CHECK(oc_chat_test_limit_armed(&limit));
    CHECK(oc_chat_test_limit_tick(&limit, 7599UL, 1) == OC_CHAT_TIMER_WAIT);
    /* The worker already ended: nothing to give up (its terminal event
     * clears the limit). */
    CHECK(oc_chat_test_limit_tick(&limit, 7600UL, 0) == OC_CHAT_TIMER_IDLE);
    CHECK(oc_chat_test_limit_armed(&limit));
    CHECK(oc_chat_test_limit_tick(&limit, 7600UL, 1) == OC_CHAT_TIMER_ACT);
    CHECK(!oc_chat_test_limit_armed(&limit));
    /* Given up once: later ticks do not cancel again. */
    CHECK(oc_chat_test_limit_tick(&limit, 9000UL, 1) == OC_CHAT_TIMER_IDLE);
    CHECK(oc_chat_test_limit_end(&limit) == 1);
    CHECK(oc_chat_test_limit_end(&limit) == 0);
    /* A test that answers in time: not timed out, limit cleared. */
    oc_chat_test_limit_start(&limit, 200UL);
    CHECK(oc_chat_test_limit_end(&limit) == 0 && !oc_chat_test_limit_armed(&limit));
    /* A new test after a timed-out one starts clean. */
    oc_chat_test_limit_start(&limit, 300UL);
    CHECK(oc_chat_test_limit_tick(&limit, 7800UL, 1) == OC_CHAT_TIMER_ACT);
    oc_chat_test_limit_start(&limit, 8000UL);
    CHECK(oc_chat_test_limit_armed(&limit) && oc_chat_test_limit_end(&limit) == 0);
}

/*
 * #28: the window's one request fires at the earliest wish. A model of the
 * main loop with the real rules (oc_chat_timer_sooner, _left): one request
 * (pending, due), arm as oc_chat_timer_amiga_arm does, and at every wakeup
 * the picture pump wishes the rest of its wait again (gate 8).
 */
typedef struct sim_timer {
    int pending;
    unsigned long due;
    unsigned int sent;
} sim_timer;

static void sim_arm(sim_timer *timer, unsigned long now, unsigned long ticks)
{
    if (timer->pending && !oc_chat_timer_sooner(timer->due, now, ticks)) return;
    timer->pending = 1;
    timer->due = now + ticks;
    timer->sent++;
}

/* The pump's look at a wakeup: 1 when the picture may start now. */
static int sim_pump(sim_timer *timer, unsigned long *resume, unsigned long now)
{
    unsigned long left;
    left = oc_chat_timer_left(*resume, now);
    if (left != 0UL) {
        sim_arm(timer, now, left);
        return 0;
    }
    *resume = 0UL;
    return 1;
}

static void test_earliest_wish(void)
{
    sim_timer timer;
    unsigned long now;
    unsigned long resume;
    unsigned long started_at;
    unsigned int wakeups;
    /* Rules: sooner only when strictly earlier; the clock may wrap. */
    CHECK(oc_chat_timer_sooner(100UL, 0UL, 99UL));
    CHECK(!oc_chat_timer_sooner(100UL, 0UL, 100UL));
    CHECK(!oc_chat_timer_sooner(100UL, 0UL, 1500UL));
    CHECK(oc_chat_timer_sooner(5UL, 0UL - 16UL, 4UL));
    CHECK(!oc_chat_timer_sooner(5UL, 0UL - 16UL, 0x30UL));
    CHECK(oc_chat_timer_left(0UL, 123UL) == 0UL);
    CHECK(oc_chat_timer_left(100UL, 100UL) == 0UL);
    CHECK(oc_chat_timer_left(100UL, 150UL) == 0UL);
    CHECK(oc_chat_timer_left(1600UL, 100UL) == 1500UL);
    CHECK(oc_chat_timer_left(10UL, 0UL - 16UL) == 26UL);
    /* A 5 s poll is pending when a picture's 30 s wait starts: the poll
     * stays (no 30 s delay for it). Wakeups at 250, then a live delta
     * wishes 15 ticks at 400 (it used to cancel), a cue wishes 10 at 900:
     * each fires on time and the pump re-wishes its rest every time, so
     * the picture starts exactly when its wait ends. */
    memset(&timer, 0, sizeof(timer));
    now = 0UL;
    sim_arm(&timer, now, OC_CHAT_TIMER_POLL_TICKS);
    resume = now + 30UL * 50UL;
    sim_arm(&timer, now, 30UL * 50UL);
    CHECK(timer.due == OC_CHAT_TIMER_POLL_TICKS);
    started_at = 0UL;
    wakeups = 0U;
    while (started_at == 0UL && wakeups < 50U) {
        unsigned long next;
        next = timer.due;
        /* Events between wakeups wish their own times. */
        if (now < 400UL && next > 400UL) {
            now = 400UL;
            sim_arm(&timer, now, OC_LIVE_INTERVAL_TICKS);
            CHECK(timer.due == 400UL + OC_LIVE_INTERVAL_TICKS);
            continue;
        }
        if (now < 900UL && next > 900UL) {
            now = 900UL;
            sim_arm(&timer, now, 10UL);
            CHECK(timer.due == 910UL);
            continue;
        }
        CHECK(timer.pending);
        if (!timer.pending) break;
        now = next;
        timer.pending = 0;
        wakeups++;
        if (sim_pump(&timer, &resume, now)) started_at = now;
        else CHECK(timer.pending && timer.due == 1500UL);
    }
    CHECK(started_at == 1500UL);
    CHECK(wakeups == 4U);
    CHECK(resume == 0UL);
    /* A cancel (the old live path) loses the request; the pump's look at
     * the very next wakeup of anything wishes its rest again. */
    memset(&timer, 0, sizeof(timer));
    resume = 2000UL;
    sim_arm(&timer, 500UL, 1500UL);
    timer.pending = 0;
    CHECK(!sim_pump(&timer, &resume, 600UL));
    CHECK(timer.pending && timer.due == 2000UL);
    /* Every wakeup re-wishing the same end sends no new request. */
    timer.sent = 0U;
    CHECK(!sim_pump(&timer, &resume, 700UL));
    CHECK(!sim_pump(&timer, &resume, 1999UL));
    CHECK(timer.sent == 0U);
    CHECK(sim_pump(&timer, &resume, 2000UL));
}

int main(void)
{
    test_store();
    test_plan();
    test_due();
    test_timer();
    test_earliest_wish();
    test_reconnect();
    test_test_limit();
    test_backoff_sequence();
    test_retry();
    test_limit_state();
    if (failures != 0U) {
        printf("test_chat_live: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_chat_live: all %u checks passed\n", checks);
    return 0;
}
