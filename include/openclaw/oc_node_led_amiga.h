#ifndef OPENCLAW_OC_NODE_LED_AMIGA_H
#define OPENCLAW_OC_NODE_LED_AMIGA_H

#include <exec/types.h>
#include <devices/timer.h>
#include <exec/ports.h>
#include <intuition/intuition.h>

#include "openclaw/oc_node_led.h"
#include "openclaw/oc_node_status.h"

/*
 * The node LED before "Senden": it shows the local node's own published
 * status (oc_node_status_amiga.h) and starts or stops the node through the
 * installed Start-/Stop-OpenClawNode scripts.
 *
 * Resources and who owns them:
 *  - the LED timer (its own MsgPort and timer.device request, independent
 *    of the window's live-reply timer): opened by oc_node_led_open_timer,
 *    closed by oc_node_led_close_timer, which also ends a pending request;
 *  - three shared palette pens: obtained on a screen by
 *    oc_node_led_obtain_pens and released on that same screen by
 *    oc_node_led_release_pens, before the screen closes or unlocks;
 *  - nothing else: the window and the LED button stay the caller's and are
 *    passed to every call that draws (NULL window: nothing is drawn).
 *
 * The status line stays the caller's too: oc_node_led_update and
 * oc_node_led_click only say when oc_node_led_text should be shown.
 * The fields are private to src/oc_node_led_amiga.c; the struct is public
 * so that the window can embed it without an allocation.
 */

#define OC_NODE_LED_TEXT_CAPACITY 160U
#define OC_NODE_LED_PATH_CAPACITY 512U

/* The node files a start or stop needs, in the program drawer. */
typedef enum oc_node_led_program {
    OC_NODE_LED_START_SCRIPT = 0,  /* Start-OpenClawNode */
    OC_NODE_LED_STOP_SCRIPT = 1,   /* Stop-OpenClawNode */
    OC_NODE_LED_LAUNCHER = 2,      /* OpenClawStart */
    OC_NODE_LED_NODE = 3,          /* OpenClawNode */
    OC_NODE_LED_PROGRAMS = 4
} oc_node_led_program;

/* oc_node_led_update/oc_node_led_click result bits. */
#define OC_NODE_LED_ANNOUNCE 1
#define OC_NODE_LED_EXPLAIN 2

typedef struct oc_node_led_amiga {
    oc_node_control control;
    oc_node_status_snapshot snapshot;
    oc_node_view view;
    int view_valid;
    int blink_on;
    oc_node_led_pens pens;
    LONG pens_obtained[3];
    struct Screen *pen_screen;
    ULONG pen_shown;
    const char *label_shown;
    unsigned long announce_until;
    char text[OC_NODE_LED_TEXT_CAPACITY];
    char programs[OC_NODE_LED_PROGRAMS][OC_NODE_LED_PATH_CAPACITY];
    char marker[OC_NODE_LED_PATH_CAPACITY];
    int marker_written;
    struct MsgPort *timer_port;
    struct timerequest *timer_request;
    int timer_open;
    int timer_pending;
} oc_node_led_amiga;

/* No node seen yet, nothing started. The struct must be zeroed first. */
void oc_node_led_init(oc_node_led_amiga *led);

/* Program drawer files; "" leaves the LED informative only. */
void oc_node_led_set_program(oc_node_led_amiga *led, oc_node_led_program which,
    const char *path);
/* Proof hook (NODELOG=): one line per LED change. "" for none. */
void oc_node_led_set_marker(oc_node_led_amiga *led, const char *path);

/* The LED timer. Without it the LED follows the window's other wakeups
 * (call oc_node_led_update after each one). */
int oc_node_led_open_timer(oc_node_led_amiga *led);
void oc_node_led_cancel_timer(oc_node_led_amiga *led);
void oc_node_led_close_timer(oc_node_led_amiga *led);
int oc_node_led_has_timer(const oc_node_led_amiga *led);
ULONG oc_node_led_sigmask(const oc_node_led_amiga *led);
/* After the LED signal: 1 when the LED is due for oc_node_led_update. */
int oc_node_led_timer_due(oc_node_led_amiga *led);

/* Pens on the window's screen; the LED button is created with
 * oc_node_led_initial_pen. Obtaining again without a release is a no-op. */
void oc_node_led_obtain_pens(oc_node_led_amiga *led, struct Screen *screen);
void oc_node_led_release_pens(oc_node_led_amiga *led);
ULONG oc_node_led_initial_pen(const oc_node_led_amiga *led);

/* Draws the current face again (a reopened window). */
void oc_node_led_redraw(oc_node_led_amiga *led, struct Window *window,
    struct Gadget *button);

/*
 * Reads the node's status, advances a running start/stop, redraws the LED
 * and re-arms the timer. OC_NODE_LED_ANNOUNCE: the view changed while the
 * status line should hear about it (the caller still stays quiet while a
 * chat command runs).
 */
int oc_node_led_update(oc_node_led_amiga *led, struct Window *window,
    struct Gadget *button, const oc_node_expected *expected);

/*
 * A click on the LED: green stops the node, red (re)starts it, yellow
 * waits. Without an identity a missing node is only explained. Always has
 * OC_NODE_LED_EXPLAIN (show oc_node_led_text), plus OC_NODE_LED_ANNOUNCE
 * when the update it ran would have announced first.
 */
int oc_node_led_click(oc_node_led_amiga *led, struct Window *window,
    struct Gadget *button, const oc_node_expected *expected, int need_identity);

/* The explanation of the LED's current view (native charset). */
const char *oc_node_led_text(const oc_node_led_amiga *led);

/* Starts the installed node (after its first token was handed over).
 * 1 when the start script was launched; the window never waits for it. */
int oc_node_led_start_node(const oc_node_led_amiga *led);

/*
 * 0.9.13: asks the running node to re-read DEVICENAME= from its own
 * OpenClawNode.prefs (CTRL-F). Only a node whose published status says it
 * understands it is signalled. 1 when such a node was signalled.
 */
int oc_node_notify_name(void);

#endif
