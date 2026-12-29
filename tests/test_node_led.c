#include <stdio.h>
#include <string.h>

#include "openclaw/oc_node_led.h"

/*
 * Characterization of the node LED as node_led_pens, node_led_show,
 * node_led_update, arm_led_timer and node_launch in src/openclaw_app.c
 * drew and polled it inline up to 0.9.18: pen choice per colour and blink
 * phase, the text fallback for palettes without distinct pens, when the
 * status line hears about a change, the poll interval and the command
 * line of a node script, including its length limit.
 */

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

static oc_node_led_pens distinct_pens(void)
{
    oc_node_led_pens pens;
    pens.color[OC_NODE_LED_RED] = 4UL;
    pens.color[OC_NODE_LED_GREEN] = 5UL;
    pens.color[OC_NODE_LED_YELLOW] = 6UL;
    pens.off = 0UL;
    return pens;
}

static oc_node_view view_of(oc_node_led_color color, int blink, oc_node_reason reason)
{
    oc_node_view view;
    view.color = color;
    view.blink = blink;
    view.reason = reason;
    return view;
}

static void test_colours(void)
{
    unsigned long c[3];
    CHECK(oc_node_led_rgb(OC_NODE_LED_RED) == 0xD02020UL);
    CHECK(oc_node_led_rgb(OC_NODE_LED_GREEN) == 0x20B020UL);
    CHECK(oc_node_led_rgb(OC_NODE_LED_YELLOW) == 0xE8C800UL);
    CHECK(oc_node_led_rgb((oc_node_led_color)3) == 0UL);
    oc_node_led_rgb32(0xD02020UL, c);
    CHECK(c[0] == 0xD0D0D0D0UL && c[1] == 0x20202020UL && c[2] == 0x20202020UL);
    oc_node_led_rgb32(0xE8C800UL, c);
    CHECK(c[0] == 0xE8E8E8E8UL && c[1] == 0xC8C8C8C8UL && c[2] == 0UL);
    /* Bits above 0xFFFFFF are ignored. */
    oc_node_led_rgb32(0xFF000001UL, c);
    CHECK(c[0] == 0UL && c[1] == 0UL && c[2] == 0x01010101UL);
    oc_node_led_rgb32(0xFFFFFFUL, c);
    CHECK(c[0] == 0xFFFFFFFFUL && c[1] == 0xFFFFFFFFUL && c[2] == 0xFFFFFFFFUL);
}

static void test_face_distinct(void)
{
    oc_node_led_pens pens;
    oc_node_led_face face;
    oc_node_view view;
    pens = distinct_pens();
    CHECK(!oc_node_led_pens_ambiguous(&pens));
    view = view_of(OC_NODE_LED_GREEN, 0, OC_NODE_REASON_ONLINE);
    oc_node_led_face_for(&pens, &view, 1, &face);
    CHECK(face.pen == 5UL && strcmp(face.label, "  ") == 0);
    /* A steady LED ignores the blink phase. */
    oc_node_led_face_for(&pens, &view, 0, &face);
    CHECK(face.pen == 5UL && strcmp(face.label, "  ") == 0);
    view = view_of(OC_NODE_LED_RED, 0, OC_NODE_REASON_ABSENT);
    oc_node_led_face_for(&pens, &view, 1, &face);
    CHECK(face.pen == 4UL);
    /* Blinking is always yellow against the background, whatever colour. */
    view = view_of(OC_NODE_LED_GREEN, 1, OC_NODE_REASON_STARTING);
    oc_node_led_face_for(&pens, &view, 1, &face);
    CHECK(face.pen == 6UL && strcmp(face.label, "  ") == 0);
    oc_node_led_face_for(&pens, &view, 0, &face);
    CHECK(face.pen == 0UL && strcmp(face.label, "  ") == 0);
}

static void test_face_ambiguous(void)
{
    oc_node_led_pens pens;
    oc_node_led_face face;
    oc_node_led_face again;
    oc_node_view view;
    /* Each coincidence alone switches the text labels on. */
    pens = distinct_pens();
    pens.color[OC_NODE_LED_GREEN] = pens.color[OC_NODE_LED_RED];
    CHECK(oc_node_led_pens_ambiguous(&pens));
    pens = distinct_pens();
    pens.color[OC_NODE_LED_YELLOW] = pens.color[OC_NODE_LED_RED];
    CHECK(oc_node_led_pens_ambiguous(&pens));
    pens = distinct_pens();
    pens.color[OC_NODE_LED_YELLOW] = pens.color[OC_NODE_LED_GREEN];
    CHECK(oc_node_led_pens_ambiguous(&pens));
    pens = distinct_pens();
    pens.color[OC_NODE_LED_YELLOW] = pens.off;
    CHECK(oc_node_led_pens_ambiguous(&pens));
    /* Red equal to the background alone is not ambiguous (only yellow
     * blinks against it). */
    pens = distinct_pens();
    pens.color[OC_NODE_LED_RED] = pens.off;
    CHECK(!oc_node_led_pens_ambiguous(&pens));
    /* A 2-colour screen: every LED pen falls back to the same pen. */
    pens.color[0] = pens.color[1] = pens.color[2] = 1UL;
    pens.off = 0UL;
    view = view_of(OC_NODE_LED_RED, 0, OC_NODE_REASON_ABSENT);
    oc_node_led_face_for(&pens, &view, 1, &face);
    CHECK(face.pen == 1UL && strcmp(face.label, "-") == 0);
    view = view_of(OC_NODE_LED_GREEN, 0, OC_NODE_REASON_ONLINE);
    oc_node_led_face_for(&pens, &view, 0, &face);
    CHECK(strcmp(face.label, "+") == 0);
    /* Blinking: the label is the view's colour while on, blank while off. */
    view = view_of(OC_NODE_LED_YELLOW, 1, OC_NODE_REASON_CONNECTING);
    oc_node_led_face_for(&pens, &view, 1, &face);
    CHECK(face.pen == 1UL && strcmp(face.label, "...") == 0);
    oc_node_led_face_for(&pens, &view, 0, &face);
    CHECK(face.pen == 0UL && strcmp(face.label, "  ") == 0);
    view = view_of(OC_NODE_LED_RED, 1, OC_NODE_REASON_STOPPING);
    oc_node_led_face_for(&pens, &view, 1, &face);
    CHECK(strcmp(face.label, "-") == 0);
    /* Labels are static: the same face compares equal by address, which
     * is how the window skips redrawing an unchanged button. */
    oc_node_led_face_for(&pens, &view, 1, &again);
    CHECK(face.label == again.label && face.pen == again.pen);
}

static void test_changes(void)
{
    oc_node_view a;
    oc_node_view b;
    a = view_of(OC_NODE_LED_GREEN, 0, OC_NODE_REASON_ONLINE);
    b = a;
    CHECK(oc_node_led_view_changed(0, &a, &b));
    CHECK(!oc_node_led_view_changed(1, &a, &b));
    b.color = OC_NODE_LED_RED;
    CHECK(oc_node_led_view_changed(1, &a, &b));
    b = a;
    b.blink = 1;
    CHECK(oc_node_led_view_changed(1, &a, &b));
    b = a;
    b.reason = OC_NODE_REASON_OTHER_GATEWAY;
    CHECK(oc_node_led_view_changed(1, &a, &b));

    CHECK(oc_node_led_next_blink(0, 0) == 1);
    CHECK(oc_node_led_next_blink(0, 1) == 1);
    CHECK(oc_node_led_next_blink(1, 1) == 0);
    CHECK(oc_node_led_next_blink(1, 0) == 1);
    /* Any nonzero phase counts as on. */
    CHECK(oc_node_led_next_blink(1, 7) == 0);
}

static void test_timing(void)
{
    unsigned long seconds;
    unsigned long micros;
    CHECK(oc_node_led_interval(0, OC_NODE_PHASE_IDLE) == 50UL);
    CHECK(oc_node_led_interval(1, OC_NODE_PHASE_IDLE) == 25UL);
    CHECK(oc_node_led_interval(0, OC_NODE_PHASE_STARTING) == 25UL);
    CHECK(oc_node_led_interval(0, OC_NODE_PHASE_STOPPING) == 25UL);
    CHECK(oc_node_led_interval(0, OC_NODE_PHASE_RESTART_STOPPING) == 25UL);

    CHECK(!oc_node_led_announce(0, OC_NODE_PHASE_STARTING, 0UL, 1000UL));
    CHECK(oc_node_led_announce(1, OC_NODE_PHASE_STARTING, 5000UL, 0UL));
    CHECK(oc_node_led_announce(1, OC_NODE_PHASE_IDLE, 179UL, 180UL));
    /* The window closes at announce_until itself. */
    CHECK(!oc_node_led_announce(1, OC_NODE_PHASE_IDLE, 180UL, 180UL));
    CHECK(!oc_node_led_announce(1, OC_NODE_PHASE_IDLE, 0UL, 0UL));
    CHECK(OC_NODE_LED_ANNOUNCE_S == 180UL);

    oc_node_led_timeval(25UL, &seconds, &micros);
    CHECK(seconds == 0UL && micros == 500000UL);
    oc_node_led_timeval(50UL, &seconds, &micros);
    CHECK(seconds == 1UL && micros == 0UL);
    oc_node_led_timeval(0UL, &seconds, &micros);
    CHECK(seconds == 0UL && micros == 0UL);
    oc_node_led_timeval(149UL, &seconds, &micros);
    CHECK(seconds == 2UL && micros == 980000UL);
}

static void test_command(void)
{
    char command[OC_NODE_LED_COMMAND_CAPACITY];
    char script[OC_NODE_LED_COMMAND_CAPACITY + 8U];
    CHECK(oc_node_led_command("Work:OpenClaw/Start-OpenClawNode", command, sizeof(command)));
    CHECK(strcmp(command, "Execute \"Work:OpenClaw/Start-OpenClawNode\"") == 0);
    /* Spaces in the drawer name are kept inside the quotes. */
    CHECK(oc_node_led_command("Work:Open Claw/Stop-OpenClawNode", command, sizeof(command)));
    CHECK(strcmp(command, "Execute \"Work:Open Claw/Stop-OpenClawNode\"") == 0);
    strcpy(command, "untouched");
    CHECK(!oc_node_led_command("", command, sizeof(command)));
    CHECK(!oc_node_led_command(NULL, command, sizeof(command)));
    CHECK(strcmp(command, "untouched") == 0);
    /* 589 characters is the longest script name that fits 600 bytes:
     * "Execute \"" (9) + name + "\"" (1) + terminator. */
    memset(script, 'a', 589U);
    script[589] = '\0';
    CHECK(oc_node_led_command(script, command, sizeof(command)));
    CHECK(strlen(command) == 599U && command[597] == 'a' && command[598] == '"');
    script[589] = 'a';
    script[590] = '\0';
    strcpy(command, "untouched");
    CHECK(!oc_node_led_command(script, command, sizeof(command)));
    CHECK(strcmp(command, "untouched") == 0);
    CHECK(!oc_node_led_command("x", command, 11U));
    CHECK(oc_node_led_command("x", command, 12U));
    CHECK(strcmp(command, "Execute \"x\"") == 0);
}

/* B-W7 (1.0.20): a click explains the LED, an update announces it, but
 * neither over a running chat command's status. */
static void test_tells(void)
{
    CHECK(oc_node_led_tells(2, 0) == 1);
    CHECK(oc_node_led_tells(1, 0) == 1);
    CHECK(oc_node_led_tells(3, 0) == 1);
    CHECK(oc_node_led_tells(0, 0) == 0);
    CHECK(oc_node_led_tells(2, 1) == 0);
    CHECK(oc_node_led_tells(3, 1) == 0);
    CHECK(oc_node_led_tells(1, 1) == 0);
}

int main(void)
{
    test_colours();
    test_tells();
    test_face_distinct();
    test_face_ambiguous();
    test_changes();
    test_timing();
    test_command();
    if (failures != 0U) {
        printf("test_node_led: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_node_led: all %u checks passed\n", checks);
    return 0;
}
