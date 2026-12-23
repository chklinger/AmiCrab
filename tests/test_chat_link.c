#include <stdio.h>
#include <string.h>

#include "openclaw/oc_chat_link.h"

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

/*
 * A model of the worker's command flow (execute_job in oc_chat_amiga.c)
 * over a scripted transport: it uses exactly the policy calls the worker
 * uses, so the scenarios prove how many logins and how many chat.send
 * writes a sequence of commands costs.
 */
typedef struct model {
    oc_chat_link link;
    unsigned long now;
    /* Script: the next login fails; the link silently died; the next
     * write breaks the connection after it may have left. */
    int login_fails;
    int dead;
    int break_on_write;
    unsigned long send_writes;
    unsigned long reads;
    char last_id[12];
} model;

static int model_login(model *m)
{
    if (m->login_fails) {
        m->login_fails = 0;
        oc_chat_link_connect_failed(&m->link, m->now, 0);
        return 0;
    }
    m->dead = 0;
    oc_chat_link_authenticated(&m->link, m->now);
    return 1;
}

static int model_ensure(model *m)
{
    if (oc_chat_link_usable(&m->link)) return 1;
    if (m->link.up) oc_chat_link_closed(&m->link, m->now);
    return model_login(m);
}

/* 1 completed, 0 failed (never replayed). */
static int model_send(model *m)
{
    unsigned int round;
    oc_chat_send_phase phase;
    oc_chat_link_command(&m->link);
    for (round = 0U; round < 2U; round++) {
        int reused;
        reused = oc_chat_link_usable(&m->link);
        if (!model_ensure(m)) return 0;
        phase = OC_CHAT_SEND_UNSENT;
        if (reused && oc_chat_link_needs_probe(&m->link, m->now)) {
            if (m->dead) {
                /* The PING stays unanswered: nothing of the send was written. */
                oc_chat_link_mark_broken(&m->link);
                oc_chat_link_closed(&m->link, m->now);
                if (oc_chat_send_may_retry(phase)) continue;
            }
            oc_chat_link_traffic(&m->link, m->now);
        }
        if (!oc_chat_link_take_id(&m->link, m->last_id, sizeof(m->last_id))) return 0;
        phase = OC_CHAT_SEND_WRITTEN;
        m->send_writes++;
        if (m->break_on_write || m->dead) {
            m->break_on_write = 0;
            oc_chat_link_mark_broken(&m->link);
            oc_chat_link_closed(&m->link, m->now);
            CHECK(!oc_chat_send_may_retry(phase));
            return 0;
        }
        phase = OC_CHAT_SEND_ACCEPTED;
        CHECK(!oc_chat_send_may_retry(phase));
        oc_chat_link_traffic(&m->link, m->now);
        return 1;
    }
    return 0;
}

static int model_read(model *m)
{
    unsigned int round;
    oc_chat_link_command(&m->link);
    for (round = 0U; round < 2U; round++) {
        int reused;
        reused = oc_chat_link_usable(&m->link);
        if (!model_ensure(m)) return 0;
        if (!oc_chat_link_take_id(&m->link, m->last_id, sizeof(m->last_id))) return 0;
        if (m->dead) {
            oc_chat_link_mark_broken(&m->link);
            if (reused && round == 0U) {
                /* Reads repeat once on a fresh connection. */
                oc_chat_link_closed(&m->link, m->now);
                continue;
            }
            return 0;
        }
        m->reads++;
        oc_chat_link_traffic(&m->link, m->now);
        return 1;
    }
    return 0;
}

static void test_ids(void)
{
    oc_chat_link link;
    char id[12];
    char previous[12];
    unsigned int i;
    oc_chat_link_init(&link);
    oc_chat_link_authenticated(&link, 100UL);
    CHECK(oc_chat_link_take_id(&link, id, sizeof(id)) && strcmp(id, "2") == 0);
    strcpy(previous, id);
    for (i = 0U; i < 200U; i++) {
        CHECK(oc_chat_link_take_id(&link, id, sizeof(id)));
        CHECK(strcmp(id, previous) != 0 && strcmp(id, "1") != 0);
        strcpy(previous, id);
    }
    CHECK(strcmp(id, "202") == 0);
    CHECK(!oc_chat_link_take_id(&link, id, 3U));
    /* A new connection numbers from 2 again ("1" is its connect). */
    oc_chat_link_closed(&link, 110UL);
    oc_chat_link_authenticated(&link, 120UL);
    CHECK(oc_chat_link_take_id(&link, id, sizeof(id)) && strcmp(id, "2") == 0);
    CHECK(link.authentications == 2UL && link.drops == 1UL);
}

static void test_one_login_for_many_commands(void)
{
    model m;
    unsigned int i;
    memset(&m, 0, sizeof(m));
    oc_chat_link_init(&m.link);
    m.now = 1000UL;
    for (i = 0U; i < 3U; i++) {
        CHECK(model_send(&m) == 1);
        m.now += 2UL;
        CHECK(model_read(&m) == 1);  /* the refresh after each reply */
        m.now += 2UL;
    }
    CHECK(model_read(&m) == 1);      /* sessions */
    CHECK(m.link.authentications == 1UL);
    CHECK(m.send_writes == 3UL);
    CHECK(m.reads == 4UL);
    CHECK(m.link.requests == 7UL);
    CHECK(strcmp(m.last_id, "8") == 0);
}

static void test_no_replay_after_write(void)
{
    model m;
    memset(&m, 0, sizeof(m));
    oc_chat_link_init(&m.link);
    m.now = 50UL;
    CHECK(model_send(&m) == 1);
    /* The connection breaks while the second message is written. */
    m.break_on_write = 1;
    CHECK(model_send(&m) == 0);
    CHECK(m.send_writes == 2UL);
    CHECK(!m.link.up);
    /* The next command logs in again; the lost send is not repeated. */
    m.now += 10UL;
    CHECK(model_read(&m) == 1);
    CHECK(m.send_writes == 2UL);
    CHECK(m.link.authentications == 2UL);
}

static void test_probe_before_send(void)
{
    model m;
    memset(&m, 0, sizeof(m));
    oc_chat_link_init(&m.link);
    m.now = 0UL;
    CHECK(model_send(&m) == 1);
    /* Quiet for a while and silently dead: the probe catches it before any
     * byte of the send is written, so one send happens on a new login. */
    m.now += OC_CHAT_LINK_PROBE_AFTER_S + 1UL;
    m.dead = 1;
    CHECK(model_send(&m) == 1);
    CHECK(m.send_writes == 2UL);
    CHECK(m.link.authentications == 2UL);
    /* A quiet but live link is probed and reused. */
    m.now += OC_CHAT_LINK_PROBE_AFTER_S + 1UL;
    CHECK(model_send(&m) == 1);
    CHECK(m.link.authentications == 2UL && m.send_writes == 3UL);
    /* Fresh traffic: no probe needed. */
    CHECK(!oc_chat_link_needs_probe(&m.link, m.now + 1UL));
}

static void test_read_retry_once(void)
{
    model m;
    memset(&m, 0, sizeof(m));
    oc_chat_link_init(&m.link);
    CHECK(model_read(&m) == 1);
    m.dead = 1;
    /* Dead reused link: the read is repeated on a fresh login. */
    CHECK(model_read(&m) == 1);
    CHECK(m.link.authentications == 2UL && m.reads == 2UL);
    /* A failing login is reported, not looped. */
    oc_chat_link_mark_broken(&m.link);
    m.login_fails = 1;
    CHECK(model_read(&m) == 0);
    CHECK(m.link.failures == 1UL);
}

static void test_background_backoff(void)
{
    oc_chat_link link;
    unsigned long now;
    unsigned int i;
    oc_chat_link_init(&link);
    CHECK(oc_chat_link_background_due(&link, 0UL));
    now = 100UL;
    oc_chat_link_connect_failed(&link, now, 0);
    CHECK(!oc_chat_link_background_due(&link, now + 4UL));
    CHECK(oc_chat_link_background_due(&link, now + 5UL));
    for (i = 0U; i < 20U; i++) oc_chat_link_connect_failed(&link, now, 0);
    CHECK(link.retry_at == now + OC_CHAT_LINK_RETRY_MAX_S);
    /* A refused login stops background attempts until a user command. */
    oc_chat_link_connect_failed(&link, now, 1);
    CHECK(!oc_chat_link_background_due(&link, now + 1000UL));
    oc_chat_link_command(&link);
    CHECK(oc_chat_link_background_due(&link, now + 1000UL));
    /* Success resets the backoff; a drop waits one step, never a tight loop. */
    oc_chat_link_authenticated(&link, 2000UL);
    CHECK(link.failures == 0UL && !oc_chat_link_background_due(&link, 2000UL));
    oc_chat_link_mark_broken(&link);
    CHECK(!oc_chat_link_usable(&link));
    oc_chat_link_closed(&link, 2010UL);
    CHECK(!oc_chat_link_background_due(&link, 2010UL));
    CHECK(oc_chat_link_background_due(&link, 2010UL + OC_CHAT_LINK_RETRY_STEP_S));
}

static void test_keepalive(void)
{
    oc_chat_link link;
    oc_chat_link_init(&link);
    CHECK(oc_chat_link_idle(&link, 999UL) == OC_CHAT_LINK_KEEP);
    oc_chat_link_authenticated(&link, 0UL);
    CHECK(oc_chat_link_idle(&link, OC_CHAT_LINK_KEEPALIVE_S) == OC_CHAT_LINK_KEEP);
    CHECK(oc_chat_link_idle(&link, OC_CHAT_LINK_KEEPALIVE_S + 1UL) == OC_CHAT_LINK_PING);
    CHECK(oc_chat_link_idle(&link, OC_CHAT_LINK_KEEPALIVE_S + 2UL) == OC_CHAT_LINK_KEEP);
    /* Answered: quiet again from the PONG. */
    oc_chat_link_traffic(&link, 40UL);
    CHECK(oc_chat_link_idle(&link, 40UL + OC_CHAT_LINK_KEEPALIVE_S + 1UL) == OC_CHAT_LINK_PING);
    /* Unanswered: dead after another quiet period. */
    CHECK(oc_chat_link_idle(&link, 40UL + 2UL * OC_CHAT_LINK_KEEPALIVE_S + 3UL) == OC_CHAT_LINK_DEAD);
    /* A clock that went backwards does not kill the link. */
    oc_chat_link_traffic(&link, 500UL);
    CHECK(oc_chat_link_idle(&link, 400UL) == OC_CHAT_LINK_KEEP);
}

static void test_subscription(void)
{
    oc_chat_link link;
    oc_chat_link_init(&link);
    CHECK(oc_chat_link_subscription_for(&link, 1, "agent:main:main") == OC_CHAT_LINK_SUBSCRIBED);
    oc_chat_link_authenticated(&link, 1UL);
    CHECK(oc_chat_link_subscription_for(&link, 1, "agent:main:main") == OC_CHAT_LINK_SUBSCRIBE);
    CHECK(oc_chat_link_subscription_for(&link, 0, "agent:main:main") == OC_CHAT_LINK_SUBSCRIBED);
    oc_chat_link_subscribed(&link, "agent:main:main");
    CHECK(oc_chat_link_subscription_for(&link, 1, "agent:main:main") == OC_CHAT_LINK_SUBSCRIBED);
    CHECK(oc_chat_link_subscription_for(&link, 1, "agent:main:amiga") == OC_CHAT_LINK_SWITCH);
    CHECK(oc_chat_link_subscription_for(&link, 0, "agent:main:main") == OC_CHAT_LINK_UNSUBSCRIBE);
    oc_chat_link_unsubscribed(&link);
    CHECK(oc_chat_link_subscription_for(&link, 1, "agent:main:amiga") == OC_CHAT_LINK_SUBSCRIBE);
    /* A new connection has no subscription yet. */
    oc_chat_link_subscribed(&link, "agent:main:amiga");
    oc_chat_link_closed(&link, 2UL);
    oc_chat_link_authenticated(&link, 3UL);
    CHECK(oc_chat_link_subscription_for(&link, 1, "agent:main:amiga") == OC_CHAT_LINK_SUBSCRIBE);
}

int main(void)
{
    test_ids();
    test_one_login_for_many_commands();
    test_no_replay_after_write();
    test_probe_before_send();
    test_read_retry_once();
    test_background_backoff();
    test_keepalive();
    test_subscription();
    if (failures != 0U) {
        printf("test_chat_link: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_chat_link: %u checks passed\n", checks);
    return 0;
}
