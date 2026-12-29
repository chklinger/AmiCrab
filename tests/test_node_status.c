#include <stdio.h>
#include <string.h>

#include "openclaw/oc_node_status.h"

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

static oc_node_expected expected;

static void snap(oc_node_status_snapshot *s, oc_node_state state, const char *host, unsigned int port)
{
    oc_node_snapshot_absent(s);
    s->state = state;
    if (state != OC_NODE_STATE_ABSENT && state != OC_NODE_STATE_UNKNOWN) {
        strcpy(s->host, host);
        s->port = port;
    }
    s->generation++;
}

static oc_node_view view_of(const oc_node_control *c, const oc_node_status_snapshot *s)
{
    return oc_node_view_for(c, s, &expected);
}

static void test_colors(void)
{
    oc_node_control c;
    oc_node_status_snapshot s;
    oc_node_view v;
    oc_node_control_init(&c);
    snap(&s, OC_NODE_STATE_ABSENT, "", 0U);
    v = view_of(&c, &s);
    CHECK(v.color == OC_NODE_LED_RED && !v.blink && v.reason == OC_NODE_REASON_ABSENT);
    snap(&s, OC_NODE_STATE_ONLINE, "Gateway.local", 18789U);
    v = view_of(&c, &s);
    CHECK(v.color == OC_NODE_LED_GREEN && !v.blink && v.reason == OC_NODE_REASON_ONLINE);
    /* A process alone, or a node still logging in, is never green. */
    snap(&s, OC_NODE_STATE_UNKNOWN, "", 0U);
    v = view_of(&c, &s);
    CHECK(v.color == OC_NODE_LED_RED && v.reason == OC_NODE_REASON_UNKNOWN);
    snap(&s, OC_NODE_STATE_STARTING, "gateway.local", 18789U);
    CHECK(view_of(&c, &s).color == OC_NODE_LED_YELLOW && view_of(&c, &s).blink);
    snap(&s, OC_NODE_STATE_CONNECTING, "gateway.local", 18789U);
    CHECK(view_of(&c, &s).color == OC_NODE_LED_YELLOW && view_of(&c, &s).reason == OC_NODE_REASON_CONNECTING);
    snap(&s, OC_NODE_STATE_OFFLINE, "gateway.local", 18789U);
    CHECK(view_of(&c, &s).color == OC_NODE_LED_RED && view_of(&c, &s).reason == OC_NODE_REASON_OFFLINE);
    s.last_end = OC_NODE_END_REJECTED;
    CHECK(view_of(&c, &s).reason == OC_NODE_REASON_REJECTED);
    snap(&s, OC_NODE_STATE_STOPPING, "gateway.local", 18789U);
    CHECK(view_of(&c, &s).color == OC_NODE_LED_YELLOW);
    /* Endpoint identity: another host, port, or transport is not green. */
    snap(&s, OC_NODE_STATE_ONLINE, "other.local", 18789U);
    CHECK(view_of(&c, &s).color == OC_NODE_LED_RED && view_of(&c, &s).reason == OC_NODE_REASON_OTHER_GATEWAY);
    snap(&s, OC_NODE_STATE_ONLINE, "gateway.local", 18790U);
    CHECK(view_of(&c, &s).color == OC_NODE_LED_RED);
    snap(&s, OC_NODE_STATE_ONLINE, "gateway.local", 18789U);
    s.secure = 1;
    CHECK(view_of(&c, &s).color == OC_NODE_LED_RED);
    snap(&s, OC_NODE_STATE_ONLINE, "", 18789U);
    CHECK(!oc_node_endpoint_matches(&s, &expected));
}

static void test_start_from_absent(void)
{
    oc_node_control c;
    oc_node_status_snapshot s;
    unsigned long t;
    oc_node_control_init(&c);
    t = 1000UL;
    snap(&s, OC_NODE_STATE_ABSENT, "", 0U);
    CHECK(oc_node_control_click(&c, &s, &expected, 1, t) == OC_NODE_ACTION_START);
    CHECK(c.phase == OC_NODE_PHASE_STARTING && c.starts == 1UL);
    CHECK(view_of(&c, &s).color == OC_NODE_LED_YELLOW && view_of(&c, &s).blink);
    /* A second click during the transition does nothing. */
    CHECK(oc_node_control_click(&c, &s, &expected, 1, t + 1UL) == OC_NODE_ACTION_NONE);
    CHECK(oc_node_control_tick(&c, &s, t + 2UL) == OC_NODE_ACTION_NONE);
    snap(&s, OC_NODE_STATE_UNKNOWN, "", 0U);
    oc_node_control_tick(&c, &s, t + 3UL);
    snap(&s, OC_NODE_STATE_CONNECTING, "gateway.local", 18789U);
    oc_node_control_tick(&c, &s, t + 4UL);
    CHECK(c.phase == OC_NODE_PHASE_STARTING && c.seen_connecting);
    snap(&s, OC_NODE_STATE_ONLINE, "gateway.local", 18789U);
    oc_node_control_tick(&c, &s, t + 30UL);
    CHECK(c.phase == OC_NODE_PHASE_IDLE);
    CHECK(view_of(&c, &s).color == OC_NODE_LED_GREEN);
}

static void test_green_click_stops_without_restart(void)
{
    oc_node_control c;
    oc_node_status_snapshot s;
    unsigned long t;
    unsigned int i;
    oc_node_control_init(&c);
    t = 50UL;
    snap(&s, OC_NODE_STATE_ONLINE, "gateway.local", 18789U);
    CHECK(oc_node_control_click(&c, &s, &expected, 1, t) == OC_NODE_ACTION_STOP);
    CHECK(c.phase == OC_NODE_PHASE_STOPPING);
    CHECK(view_of(&c, &s).color == OC_NODE_LED_YELLOW && view_of(&c, &s).reason == OC_NODE_REASON_STOPPING);
    snap(&s, OC_NODE_STATE_STOPPING, "gateway.local", 18789U);
    CHECK(oc_node_control_tick(&c, &s, t + 1UL) == OC_NODE_ACTION_NONE);
    snap(&s, OC_NODE_STATE_ABSENT, "", 0U);
    CHECK(oc_node_control_tick(&c, &s, t + 2UL) == OC_NODE_ACTION_NONE);
    CHECK(c.phase == OC_NODE_PHASE_IDLE);
    CHECK(view_of(&c, &s).color == OC_NODE_LED_RED && view_of(&c, &s).reason == OC_NODE_REASON_STOPPED);
    for (i = 0U; i < 100U; i++)
        CHECK(oc_node_control_tick(&c, &s, t + 3UL + i * 10UL) == OC_NODE_ACTION_NONE);
    CHECK(c.starts == 0UL && c.stops == 1UL);
}

static void test_red_click_restarts_running(void)
{
    oc_node_control c;
    oc_node_status_snapshot s;
    unsigned long t;
    oc_node_control_init(&c);
    t = 10UL;
    snap(&s, OC_NODE_STATE_OFFLINE, "gateway.local", 18789U);
    CHECK(oc_node_control_click(&c, &s, &expected, 1, t) == OC_NODE_ACTION_STOP);
    CHECK(c.phase == OC_NODE_PHASE_RESTART_STOPPING);
    CHECK(view_of(&c, &s).reason == OC_NODE_REASON_RESTARTING);
    snap(&s, OC_NODE_STATE_ABSENT, "", 0U);
    CHECK(oc_node_control_tick(&c, &s, t + 3UL) == OC_NODE_ACTION_START);
    CHECK(c.phase == OC_NODE_PHASE_STARTING && c.starts == 1UL);
    snap(&s, OC_NODE_STATE_ONLINE, "gateway.local", 18789U);
    oc_node_control_tick(&c, &s, t + 20UL);
    CHECK(view_of(&c, &s).color == OC_NODE_LED_GREEN);
    /* An older node without status and one on another Gateway restart too. */
    oc_node_control_init(&c);
    snap(&s, OC_NODE_STATE_UNKNOWN, "", 0U);
    CHECK(oc_node_control_click(&c, &s, &expected, 1, t) == OC_NODE_ACTION_STOP);
    oc_node_control_init(&c);
    snap(&s, OC_NODE_STATE_ONLINE, "other.local", 1U);
    CHECK(oc_node_control_click(&c, &s, &expected, 1, t) == OC_NODE_ACTION_STOP);
    CHECK(c.phase == OC_NODE_PHASE_RESTART_STOPPING);
}

static void test_failures(void)
{
    oc_node_control c;
    oc_node_status_snapshot s;
    unsigned long t;
    /* The node never appears. */
    oc_node_control_init(&c);
    t = 0UL;
    snap(&s, OC_NODE_STATE_ABSENT, "", 0U);
    oc_node_control_click(&c, &s, &expected, 1, t);
    oc_node_control_tick(&c, &s, t + OC_NODE_APPEAR_LIMIT_S);
    CHECK(c.phase == OC_NODE_PHASE_STARTING);
    oc_node_control_tick(&c, &s, t + OC_NODE_APPEAR_LIMIT_S + 1UL);
    CHECK(c.phase == OC_NODE_PHASE_IDLE && view_of(&c, &s).reason == OC_NODE_REASON_START_FAILED);
    /* It appears and ends again at once (e.g. no prefs or credentials). */
    oc_node_control_init(&c);
    snap(&s, OC_NODE_STATE_ABSENT, "", 0U);
    oc_node_control_click(&c, &s, &expected, 1, t);
    snap(&s, OC_NODE_STATE_STARTING, "gateway.local", 18789U);
    oc_node_control_tick(&c, &s, t + 1UL);
    snap(&s, OC_NODE_STATE_ABSENT, "", 0U);
    oc_node_control_tick(&c, &s, t + 2UL);
    CHECK(view_of(&c, &s).color == OC_NODE_LED_RED && view_of(&c, &s).reason == OC_NODE_REASON_START_EXITED);
    /* The result disappears once the node state changes. */
    snap(&s, OC_NODE_STATE_CONNECTING, "gateway.local", 18789U);
    oc_node_control_tick(&c, &s, t + 3UL);
    CHECK(!c.has_result);
    /* Its first login is rejected. */
    oc_node_control_init(&c);
    snap(&s, OC_NODE_STATE_ABSENT, "", 0U);
    oc_node_control_click(&c, &s, &expected, 1, t);
    snap(&s, OC_NODE_STATE_CONNECTING, "gateway.local", 18789U);
    oc_node_control_tick(&c, &s, t + 1UL);
    snap(&s, OC_NODE_STATE_OFFLINE, "gateway.local", 18789U);
    s.last_end = OC_NODE_END_REJECTED;
    oc_node_control_tick(&c, &s, t + 2UL);
    CHECK(c.phase == OC_NODE_PHASE_IDLE && view_of(&c, &s).reason == OC_NODE_REASON_REJECTED);
    /* Endless CONNECTING ends the start after the limit. */
    oc_node_control_init(&c);
    snap(&s, OC_NODE_STATE_ABSENT, "", 0U);
    oc_node_control_click(&c, &s, &expected, 1, t);
    snap(&s, OC_NODE_STATE_CONNECTING, "gateway.local", 18789U);
    oc_node_control_tick(&c, &s, t + OC_NODE_START_LIMIT_S + 1UL);
    CHECK(c.phase == OC_NODE_PHASE_IDLE);
    /* A node that ignores the stop. */
    oc_node_control_init(&c);
    snap(&s, OC_NODE_STATE_ONLINE, "gateway.local", 18789U);
    oc_node_control_click(&c, &s, &expected, 1, t);
    oc_node_control_tick(&c, &s, t + OC_NODE_STOP_LIMIT_S + 1UL);
    CHECK(c.phase == OC_NODE_PHASE_IDLE && view_of(&c, &s).color == OC_NODE_LED_GREEN);
    CHECK(view_of(&c, &s).reason == OC_NODE_REASON_STOP_TIMEOUT);
    snap(&s, OC_NODE_STATE_OFFLINE, "gateway.local", 18789U);
    oc_node_control_init(&c);
    oc_node_control_click(&c, &s, &expected, 1, t);
    oc_node_control_tick(&c, &s, t + OC_NODE_STOP_LIMIT_S + 1UL);
    CHECK(view_of(&c, &s).reason == OC_NODE_REASON_STOP_TIMEOUT);
    /* Missing programs: no action, an explanation instead. */
    oc_node_control_init(&c);
    snap(&s, OC_NODE_STATE_ABSENT, "", 0U);
    CHECK(oc_node_control_click(&c, &s, &expected, 0, t) == OC_NODE_ACTION_NONE);
    CHECK(c.phase == OC_NODE_PHASE_IDLE && view_of(&c, &s).reason == OC_NODE_REASON_PROGRAM_MISSING);
    /* The script could not be executed. */
    oc_node_control_init(&c);
    CHECK(oc_node_control_click(&c, &s, &expected, 1, t) == OC_NODE_ACTION_START);
    oc_node_control_launch_failed(&c);
    CHECK(c.phase == OC_NODE_PHASE_IDLE && view_of(&c, &s).reason == OC_NODE_REASON_LAUNCH_FAILED);
    /* A click while the node itself is logging in does nothing. */
    oc_node_control_init(&c);
    snap(&s, OC_NODE_STATE_CONNECTING, "gateway.local", 18789U);
    CHECK(oc_node_control_click(&c, &s, &expected, 1, t) == OC_NODE_ACTION_NONE);
}

static void test_text(void)
{
    oc_node_status_snapshot s;
    oc_node_view v;
    char text[160];
    char tiny[8];
    snap(&s, OC_NODE_STATE_ONLINE, "gateway.local", 18789U);
    v.color = OC_NODE_LED_GREEN;
    v.blink = 0;
    v.reason = OC_NODE_REASON_ONLINE;
    oc_node_status_text(text, sizeof(text), &v, &s);
    CHECK(strcmp(text, "Node: connected and signed in; click stops it (gateway.local:18789)") == 0);
    v.reason = OC_NODE_REASON_ABSENT;
    oc_node_status_text(text, sizeof(text), &v, &s);
    CHECK(strcmp(text, "Node: not running; click starts it") == 0);
    oc_node_status_text(tiny, sizeof(tiny), &v, &s);
    CHECK(strlen(tiny) == sizeof(tiny) - 1U);
    s.port = 0U;
    v.reason = OC_NODE_REASON_OTHER_GATEWAY;
    oc_node_status_text(text, sizeof(text), &v, &s);
    CHECK(strstr(text, "(gateway.local:0)") != NULL);
}

/* 0.9.13: the chat sends CTRL-F only to a node that follows the name. */
static void test_follows_device_name(void)
{
    oc_node_status_snapshot s;
    snap(&s, OC_NODE_STATE_ONLINE, "gateway.local", 18789U);
    strcpy(s.version, "0.9.13");
    CHECK(oc_node_follows_device_name(&s));
    strcpy(s.version, "0.9.12");
    CHECK(!oc_node_follows_device_name(&s));
    strcpy(s.version, "0.9.2");
    CHECK(!oc_node_follows_device_name(&s));
    strcpy(s.version, "0.9.100");
    CHECK(oc_node_follows_device_name(&s));
    strcpy(s.version, "0.10");
    CHECK(oc_node_follows_device_name(&s));
    strcpy(s.version, "1.0.0");
    CHECK(oc_node_follows_device_name(&s));
    strcpy(s.version, "0.9.13-test");
    CHECK(oc_node_follows_device_name(&s));
    strcpy(s.version, "0.8.20");
    CHECK(!oc_node_follows_device_name(&s));
    strcpy(s.version, "");
    CHECK(!oc_node_follows_device_name(&s));
    strcpy(s.version, "x.y");
    CHECK(!oc_node_follows_device_name(&s));
    strcpy(s.version, "0");
    CHECK(!oc_node_follows_device_name(&s));
    /* Any running state of a new node qualifies; no node or an old one not. */
    strcpy(s.version, "0.9.13");
    s.state = OC_NODE_STATE_OFFLINE;
    CHECK(oc_node_follows_device_name(&s));
    s.state = OC_NODE_STATE_CONNECTING;
    CHECK(oc_node_follows_device_name(&s));
    s.state = OC_NODE_STATE_UNKNOWN;
    CHECK(!oc_node_follows_device_name(&s));
    s.state = OC_NODE_STATE_ABSENT;
    CHECK(!oc_node_follows_device_name(&s));
    /* An unterminated version field is read bounded. */
    s.state = OC_NODE_STATE_ONLINE;
    memset(s.version, '9', sizeof(s.version));
    CHECK(!oc_node_follows_device_name(&s));
    CHECK(!oc_node_follows_device_name(NULL));
}

/* #113: the 32-bit wrap of the 1/50 s DateStamp count, 2026-12-30
 * 16:43:46.56 Amiga local time = ds_Days 17895, ds_Minute 1003, ds_Tick
 * 2328 (18 * 2^32 ticks since 1978). Seconds `offset` from 16:43:46. */
static unsigned long wrap_seconds(long offset)
{
    long second = 46L + offset; /* within minute 1003 of day 17895 */
    long minute = 1003L;
    long day = 17895L;
    while (second < 0L) { second += 60L; minute--; }
    while (second >= 60L) { second -= 60L; minute++; }
    while (minute < 0L) { minute += 1440L; day--; }
    while (minute >= 1440L) { minute -= 1440L; day++; }
    /* .56 s into the second, as at the wrap itself */
    return oc_node_clock_seconds((unsigned long)day, (unsigned long)minute,
        (unsigned long)second * 50UL + 28UL);
}

/* Stop at `start` (seconds from the wrap), then one tick per real second
 * read from the clock; from the 5th second on the clock may be set back
 * by `step_back` seconds. */
static void stop_and_watch(long start, long step_back, unsigned int *timeout_after)
{
    oc_node_control c;
    oc_node_status_snapshot s;
    unsigned int i;
    oc_node_control_init(&c);
    snap(&s, OC_NODE_STATE_ONLINE, "gateway.local", 18789U);
    CHECK(oc_node_control_click(&c, &s, &expected, 1, wrap_seconds(start)) == OC_NODE_ACTION_STOP);
    snap(&s, OC_NODE_STATE_STOPPING, "gateway.local", 18789U);
    *timeout_after = 0U;
    /* One tick per real second; after 5 s the clock may be set back. */
    for (i = 1U; i <= 120U; i++) {
        long now = start + (long)i;
        if (i >= 5U) now -= step_back;
        (void)oc_node_control_tick(&c, &s, wrap_seconds(now));
        if (c.phase == OC_NODE_PHASE_IDLE) {
            CHECK(c.has_result && c.result == OC_NODE_REASON_STOP_TIMEOUT);
            *timeout_after = i;
            return;
        }
    }
}

static void test_clock_wrap(void)
{
    unsigned long before = wrap_seconds(-1L);
    unsigned long at = wrap_seconds(0L);
    unsigned int after;
    oc_node_control c;
    oc_node_status_snapshot s;
    unsigned long start;
    /* Raw tick arithmetic, as 1.0.23 did it: the count wraps exactly here. */
    CHECK((unsigned long)((17895UL * 4320000UL + 1003UL * 3000UL + 2327UL) & 0xFFFFFFFFUL) == 0xFFFFFFFFUL);
    CHECK((unsigned long)((17895UL * 4320000UL + 1003UL * 3000UL + 2328UL) & 0xFFFFFFFFUL) == 0UL);
    /* The seconds base runs on through it. */
    CHECK(at == before + 1UL);
    CHECK(wrap_seconds(86400L) == at + 86400UL);
    CHECK(oc_node_clock_seconds(0UL, 0UL, 49UL) == 0UL && oc_node_clock_seconds(0UL, 0UL, 50UL) == 1UL);
    CHECK(oc_node_clock_seconds(1UL, 1UL, 50UL) == 86461UL);

    /* Stop 10 s before the wrap: the LED gives up after 31 s, not never. */
    stop_and_watch(-10L, 0L, &after);
    CHECK(after == (unsigned int)OC_NODE_STOP_LIMIT_S + 1U);
    /* An ordinary day, for comparison: the same. */
    stop_and_watch(-30L * 86400L, 0L, &after);
    CHECK(after == (unsigned int)OC_NODE_STOP_LIMIT_S + 1U);
    /* Stop 1 s before, checked a day later in one go. */
    oc_node_control_init(&c);
    snap(&s, OC_NODE_STATE_ONLINE, "gateway.local", 18789U);
    start = wrap_seconds(-1L);
    (void)oc_node_control_click(&c, &s, &expected, 1, start);
    snap(&s, OC_NODE_STATE_STOPPING, "gateway.local", 18789U);
    (void)oc_node_control_tick(&c, &s, wrap_seconds(86400L));
    CHECK(c.phase == OC_NODE_PHASE_IDLE && c.result == OC_NODE_REASON_STOP_TIMEOUT);
    /* Not too early either: 30 s across the wrap is still within the limit. */
    oc_node_control_init(&c);
    snap(&s, OC_NODE_STATE_ONLINE, "gateway.local", 18789U);
    start = wrap_seconds(-15L);
    (void)oc_node_control_click(&c, &s, &expected, 1, start);
    snap(&s, OC_NODE_STATE_STOPPING, "gateway.local", 18789U);
    (void)oc_node_control_tick(&c, &s, wrap_seconds(15L));
    CHECK(c.phase == OC_NODE_PHASE_STOPPING);
    (void)oc_node_control_tick(&c, &s, wrap_seconds(16L));
    CHECK(c.phase == OC_NODE_PHASE_IDLE && c.result == OC_NODE_REASON_STOP_TIMEOUT);
    /* Start across the wrap: a node that never appears fails after 15 s. */
    oc_node_control_init(&c);
    snap(&s, OC_NODE_STATE_ABSENT, "", 0U);
    start = wrap_seconds(-5L);
    CHECK(oc_node_control_click(&c, &s, &expected, 1, start) == OC_NODE_ACTION_START);
    (void)oc_node_control_tick(&c, &s, wrap_seconds(10L));
    CHECK(c.phase == OC_NODE_PHASE_STARTING);
    (void)oc_node_control_tick(&c, &s, wrap_seconds(11L));
    CHECK(c.phase == OC_NODE_PHASE_IDLE && c.result == OC_NODE_REASON_START_FAILED);

    /* The clock set back by an hour while stopping: the limit still ends
     * in real time (here 30 s after the jump), it does not stand still
     * for the hour. */
    stop_and_watch(-30L * 86400L, 3600L, &after);
    CHECK(after != 0U && after <= 5U + (unsigned int)OC_NODE_STOP_LIMIT_S + 1U);
    /* Set back across the wrap itself (from 7 s after to before it). */
    stop_and_watch(2L, 3600L, &after);
    CHECK(after != 0U && after <= 5U + (unsigned int)OC_NODE_STOP_LIMIT_S + 1U);
}

int main(void)
{
    expected.host = "GATEWAY.local";
    expected.port = 18789U;
    expected.secure = 0;
    test_colors();
    test_start_from_absent();
    test_green_click_stops_without_restart();
    test_red_click_restarts_running();
    test_failures();
    test_text();
    test_follows_device_name();
    test_clock_wrap();
    if (failures != 0U) {
        printf("test_node_status: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_node_status: %u checks passed\n", checks);
    return 0;
}
