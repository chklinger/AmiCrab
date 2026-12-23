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
    if (failures != 0U) {
        printf("test_node_status: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_node_status: %u checks passed\n", checks);
    return 0;
}
