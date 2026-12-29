#include <stdio.h>
#include <string.h>

#include <devices/timer.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <exec/memory.h>
#include <exec/ports.h>
#include <exec/tasks.h>
#include <gadgets/button.h>
#include <graphics/view.h>
#include <intuition/gadgetclass.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>

#include "openclaw/oc_chat_amiga.h"
#include "openclaw/oc_node_led_amiga.h"
#include "openclaw/oc_node_status_amiga.h"

/* Seconds on the DateStamp clock, the node control's time base (#113:
 * in seconds, not via the 1/50 s count that jumps in 32 bits). */
static unsigned long led_now(void)
{
    struct DateStamp stamp;
    DateStamp(&stamp);
    return oc_node_clock_seconds((unsigned long)stamp.ds_Days, (unsigned long)stamp.ds_Minute,
        (unsigned long)stamp.ds_Tick);
}

static void copy_path(char *output, const char *input)
{
    size_t length;
    if (input == NULL) input = "";
    length = strlen(input);
    if (length >= OC_NODE_LED_PATH_CAPACITY) length = OC_NODE_LED_PATH_CAPACITY - 1U;
    memcpy(output, input, length);
    output[length] = '\0';
}

static int file_exists(const char *path)
{
    BPTR lock;
    if (path == NULL || path[0] == '\0') return 0;
    lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (lock == (BPTR)0) return 0;
    UnLock(lock);
    return 1;
}

void oc_node_led_init(oc_node_led_amiga *led)
{
    oc_node_control_init(&led->control);
    oc_node_snapshot_absent(&led->snapshot);
}

void oc_node_led_set_program(oc_node_led_amiga *led, oc_node_led_program which,
    const char *path)
{
    if ((unsigned int)which >= (unsigned int)OC_NODE_LED_PROGRAMS) return;
    copy_path(led->programs[which], path);
}

void oc_node_led_set_marker(oc_node_led_amiga *led, const char *path)
{
    copy_path(led->marker, path);
}

int oc_node_led_open_timer(oc_node_led_amiga *led)
{
    led->timer_port = CreateMsgPort();
    if (led->timer_port != NULL)
        led->timer_request = (struct timerequest *)CreateIORequest(led->timer_port,
            sizeof(struct timerequest));
    if (led->timer_request != NULL &&
        OpenDevice((STRPTR)TIMERNAME, UNIT_VBLANK, (struct IORequest *)led->timer_request, 0UL) == 0)
        led->timer_open = 1;
    return led->timer_open;
}

void oc_node_led_cancel_timer(oc_node_led_amiga *led)
{
    if (!led->timer_pending) return;
    if (!CheckIO((struct IORequest *)led->timer_request))
        AbortIO((struct IORequest *)led->timer_request);
    (void)WaitIO((struct IORequest *)led->timer_request);
    led->timer_pending = 0;
}

void oc_node_led_close_timer(oc_node_led_amiga *led)
{
    oc_node_led_cancel_timer(led);
    if (led->timer_open) CloseDevice((struct IORequest *)led->timer_request);
    if (led->timer_request != NULL) DeleteIORequest((struct IORequest *)led->timer_request);
    if (led->timer_port != NULL) DeleteMsgPort(led->timer_port);
    led->timer_open = 0;
    led->timer_request = NULL;
    led->timer_port = NULL;
}

int oc_node_led_has_timer(const oc_node_led_amiga *led)
{
    return led->timer_open;
}

ULONG oc_node_led_sigmask(const oc_node_led_amiga *led)
{
    return led->timer_open ? 1UL << led->timer_port->mp_SigBit : 0UL;
}

int oc_node_led_timer_due(oc_node_led_amiga *led)
{
    if (led->timer_pending && GetMsg(led->timer_port) != NULL)
        led->timer_pending = 0;
    return !led->timer_pending;
}

static void arm_timer(oc_node_led_amiga *led, unsigned long ticks)
{
    unsigned long seconds;
    unsigned long micros;
    if (!led->timer_open || led->timer_pending) return;
    oc_node_led_timeval(ticks, &seconds, &micros);
    led->timer_request->tr_node.io_Command = TR_ADDREQUEST;
    led->timer_request->tr_time.tv_secs = seconds;
    led->timer_request->tr_time.tv_micro = micros;
    SendIO((struct IORequest *)led->timer_request);
    led->timer_pending = 1;
}

void oc_node_led_obtain_pens(oc_node_led_amiga *led, struct Screen *screen)
{
    struct DrawInfo *draw_info;
    ULONG fallback;
    unsigned int i;
    unsigned long rgb[3];
    struct TagItem tags[2];
    if (led->pen_screen != NULL || screen == NULL) return;
    fallback = 1UL;
    led->pens.off = 0UL;
    draw_info = GetScreenDrawInfo(screen);
    if (draw_info != NULL) {
        fallback = draw_info->dri_Pens[FILLPEN];
        led->pens.off = draw_info->dri_Pens[BACKGROUNDPEN];
        FreeScreenDrawInfo(screen, draw_info);
    }
    tags[0].ti_Tag = OBP_Precision;
    tags[0].ti_Data = PRECISION_GUI;
    tags[1].ti_Tag = TAG_END;
    tags[1].ti_Data = 0UL;
    for (i = 0U; i < 3U; i++) {
        oc_node_led_rgb32(oc_node_led_rgb((oc_node_led_color)i), rgb);
        led->pens.color[i] = fallback;
        led->pens_obtained[i] = ObtainBestPenA(screen->ViewPort.ColorMap,
            rgb[0], rgb[1], rgb[2], tags);
        if (led->pens_obtained[i] >= 0L)
            led->pens.color[i] = (ULONG)led->pens_obtained[i];
    }
    led->pen_screen = screen;
    led->pen_shown = ~0UL;
    led->label_shown = NULL;
}

void oc_node_led_release_pens(oc_node_led_amiga *led)
{
    unsigned int i;
    if (led->pen_screen == NULL) return;
    for (i = 0U; i < 3U; i++) {
        if (led->pens_obtained[i] >= 0L)
            ReleasePen(led->pen_screen->ViewPort.ColorMap, (ULONG)led->pens_obtained[i]);
        led->pens_obtained[i] = -1L;
    }
    led->pen_screen = NULL;
}

ULONG oc_node_led_initial_pen(const oc_node_led_amiga *led)
{
    return led->pens.color[OC_NODE_LED_RED];
}

static void show(oc_node_led_amiga *led, struct Window *window, struct Gadget *button)
{
    oc_node_led_face face;
    if (window == NULL || led->pen_screen == NULL || !led->view_valid) return;
    oc_node_led_face_for(&led->pens, &led->view, led->blink_on, &face);
    if (face.pen == led->pen_shown && face.label == led->label_shown) return;
    led->pen_shown = face.pen;
    led->label_shown = face.label;
    if (SetGadgetAttrs(button, window, NULL,
            BUTTON_BackgroundPen, face.pen, GA_Text, face.label, TAG_END))
        RefreshGList(button, window, NULL, 1L);
}

void oc_node_led_redraw(oc_node_led_amiga *led, struct Window *window,
    struct Gadget *button)
{
    led->pen_shown = ~0UL;
    led->label_shown = NULL;
    show(led, window, button);
}

static void write_marker(oc_node_led_amiga *led)
{
    FILE *marker;
    if (led->marker[0] == '\0') return;
    oc_chat_amiga_files_obtain();
    marker = fopen(led->marker, led->marker_written ? "r+b" : "wb");
    if (marker != NULL) {
        (void)fseek(marker, 0L, SEEK_END);
        led->marker_written = 1;
        fprintf(marker, "NODE color=%d blink=%d reason=%d state=%d end=%d gen=%lu sessions=%lu "
            "phase=%d starts=%lu stops=%lu host=%s port=%u %s\n",
            (int)led->view.color, led->view.blink, (int)led->view.reason,
            (int)led->snapshot.state, (int)led->snapshot.last_end,
            led->snapshot.generation, led->snapshot.sessions,
            (int)led->control.phase, led->control.starts, led->control.stops,
            led->snapshot.host, led->snapshot.port, led->text);
        fclose(marker);
    }
    oc_chat_amiga_files_release();
}

/*
 * Runs one of the installed node scripts (Start-/Stop-OpenClawNode) as an
 * asynchronous command with NIL: streams; the window never waits for it.
 * OpenClawStart refuses a second node instance.
 */
static int launch(const char *script)
{
    char command[OC_NODE_LED_COMMAND_CAPACITY];
    BPTR input;
    BPTR output;
    LONG result;
    if (script == NULL || script[0] == '\0' || !file_exists(script)) return 0;
    if (!oc_node_led_command(script, command, sizeof(command))) return 0;
    /* An asynchronous command owns both streams and closes them at exit. */
    input = Open((CONST_STRPTR)"NIL:", MODE_OLDFILE);
    output = Open((CONST_STRPTR)"NIL:", MODE_NEWFILE);
    if (input == (BPTR)0 || output == (BPTR)0) {
        if (input != (BPTR)0) Close(input);
        if (output != (BPTR)0) Close(output);
        return 0;
    }
    result = SystemTags((CONST_STRPTR)command,
        SYS_Input, (ULONG)input,
        SYS_Output, (ULONG)output,
        SYS_Asynch, TRUE,
        NP_StackSize, 16384UL,
        TAG_DONE);
    if (result == -1L) {
        Close(input);
        Close(output);
        return 0;
    }
    return 1;
}

/* The scripts and programs a start or stop needs, in the program drawer. */
static int programs_ok(const oc_node_led_amiga *led)
{
    return file_exists(led->programs[OC_NODE_LED_START_SCRIPT]) &&
        file_exists(led->programs[OC_NODE_LED_STOP_SCRIPT]) &&
        file_exists(led->programs[OC_NODE_LED_LAUNCHER]) &&
        file_exists(led->programs[OC_NODE_LED_NODE]);
}

static void launch_action(oc_node_led_amiga *led, oc_node_action action)
{
    const char *script;
    if (action == OC_NODE_ACTION_NONE) return;
    script = action == OC_NODE_ACTION_START ? led->programs[OC_NODE_LED_START_SCRIPT]
        : led->programs[OC_NODE_LED_STOP_SCRIPT];
    if (!launch(script)) oc_node_control_launch_failed(&led->control);
}

int oc_node_led_update(oc_node_led_amiga *led, struct Window *window,
    struct Gadget *button, const oc_node_expected *expected)
{
    oc_node_view view;
    oc_node_action action;
    unsigned long now;
    int changed;
    int announce;
    now = led_now();
    oc_node_status_read(&led->snapshot);
    action = oc_node_control_tick(&led->control, &led->snapshot, now);
    launch_action(led, action);
    view = oc_node_view_for(&led->control, &led->snapshot, expected);
    changed = oc_node_led_view_changed(led->view_valid, &led->view, &view);
    led->view = view;
    led->view_valid = 1;
    led->blink_on = oc_node_led_next_blink(view.blink, led->blink_on);
    show(led, window, button);
    announce = 0;
    if (changed) {
        oc_node_status_text(led->text, sizeof(led->text), &view, &led->snapshot);
        write_marker(led);
        announce = oc_node_led_announce(changed, led->control.phase, now,
            led->announce_until);
    }
    arm_timer(led, oc_node_led_interval(view.blink, led->control.phase));
    return announce ? OC_NODE_LED_ANNOUNCE : 0;
}

int oc_node_led_click(oc_node_led_amiga *led, struct Window *window,
    struct Gadget *button, const oc_node_expected *expected, int need_identity)
{
    oc_node_action action;
    unsigned long now;
    now = led_now();
    oc_node_status_read(&led->snapshot);
    led->announce_until = now + OC_NODE_LED_ANNOUNCE_S;
    if (need_identity && led->snapshot.state == OC_NODE_STATE_ABSENT) {
        oc_node_view view;
        view.color = OC_NODE_LED_RED;
        view.blink = 0;
        view.reason = OC_NODE_REASON_NO_IDENTITY;
        oc_node_status_text(led->text, sizeof(led->text), &view, &led->snapshot);
        return OC_NODE_LED_EXPLAIN;
    }
    action = oc_node_control_click(&led->control, &led->snapshot, expected,
        programs_ok(led), now);
    launch_action(led, action);
    oc_node_led_cancel_timer(led);
    /* The click always explains the LED, also when nothing was started. */
    return oc_node_led_update(led, window, button, expected) | OC_NODE_LED_EXPLAIN;
}

const char *oc_node_led_text(const oc_node_led_amiga *led)
{
    return led->text;
}

int oc_node_led_start_node(const oc_node_led_amiga *led)
{
    if (led->programs[OC_NODE_LED_START_SCRIPT][0] == '\0') return 0;
    return launch(led->programs[OC_NODE_LED_START_SCRIPT]);
}

int oc_node_notify_name(void)
{
    oc_node_status_snapshot snapshot;
    struct Task *task;
    oc_node_status_read(&snapshot);
    if (!oc_node_follows_device_name(&snapshot)) return 0;
    /* Under Forbid the task cannot exit between FindTask and Signal. */
    Forbid();
    task = FindTask((CONST_STRPTR)OC_NODE_PROCESS_NAME);
    if (task != NULL) Signal(task, SIGBREAKF_CTRL_F);
    Permit();
    return task != NULL;
}
