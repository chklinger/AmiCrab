#ifndef OPENCLAW_OC_NODE_LED_H
#define OPENCLAW_OC_NODE_LED_H

#include <stddef.h>

#include "openclaw/oc_node_status.h"

/*
 * Platform-free rules of the node LED before "Senden" (the button that
 * shows and starts/stops the local node). oc_node_status.h decides what
 * the node's state means (colour, blink, reason); this decides how the
 * LED button presents it and how often it is polled. The Amiga side
 * (oc_node_led_amiga.c) owns pens, timer and gadget and carries out what
 * these functions return; tests/test_node_led.c pins the rules.
 */

/* Blink and poll every half second during a transition, else once a
 * second (timer.device UNIT_VBLANK ticks of 1/50 s). */
#define OC_NODE_LED_FAST_TICKS 25UL
#define OC_NODE_LED_SLOW_TICKS 50UL
/* Node state changes reach the status line this long after a click (s). */
#define OC_NODE_LED_ANNOUNCE_S 180UL
/* "Execute \"<script>\"" of a node script, including the terminator. */
#define OC_NODE_LED_COMMAND_CAPACITY 600U

/* Pens of the three LED colours (indexed by oc_node_led_color) and the
 * button background used for the dark half of a blink. */
typedef struct oc_node_led_pens {
    unsigned long color[3];
    unsigned long off;
} oc_node_led_pens;

/* What the LED button shows: its background pen and its text. The labels
 * are static strings, so a caller may compare them by address. */
typedef struct oc_node_led_face {
    unsigned long pen;
    const char *label;
} oc_node_led_face;

/* Red, green, yellow as 0xRRGGBB: what the shared palette pens approach. */
unsigned long oc_node_led_rgb(oc_node_led_color color);

/* The 0xRRGGBB value as graphics.library's left-justified 32-bit
 * components (0xAB becomes 0xABABABAB). */
void oc_node_led_rgb32(unsigned long rgb, unsigned long components[3]);

/*
 * 1 when the pens cannot tell the colours apart (two colours share a pen,
 * or yellow equals the background so the blink would be invisible): the
 * LED then also writes "-", "+" or "..." into the button.
 */
int oc_node_led_pens_ambiguous(const oc_node_led_pens *pens);

/* The button face for a view. blink_on is the visible half of a blink;
 * a blinking LED always blinks yellow against the background. */
void oc_node_led_face_for(const oc_node_led_pens *pens, const oc_node_view *view,
    int blink_on, oc_node_led_face *face);

/* 1 when the view differs from the shown one (or none was shown yet):
 * then the status text is recomputed and the proof marker written. */
int oc_node_led_view_changed(int previous_valid, const oc_node_view *previous,
    const oc_node_view *next);

/* The next blink phase: a blinking LED toggles, a steady one is "on". */
int oc_node_led_next_blink(int blink, int blink_on);

/* Ticks until the next LED poll. */
unsigned long oc_node_led_interval(int blink, oc_node_phase phase);

/* 1 when a changed view is worth the status line: during a start/stop the
 * LED runs, or until announce_until (seconds) after a click. The caller
 * still keeps quiet while a chat command runs. */
int oc_node_led_announce(int changed, oc_node_phase phase, unsigned long now,
    unsigned long announce_until);

/* timer.device delay for ticks of 1/50 s. */
void oc_node_led_timeval(unsigned long ticks, unsigned long *seconds,
    unsigned long *micros);

/* The asynchronous command that runs a node script. 0 (output untouched)
 * for an empty script or when the command does not fit. */
int oc_node_led_command(const char *script, char *output, size_t capacity);

/*
 * B-W7 (1.0.20): 1 when the result bits of oc_node_led_update/_click
 * (`said`: OC_NODE_LED_ANNOUNCE 1, OC_NODE_LED_EXPLAIN 2 in
 * oc_node_led_amiga.h) put the LED's text on the status line. Never while
 * a chat command runs (`busy`): the command's own status stays.
 */
int oc_node_led_tells(int said, int busy);

#endif
