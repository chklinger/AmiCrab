#include "openclaw/oc_chat_timer.h"

void oc_chat_timer_split(unsigned long ticks, unsigned long *seconds, unsigned long *micros)
{
    *seconds = ticks / OC_CHAT_TIMER_TICKS_PER_SECOND;
    *micros = (ticks % OC_CHAT_TIMER_TICKS_PER_SECOND) * 20000UL;
}

unsigned long oc_chat_reconnect_delay(unsigned int failures)
{
    unsigned long delay;
    delay = OC_CHAT_TIMER_RECONNECT_FIRST_TICKS << (failures < 3U ? failures : 3U);
    if (delay > OC_CHAT_TIMER_RECONNECT_MAX_TICKS) delay = OC_CHAT_TIMER_RECONNECT_MAX_TICKS;
    return delay;
}

oc_chat_timer_step oc_chat_reconnect_tick(unsigned long at, unsigned long now, int blocked)
{
    if (at == 0UL) return OC_CHAT_TIMER_IDLE;
    if (now < at || blocked) return OC_CHAT_TIMER_WAIT;
    return OC_CHAT_TIMER_ACT;
}

oc_chat_timer_step oc_chat_test_tick(unsigned long deadline, unsigned long now, int running)
{
    if (deadline == 0UL || !running) return OC_CHAT_TIMER_IDLE;
    if (now >= deadline) return OC_CHAT_TIMER_ACT;
    return OC_CHAT_TIMER_WAIT;
}

void oc_chat_retry_init(oc_chat_retry *retry)
{
    retry->at = 0UL;
    retry->failures = 0U;
    retry->attempt = 0;
}

int oc_chat_retry_pending(const oc_chat_retry *retry)
{
    return retry->at != 0UL;
}

int oc_chat_retry_due(const oc_chat_retry *retry, unsigned long now)
{
    return retry->at != 0UL && now >= retry->at;
}

oc_chat_timer_step oc_chat_retry_tick(oc_chat_retry *retry, unsigned long now, int blocked)
{
    oc_chat_timer_step step;
    step = oc_chat_reconnect_tick(retry->at, now, blocked);
    if (step == OC_CHAT_TIMER_ACT) {
        retry->at = 0UL;
        retry->attempt = 1;
    }
    return step;
}

void oc_chat_retry_not_started(oc_chat_retry *retry, unsigned long now)
{
    retry->attempt = 0;
    retry->at = now + OC_CHAT_TIMER_RECONNECT_FIRST_TICKS;
}

int oc_chat_retry_attempt(const oc_chat_retry *retry)
{
    return retry->attempt;
}

void oc_chat_retry_attempt_done(oc_chat_retry *retry)
{
    retry->attempt = 0;
}

unsigned long oc_chat_retry_failed(oc_chat_retry *retry, unsigned long now)
{
    unsigned long delay;
    delay = oc_chat_reconnect_delay(retry->failures);
    retry->failures++;
    retry->at = now + delay;
    return delay;
}

void oc_chat_retry_reset(oc_chat_retry *retry)
{
    retry->at = 0UL;
    retry->failures = 0U;
}

void oc_chat_test_limit_init(oc_chat_test_limit *limit)
{
    limit->deadline = 0UL;
    limit->timed_out = 0;
}

void oc_chat_test_limit_start(oc_chat_test_limit *limit, unsigned long now)
{
    limit->timed_out = 0;
    limit->deadline = now + OC_CHAT_TIMER_TEST_LIMIT_TICKS;
}

int oc_chat_test_limit_armed(const oc_chat_test_limit *limit)
{
    return limit->deadline != 0UL;
}

oc_chat_timer_step oc_chat_test_limit_tick(oc_chat_test_limit *limit, unsigned long now,
    int running)
{
    oc_chat_timer_step step;
    step = oc_chat_test_tick(limit->deadline, now, running);
    if (step == OC_CHAT_TIMER_ACT) {
        limit->timed_out = 1;
        limit->deadline = 0UL;
    }
    return step;
}

int oc_chat_test_limit_end(oc_chat_test_limit *limit)
{
    int timed_out;
    timed_out = limit->timed_out;
    limit->deadline = 0UL;
    limit->timed_out = 0;
    return timed_out;
}

int oc_chat_timer_sooner(unsigned long due, unsigned long now, unsigned long ticks)
{
    return (long)((now + ticks) - due) < 0L;
}

unsigned long oc_chat_timer_left(unsigned long at, unsigned long now)
{
    if (at == 0UL || (long)(at - now) <= 0L) return 0UL;
    return at - now;
}
