#include <string.h>

#include <dos/dos.h>
#include <exec/ports.h>
#include <intuition/intuitionbase.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/intuition.h>

#include "openclaw/oc_shot_amiga.h"
#include "openclaw/oc_text.h"

/* The worker looks at its cancel flag this often while it waits (1/50 s). */
#define SHOT_WAIT_STEP_TICKS 5UL
/* Worker progress: the seconds left of the countdown. */
#define SHOT_STAGE_COUNTDOWN 1U
/* Worker progress: the screen is frozen; it may change from now on. */
#define SHOT_STAGE_FROZEN 2U
/* Worker progress: the screen is read while displayed; a cue is due. */
#define SHOT_STAGE_LIVE 3U
/* Worker progress: take the notice off the screen now. */
#define SHOT_STAGE_CLEAR 4U

static void perform(oc_shot_amiga *shot, oc_shot_step step);

static void log_line(oc_shot_amiga *shot, const char *line)
{
    if (shot->host.log != NULL) shot->host.log(shot->host.user, line);
}

/* "<what> <name>=<value>" for the proof log. */
static void log_value(oc_shot_amiga *shot, const char *what, const char *name, unsigned long value)
{
    char line[96];
    char number[12];
    if (shot->host.log == NULL) return;
    line[0] = '\0';
    strncat(line, what, sizeof(line) - 1U);
    strncat(line, " ", sizeof(line) - strlen(line) - 1U);
    strncat(line, name, sizeof(line) - strlen(line) - 1U);
    strncat(line, "=", sizeof(line) - strlen(line) - 1U);
    strncat(line, oc_text_number(number, value), sizeof(line) - strlen(line) - 1U);
    log_line(shot, line);
}

/* "<what> mode=M delay=D hide=H": the options a step uses. */
static void log_choice(oc_shot_amiga *shot, const char *what, const oc_shot_options *options,
    const char *extra, unsigned long extra_value)
{
    char line[128];
    char number[12];
    if (shot->host.log == NULL) return;
    line[0] = '\0';
    strncat(line, what, sizeof(line) - 1U);
    strncat(line, " mode=", sizeof(line) - strlen(line) - 1U);
    strncat(line, oc_text_number(number, (unsigned long)options->mode), sizeof(line) - strlen(line) - 1U);
    strncat(line, " delay=", sizeof(line) - strlen(line) - 1U);
    strncat(line, oc_text_number(number, (unsigned long)options->delay), sizeof(line) - strlen(line) - 1U);
    strncat(line, " hide=", sizeof(line) - strlen(line) - 1U);
    strncat(line, options->hide ? "1" : "0", sizeof(line) - strlen(line) - 1U);
    if (extra != NULL) {
        strncat(line, " ", sizeof(line) - strlen(line) - 1U);
        strncat(line, extra, sizeof(line) - strlen(line) - 1U);
        strncat(line, "=", sizeof(line) - strlen(line) - 1U);
        strncat(line, oc_text_number(number, extra_value), sizeof(line) - strlen(line) - 1U);
    }
    log_line(shot, line);
}

static void status_id(oc_shot_amiga *shot, unsigned long id)
{
    if (id != 0UL) shot->host.status(shot->host.user, oc_text(id));
}

static unsigned long now_ticks(void)
{
    struct DateStamp stamp;
    DateStamp(&stamp);
    return (unsigned long)stamp.ds_Days * 4320000UL + (unsigned long)stamp.ds_Minute * 3000UL +
        (unsigned long)stamp.ds_Tick;
}

/* The chat window comes back; the log says whether it is on a screen. */
static void show_window(oc_shot_amiga *shot)
{
    log_value(shot, "SHOT_SHOW", "window", (unsigned long)(shot->host.show(shot->host.user) != 0));
    shot->flow.hidden = 0;
}

/* --- The notice on the front screen ---------------------------------------- */

static void notice_hide(oc_shot_amiga *shot)
{
    if (shot->notice.window == NULL) return;
    oc_shot_notice_close(&shot->notice);
    log_line(shot, "SHOT_NOTICE_CLOSED");
}

/* notice on whatever screen is in front, without taking its input. */
static int front_notice_open(oc_shot_amiga *shot, oc_shot_notice *notice, const char *text)
{
    struct Screen *screen;
    struct Screen *owned;
    struct Window *window;
    char name[OC_SHOT_SCREEN_CAPACITY];
    int custom;
    int shown;
    screen = shot->host.screen(shot->host.user, &custom, &window);
    shown = 0;
    if (oc_shot_front_screen(custom ? screen : NULL, name, sizeof(name), &owned)) {
        if (owned != NULL) {
            shown = oc_shot_notice_open(notice, owned, 1, text);
        } else if ((screen = LockPubScreen((STRPTR)name)) != NULL) {
            shown = oc_shot_notice_open(notice, screen, 0, text);
            UnlockPubScreen(NULL, screen);
        }
    }
    return shown;
}

static void log_box(oc_shot_amiga *shot, const char *what, const oc_shot_notice *notice)
{
    log_value(shot, what, "left", (unsigned long)notice->box.left);
    log_value(shot, what, "top", (unsigned long)notice->box.top);
    log_value(shot, what, "width", notice->box.width);
    log_value(shot, what, "height", notice->box.height);
}

static void notice_show(oc_shot_amiga *shot, const char *text)
{
    int shown;
    /* Open already (a countdown): only the text changes. */
    if (shot->notice.window != NULL) {
        oc_shot_notice_text(&shot->notice, text);
        return;
    }
    shown = front_notice_open(shot, &shot->notice, text);
    log_value(shot, "SHOT_NOTICE", "shown", (unsigned long)shown);
    if (shown) log_box(shot, "SHOT_NOTICE", &shot->notice);
}

/* --- The cue of a refused press (oc_shot_refusal, 0.9.33) ----------------- */

static struct Window *active_window(void)
{
    struct Window *window;
    ULONG lock;
    lock = LockIBase(0UL);
    window = IntuitionBase->ActiveWindow;
    UnlockIBase(lock);
    return window;
}

/*
 * Takes the cue away (reason for the proof log). Nobody gets the input
 * from it: only when the cue itself became active (a click on it) and the
 * chat window had the input when it opened, the chat window gets it back;
 * any other window stays as the user left it.
 */
static void refusal_close(oc_shot_amiga *shot, const char *reason)
{
    struct Window *own;
    int custom;
    int was_active;
    char line[48];
    if (shot->refusal_notice.window == NULL) return;
    was_active = active_window() == shot->refusal_notice.window;
    oc_shot_notice_close(&shot->refusal_notice);
    (void)shot->host.screen(shot->host.user, &custom, &own);
    if (was_active && shot->refusal_had_input && own != NULL) ActivateWindow(own);
    shot->refusal_had_input = 0;
    line[0] = '\0';
    strncat(line, "SHOT_CUE_CLOSED reason=", sizeof(line) - 1U);
    strncat(line, reason, sizeof(line) - strlen(line) - 1U);
    log_line(shot, line);
}

/* A refused press: the status line as before, and the cue on the screen in
 * front (opened, or kept for the full time again). */
static void refusal_show(oc_shot_amiga *shot, unsigned long refusal)
{
    struct Window *own;
    int custom;
    int shown;
    status_id(shot, refusal);
    /* Only the limit of one message has a cue; the memory budget keeps
     * its status line. */
    if (refusal != MSG_SHOT_LIMIT && refusal != MSG_FILE_LIMIT) return;
    if (!oc_shot_refusal_press(&shot->refusal, now_ticks())) {
        log_value(shot, "SHOT_CUE_AGAIN", "presses", shot->refusal.presses);
        return;
    }
    (void)shot->host.screen(shot->host.user, &custom, &own);
    shot->refusal_had_input = own != NULL && active_window() == own;
    /* A draft with files among its four says "attachments" (0.9.35). */
    shown = front_notice_open(shot, &shot->refusal_notice,
        oc_text(refusal == MSG_FILE_LIMIT ? MSG_ATTACH_LIMIT_CUE : MSG_SHOT_LIMIT_CUE));
    oc_shot_refusal_opened(&shot->refusal, shown);
    log_value(shot, "SHOT_CUE", "shown", (unsigned long)shown);
    if (shown) log_box(shot, "SHOT_CUE", &shot->refusal_notice);
}

/* --- The worker process --------------------------------------------------- */

/* The capture holds its own copy of the screen now: tell the window. */
static void work_frozen(void *user)
{
    (void)oc_amiga_worker_progress((oc_amiga_worker_context *)user, SHOT_STAGE_FROZEN, 0UL);
}

/* No copy: the key is acknowledged by a short cue, which is gone and
 * redrawn over before the first row of the live screen is read. */
static void work_live(void *user)
{
    oc_amiga_worker_context *context;
    context = (oc_amiga_worker_context *)user;
    (void)oc_amiga_worker_progress(context, SHOT_STAGE_LIVE, 0UL);
    Delay((LONG)OC_SHOT_CUE_TICKS);
    (void)oc_amiga_worker_progress(context, SHOT_STAGE_CLEAR, 0UL);
    Delay((LONG)OC_SHOT_NOTICE_CLEAR_TICKS);
}

static int work_cancelled(void *user)
{
    return oc_amiga_worker_cancel_requested((const oc_amiga_worker_context *)user);
}

/* Waits in short steps, so a cancel ends it at once. 0 when cancelled. */
static int work_wait(oc_amiga_worker_context *context, const oc_shot_work *work)
{
    unsigned long left;
    unsigned long reported;
    int cleared;
    left = work->wait_ticks;
    reported = 0UL;
    cleared = 0;
    while (left != 0UL) {
        unsigned long step;
        unsigned long seconds;
        if (oc_amiga_worker_cancel_requested(context)) return 0;
        seconds = oc_shot_countdown_seconds(left);
        if (work->counting && !cleared && oc_shot_countdown_clear_due(left)) {
            /* The rest of the delay is the redraw time of what it covered. */
            (void)oc_amiga_worker_progress(context, SHOT_STAGE_CLEAR, 0UL);
            cleared = 1;
        } else if (work->counting && !cleared && seconds != reported) {
            (void)oc_amiga_worker_progress(context, SHOT_STAGE_COUNTDOWN, seconds);
            reported = seconds;
        }
        step = left < SHOT_WAIT_STEP_TICKS ? left : SHOT_WAIT_STEP_TICKS;
        Delay((LONG)step);
        left -= step;
    }
    return !oc_amiga_worker_cancel_requested(context);
}

/*
 * Which screen the target means, decided at the moment of the capture: a
 * named public screen; for a rectangle without a name the chat's own
 * screen; for a whole screen the one in front (the own one, a public one,
 * or else the default public screen with work->other_screen set).
 */
static void work_choose_screen(oc_shot_work *work, oc_screen_grab_request *request,
    char *name, size_t capacity)
{
    struct Screen *owned;
    request->screen = NULL;
    request->name = NULL;
    if (work->target.screen[0] != '\0') {
        request->name = work->target.screen;
    } else if (!work->target.whole) {
        request->screen = work->own_screen;
    } else if (oc_shot_front_screen(work->own_screen, name, capacity, &owned)) {
        if (owned != NULL) request->screen = owned;
        else request->name = name;
    } else {
        work->other_screen = 1;
    }
}

static oc_worker_outcome work_body(oc_amiga_worker_context *context, void *user, long *code)
{
    oc_shot_work *work;
    oc_screen_grab_request request;
    char name[OC_SHOT_SCREEN_CAPACITY];
    work = (oc_shot_work *)user;
    *code = 0L;
    if (!work_wait(context, work)) return OC_WORKER_OUTCOME_CANCELLED;
    if (!work->grab) return OC_WORKER_OUTCOME_COMPLETED;
    memset(&request, 0, sizeof(request));
    work_choose_screen(work, &request, name, sizeof(name));
    /* A rectangle on a screen that cannot be named cannot be found again. */
    if (!work->target.whole && request.screen == NULL && request.name == NULL) {
        work->error = ERROR_OBJECT_NOT_FOUND;
    } else {
        request.has_rect = !work->target.whole;
        request.rect = work->target.rect;
        request.want_thumb = 1;
        request.cancelled = work_cancelled;
        request.cancel_user = context;
        request.freeze = 1;
        request.frozen = work_frozen;
        request.frozen_user = context;
        request.freeze_limit = work->freeze_limit;
        request.live = work_live;
        work->error = oc_screen_grab_amiga(&request, &work->picture);
    }
    *code = (long)work->error;
    if (work->error == 0) return OC_WORKER_OUTCOME_COMPLETED;
    return work->error == ERROR_BREAK ? OC_WORKER_OUTCOME_CANCELLED : OC_WORKER_OUTCOME_FAILED;
}

/* Window task: the worker's events. The terminal one is only noted; the
 * flow goes on once the process has exited and its storage may be reused
 * (a worker that could not even report ends as "not completed"). */
static void work_observer(void *user, const oc_worker_event *event, oc_worker_result result)
{
    oc_shot_amiga *shot;
    char seconds[12];
    char text[96];
    shot = (oc_shot_amiga *)user;
    if (result != OC_WORKER_OK) return;
    if (event->kind == OC_WORKER_EVENT_PROGRESS && event->stage == SHOT_STAGE_COUNTDOWN) {
        (void)oc_text_format(text, sizeof(text), MSG_SHOT_COUNTDOWN,
            oc_text_number(seconds, event->detail), NULL);
        shot->host.status(shot->host.user, text);
        /* Also where the chat window is not seen: the seconds left, on
         * the screen in front, from the first moment on. */
        log_value(shot, "SHOT_COUNT", "seconds", event->detail);
        (void)oc_text_format(text, sizeof(text), MSG_SHOT_NOTICE_COUNT,
            oc_text_number(seconds, event->detail), NULL);
        notice_show(shot, text);
    } else if (event->kind == OC_WORKER_EVENT_PROGRESS && event->stage == SHOT_STAGE_CLEAR) {
        notice_hide(shot);
    } else if (event->kind == OC_WORKER_EVENT_PROGRESS && event->stage == SHOT_STAGE_LIVE) {
        /* Not "taken": the screen is read only after this cue has gone. */
        log_line(shot, "SHOT_LIVE");
        notice_show(shot, oc_text(MSG_SHOT_NOTICE_TAKING));
    } else if (event->kind == OC_WORKER_EVENT_PROGRESS && event->stage == SHOT_STAGE_FROZEN) {
        /* The picture is safe: acknowledge the key at once. */
        log_line(shot, "SHOT_FROZEN");
        notice_show(shot, oc_text(MSG_SHOT_NOTICE_TAKEN));
    } else if (event->kind == OC_WORKER_EVENT_TERMINAL) {
        shot->work_completed = event->outcome == OC_WORKER_OUTCOME_COMPLETED;
    }
}

/* Starts the worker for the flow's wait or capture; 0 when it cannot. */
static int start_work(oc_shot_amiga *shot, int grab)
{
    oc_worker_request request;
    int custom;
    struct Window *window;
    struct Screen *screen;
    if (!oc_amiga_worker_finished(&shot->worker)) return 0;
    /* Nothing of AmiCrab may be on the screen when a capture starts. */
    if (grab) notice_hide(shot);
    memset(&shot->work, 0, sizeof(shot->work));
    shot->work.grab = grab;
    if (grab) {
        shot->work.freeze_limit = shot->freeze_limit;
        shot->work.target = shot->flow.target;
        screen = shot->host.screen(shot->host.user, &custom, &window);
        shot->work.own_screen = custom ? screen : NULL;
    } else {
        shot->work.wait_ticks = shot->flow.wait_ticks;
        shot->work.counting = shot->flow.counting;
    }
    shot->work_completed = 0;
    if (oc_worker_request_init(&request, grab ? 2U : 1U, "", 0UL) != OC_WORKER_OK) return 0;
    shot->work_running =
        oc_amiga_worker_start(&shot->worker, &request, work_body, &shot->work) == OC_WORKER_OK;
    shot->work_started = now_ticks();
    shot->stalled = 0;
    return shot->work_running;
}

/* The capture's failure as the user should read it. */
static unsigned long failure_text(int error)
{
    if (error == ERROR_NO_FREE_STORE) return MSG_SHOT_FAILED_MEMORY;
    if (error == ERROR_OBJECT_NOT_FOUND || error == ERROR_OBJECT_WRONG_TYPE)
        return MSG_SHOT_FAILED_SCREEN;
    return MSG_SHOT_FAILED;
}

/* What was read and how, for the proof log: sizes and kinds only. */
static void log_capture(oc_shot_amiga *shot)
{
    const oc_screen_grab *picture;
    picture = &shot->work.picture;
    log_value(shot, "SHOT_SCREEN", "width", picture->screen_width);
    log_value(shot, "SHOT_SCREEN", "height", picture->screen_height);
    log_value(shot, "SHOT_SCREEN", "depth", (unsigned long)picture->screen_depth);
    log_value(shot, "SHOT_SCREEN", "rtg", (unsigned long)(picture->rtg != 0));
    log_value(shot, "SHOT_PICTURE", "width", picture->width);
    log_value(shot, "SHOT_PICTURE", "height", picture->height);
    log_value(shot, "SHOT_PICTURE", "colortype", (unsigned long)picture->color_type);
    log_value(shot, "SHOT_PICTURE", "preview", (unsigned long)(picture->thumb != NULL));
    log_value(shot, "SHOT_PICTURE", "ticks", picture->ticks);
    log_value(shot, "SHOT_PICTURE", "frozen", (unsigned long)(picture->frozen != 0));
    log_value(shot, "SHOT_PICTURE", "otherscreen", (unsigned long)(shot->work.other_screen != 0));
}

/* The finished worker's result goes to the flow. */
static void work_finished(oc_shot_amiga *shot)
{
    oc_shot_step step;
    int ok;
    shot->work_running = 0;
    if (!shot->work.grab) {
        perform(shot, oc_shot_flow_waited(&shot->flow, shot->work_completed));
        return;
    }
    ok = shot->work_completed && shot->work.error == 0 && shot->work.picture.png != NULL;
    shot->have_picture = ok;
    if (!ok) {
        shot->failure = failure_text(shot->work.error);
        oc_screen_grab_free(&shot->work.picture);
    }
    log_value(shot, ok ? "SHOT_GRABBED" : "SHOT_GRAB_FAILED", ok ? "bytes" : "error",
        ok ? (unsigned long)shot->work.picture.png_length : (unsigned long)shot->work.error);
    log_capture(shot);
    step = oc_shot_flow_grabbed(&shot->flow, ok);
    /* Stopped while the picture was being finished: it is not kept. */
    if (step == OC_SHOT_STEP_END && shot->have_picture) {
        oc_screen_grab_free(&shot->work.picture);
        shot->have_picture = 0;
    }
    perform(shot, step);
}

/* --- The flow's steps on the window task ---------------------------------- */

/* What the broker makes of the keys, for the hotkeys window (0.9.40). */
static void key_report(const oc_shot_amiga *shot, oc_shot_key_report *report)
{
    memset(report, 0, sizeof(*report));
    report->live = shot->cx.live;
    report->invalid = shot->cx.invalid;
    report->same = shot->cx.same;
    /* Exchange switched the broker off, or removed it while the keys are
     * on in the settings (with keys given, OFF means only that; with none
     * every row says "no key" first). */
    report->paused = shot->cx.state == OC_SHOT_CX_DISABLED ||
        (shot->cx.state == OC_SHOT_CX_OFF && shot->options.hotkey_enabled);
    report->unavailable = shot->cx.state == OC_SHOT_CX_NO_LIBRARY ||
        shot->cx.state == OC_SHOT_CX_DUPLICATE;
}

/* The options' (and the hotkeys window's) gadgets for a proof. */
static void report_geometry(oc_shot_amiga *shot)
{
    char boxes[512];
    if (shot->host.geometry != NULL && oc_shot_req_geometry(&shot->req, boxes, sizeof(boxes)))
        shot->host.geometry(shot->host.user, boxes);
}

static oc_shot_step step_options(oc_shot_amiga *shot)
{
    struct Screen *screen;
    struct Window *window;
    oc_shot_options shown;
    oc_shot_key_report report;
    int custom;
    screen = shot->host.screen(shot->host.user, &custom, &window);
    /* The choice from the flow; the keys as they are live now. */
    shown = shot->flow.options;
    shown.hotkey_enabled = shot->options.hotkey_enabled;
    memcpy(shown.hotkey, shot->options.hotkey, sizeof(shown.hotkey));
    memcpy(shown.hotkey_screen, shot->options.hotkey_screen, sizeof(shown.hotkey_screen));
    memcpy(shown.hotkey_window, shot->options.hotkey_window, sizeof(shown.hotkey_window));
    key_report(shot, &report);
    if (screen != NULL && oc_shot_req_open_options(&shot->req, screen, custom, &shown,
            shot->flow.capture_allowed, &report)) {
        log_line(shot, "SHOT_OPTIONS");
        /* What it starts from (the saved defaults) and whether Capture works. */
        log_choice(shot, "SHOT_DEFAULTS", &shot->flow.options, "capture",
            (unsigned long)(shot->flow.capture_allowed != 0));
        /* Why Capture is ghosted: the requester no longer says it (0.9.40). */
        if (!shot->flow.capture_allowed) status_id(shot, oc_shot_flow_capture_off_text(&shot->flow));
        report_geometry(shot);
        return OC_SHOT_STEP_NONE;
    }
    shot->failure = MSG_SHOT_FAILED_START;
    return oc_shot_flow_options(&shot->flow, 0, NULL);
}

static oc_shot_step step_sample(oc_shot_amiga *shot)
{
    struct Screen *screen;
    struct Window *window;
    oc_shot_rect box;
    char name[OC_SHOT_SCREEN_CAPACITY];
    int custom;
    int own;
    int valid;
    screen = shot->host.screen(shot->host.user, &custom, &window);
    valid = oc_shot_active_window(custom ? screen : NULL, window, &box, name, sizeof(name), &own);
    /* Proof: the box the window's key captures (sizes only). */
    if (shot->host.log != NULL) {
        char line[96];
        char number[12];
        strcpy(line, "SHOT_TARGET valid=");
        strcat(line, valid ? "1" : "0");
        strcat(line, " own=");
        strcat(line, valid && own ? "1" : "0");
        if (valid) {
            strcat(line, " left=");
            strcat(line, oc_text_number(number, box.left < 0L ? 0UL : (unsigned long)box.left));
            strcat(line, " top=");
            strcat(line, oc_text_number(number, box.top < 0L ? 0UL : (unsigned long)box.top));
            strcat(line, " width=");
            strcat(line, oc_text_number(number, box.width));
            strcat(line, " height=");
            strcat(line, oc_text_number(number, box.height));
        }
        log_line(shot, line);
    }
    return oc_shot_flow_sampled(&shot->flow, valid, own, &box, name);
}

static oc_shot_step step_select(oc_shot_amiga *shot)
{
    struct Screen *screen;
    struct Window *window;
    int custom;
    screen = shot->host.screen(shot->host.user, &custom, &window);
    if (oc_shot_pick_open(&shot->pick, shot->flow.pick_window, custom ? screen : NULL)) {
        log_line(shot, "SHOT_PICK");
        /* Where the hint is, for a proof that looks at those pixels. */
        log_value(shot, "SHOT_HINT", "left", (unsigned long)shot->pick.cue.box.left);
        log_value(shot, "SHOT_HINT", "top", (unsigned long)shot->pick.cue.box.top);
        log_value(shot, "SHOT_HINT", "width", shot->pick.cue.box.width);
        log_value(shot, "SHOT_HINT", "height", shot->pick.cue.box.height);
        log_value(shot, "SHOT_HINT", "shown", (unsigned long)(shot->pick.cue.saved != NULL));
        log_value(shot, "SHOT_HINT", "pointer", (unsigned long)(shot->pick.cue.pointer != NULL));
        return OC_SHOT_STEP_NONE;
    }
    shot->failure = MSG_SHOT_FAILED_SCREEN;
    return oc_shot_flow_selected(&shot->flow, 0, NULL, NULL);
}

/* The window comes back for the review, whatever state it was in. */
static oc_shot_step step_review(oc_shot_amiga *shot)
{
    struct Screen *screen;
    struct Window *window;
    oc_shot_req_picture picture;
    int custom;
    notice_hide(shot);
    show_window(shot);
    screen = shot->host.screen(shot->host.user, &custom, &window);
    picture.width = shot->work.picture.width;
    picture.height = shot->work.picture.height;
    picture.bytes = (unsigned long)shot->work.picture.png_length;
    picture.thumb = shot->work.picture.thumb;
    picture.thumb_width = shot->work.picture.thumb_width;
    picture.thumb_height = shot->work.picture.thumb_height;
    if (screen != NULL && oc_shot_req_open_review(&shot->req, screen, custom, &picture)) {
        if (shot->work.other_screen) status_id(shot, MSG_SHOT_OTHER_SCREEN);
        log_line(shot, "SHOT_REVIEW");
        return OC_SHOT_STEP_NONE;
    }
    /* Without a review nothing may be attached. */
    shot->failure = MSG_SHOT_FAILED_MEMORY;
    return oc_shot_flow_reviewed(&shot->flow, 0);
}

/* The flow is over: the picture finds its owner or is freed, the window
 * is back, and the status says what happened. */
static void step_end(oc_shot_amiga *shot)
{
    unsigned long text;
    notice_hide(shot);
    text = oc_shot_end_text(shot->flow.end);
    if (shot->flow.end == OC_SHOT_END_APPLIED) {
        if (shot->apply_unsaved) text = MSG_SHOT_APPLIED_UNSAVED;
    } else if (shot->flow.end == OC_SHOT_END_ATTACH && shot->have_picture) {
        unsigned long refused;
        refused = shot->host.attach(shot->host.user, shot->flow.session_key, &shot->work.picture);
        if (refused != 0UL) text = refused;
    } else if (shot->failure != 0UL &&
        (shot->flow.end == OC_SHOT_END_FAILED || shot->flow.end == OC_SHOT_END_DISCARDED ||
            shot->flow.end == OC_SHOT_END_CANCELLED)) {
        text = shot->failure;
    }
    /* Whatever was not taken over is freed here, exactly once. */
    oc_screen_grab_free(&shot->work.picture);
    shot->have_picture = 0;
    shot->failure = 0UL;
    shot->apply_unsaved = 0;
    if (shot->flow.hidden) show_window(shot);
    shot->stalled = 0;
    log_value(shot, "SHOT_END", "end", (unsigned long)shot->flow.end);
    status_id(shot, text);
    /* A failed capture is also left where it stays readable. */
    if (shot->flow.end == OC_SHOT_END_FAILED && text != 0UL)
        shot->host.notice(shot->host.user, oc_text(text));
}

/* Carries out steps until one has to wait for the user or the worker. */
static void perform(oc_shot_amiga *shot, oc_shot_step step)
{
    while (step != OC_SHOT_STEP_NONE) {
        switch (step) {
        case OC_SHOT_STEP_OPTIONS:
            step = step_options(shot);
            break;
        case OC_SHOT_STEP_WAIT:
            step = start_work(shot, 0) ? OC_SHOT_STEP_NONE : oc_shot_flow_waited(&shot->flow, 0);
            break;
        case OC_SHOT_STEP_SAMPLE:
            step = step_sample(shot);
            break;
        case OC_SHOT_STEP_HIDE: {
            int hidden;
            hidden = shot->host.hide(shot->host.user);
            log_value(shot, "SHOT_HIDE", "hidden", (unsigned long)(hidden != 0));
            step = oc_shot_flow_hidden(&shot->flow, hidden);
            break;
        }
        case OC_SHOT_STEP_SELECT:
            step = step_select(shot);
            break;
        case OC_SHOT_STEP_GRAB:
            /* No status and no control changes from here to the picture:
             * the capture shows the screen as it was at the trigger. */
            log_line(shot, "SHOT_GRAB");
            if (start_work(shot, 1)) {
                step = OC_SHOT_STEP_NONE;
            } else {
                shot->failure = MSG_SHOT_FAILED_START;
                step = oc_shot_flow_grabbed(&shot->flow, 0);
            }
            break;
        case OC_SHOT_STEP_REVIEW:
            step = step_review(shot);
            break;
        case OC_SHOT_STEP_STOP:
            (void)oc_amiga_worker_cancel(&shot->worker);
            step = OC_SHOT_STEP_NONE;
            break;
        case OC_SHOT_STEP_END:
            step_end(shot);
            step = OC_SHOT_STEP_NONE;
            break;
        case OC_SHOT_STEP_NONE:
            break;
        }
    }
    /* The controls follow what the window may show now
     * (oc_shot_amiga_showing); a no-op while that did not change. */
    shot->host.changed(shot->host.user);
}

/* --- Triggers and input ---------------------------------------------------- */

static void trigger(oc_shot_amiga *shot, oc_shot_origin origin, oc_shot_mode mode)
{
    oc_shot_trigger what;
    oc_shot_step step;
    /* One capture at a time. Not even a status line: the window must not
     * change while its screen is being read. A capture that was given up
     * as stuck still holds its worker; that is said. */
    if (oc_shot_flow_active(&shot->flow)) {
        if (shot->stalled) status_id(shot, MSG_SHOT_STALLED);
        return;
    }
    memset(&what, 0, sizeof(what));
    what.origin = origin;
    what.mode = mode;
    shot->host.describe(shot->host.user, &what);
    log_value(shot, origin == OC_SHOT_ORIGIN_HOTKEY ? "SHOT_HOTKEY"
        : origin == OC_SHOT_ORIGIN_SETTINGS ? "SHOT_SETTINGS" : "SHOT_BUTTON", "visible",
        (unsigned long)(what.window_visible != 0));
    if (origin == OC_SHOT_ORIGIN_HOTKEY) log_value(shot, "SHOT_KEY", "mode", (unsigned long)mode);
    /* The settings item only opens the requester: no cue, and a cue still
     * shown goes now (a Capture from there must not find it). */
    if (origin == OC_SHOT_ORIGIN_SETTINGS) {
        refusal_close(shot, "settings");
        oc_shot_refusal_reset(&shot->refusal);
        step = oc_shot_flow_trigger(&shot->flow, &what, &shot->options);
        shot->failure = 0UL;
        perform(shot, step);
        return;
    }
    /* A full draft: nothing is captured, the draft stays as it is, no
     * requester opens and the window is not brought back. */
    if (what.refusal != 0UL) {
        log_value(shot, "SHOT_REFUSED", "text", what.refusal);
        refusal_show(shot, what.refusal);
        return;
    }
    /* The cue of an earlier refusal must not reach this picture: it goes
     * first, and the capture follows once the screen under it was redrawn
     * (oc_shot_amiga_cue_tick). Presses meanwhile do nothing. */
    switch (oc_shot_refusal_capture(&shot->refusal, origin, now_ticks())) {
    case OC_SHOT_REFUSAL_GO_CLEAR:
        shot->refusal_mode = mode;
        refusal_close(shot, "capture");
        return;
    case OC_SHOT_REFUSAL_GO_IGNORE:
        log_line(shot, "SHOT_CUE_WAIT");
        return;
    case OC_SHOT_REFUSAL_GO_NOW:
        break;
    }
    step = oc_shot_flow_trigger(&shot->flow, &what, &shot->options);
    if (step == OC_SHOT_STEP_NONE) {
        /* B-W20: no identity is not "no chat". */
        status_id(shot, oc_shot_trigger_none_text(&what));
        return;
    }
    shot->failure = 0UL;
    /* A hotkey's own options: its mode, at once, nothing hidden. */
    if (origin == OC_SHOT_ORIGIN_HOTKEY) log_choice(shot, "SHOT_USE", &shot->flow.options, NULL, 0UL);
    perform(shot, step);
}

static void handle_broker(oc_shot_amiga *shot)
{
    oc_shot_cx_event event;
    while ((event = oc_shot_cx_next(&shot->cx)) != OC_SHOT_CX_EVENT_NONE) {
        if (event == OC_SHOT_CX_EVENT_HOTKEY) trigger(shot, OC_SHOT_ORIGIN_HOTKEY, shot->cx.pressed);
        else if (event == OC_SHOT_CX_EVENT_SHOW) (void)shot->host.show(shot->host.user);
        else status_id(shot, oc_shot_cx_event_text(event));
    }
}

static void handle_requester(oc_shot_amiga *shot)
{
    oc_shot_options options;
    oc_shot_req_action action;
    oc_shot_req_kind kind;
    kind = shot->req.kind;
    if (kind == OC_SHOT_REQ_NONE) return;
    options = shot->flow.options;
    action = oc_shot_req_handle(&shot->req, &options);
    if (shot->req.keys_event != OC_SHOT_REQ_KEYS_NONE) {
        /* The hotkeys window opened or closed (0.9.40): the rows it shows
         * for the proof, by state, and its OK for a click. */
        if (shot->req.keys_event == OC_SHOT_REQ_KEYS_SHOWN && shot->host.log != NULL) {
            char line[64];
            char number[12];
            oc_shot_key_report report;
            unsigned int i;
            static const oc_shot_mode order[OC_SHOT_MODES] = {
                OC_SHOT_MODE_RECT, OC_SHOT_MODE_SCREEN, OC_SHOT_MODE_WINDOW
            };
            key_report(shot, &report);
            strcpy(line, "SHOT_HOTKEYS shown=1 states=");
            for (i = 0U; i < OC_SHOT_MODES; i++) {
                if (i != 0U) strcat(line, ",");
                strcat(line, oc_text_number(number,
                    (unsigned long)oc_shot_key_state_of(&shot->options, order[i], &report)));
            }
            log_line(shot, line);
        } else {
            log_value(shot, "SHOT_HOTKEYS", shot->req.keys_event == OC_SHOT_REQ_KEYS_CLOSED
                ? "closed" : "failed", 1UL);
        }
        report_geometry(shot);
    }
    if (action == OC_SHOT_REQ_ACTION_NONE) return;
    oc_shot_req_close(&shot->req);
    if (kind == OC_SHOT_REQ_REVIEW) {
        perform(shot, oc_shot_flow_reviewed(&shot->flow, action == OC_SHOT_REQ_ACTION_CONFIRM));
        return;
    }
    if (action == OC_SHOT_REQ_ACTION_APPLY) {
        /* Save (Apply up to 0.9.39): the defaults from now on, saved;
         * nothing is captured. */
        int saved;
        oc_shot_options_take_choice(&shot->options, &options);
        saved = shot->host.remember(shot->host.user, &shot->options);
        shot->apply_unsaved = !saved;
        log_choice(shot, "SHOT_APPLIED", &shot->options, "saved", (unsigned long)(saved != 0));
        perform(shot, oc_shot_flow_options(&shot->flow, OC_SHOT_CHOICE_APPLY, &options));
        return;
    }
    if (action == OC_SHOT_REQ_ACTION_CONFIRM) {
        /* Capture: these options once; the defaults stay as they are. */
        log_choice(shot, "SHOT_USE", &options, NULL, 0UL);
        perform(shot, oc_shot_flow_options(&shot->flow, OC_SHOT_CHOICE_CAPTURE, &options));
        return;
    }
    perform(shot, oc_shot_flow_options(&shot->flow, OC_SHOT_CHOICE_CANCEL, &options));
}

static void handle_pick(oc_shot_amiga *shot)
{
    oc_shot_rect box;
    char name[OC_SHOT_SCREEN_CAPACITY];
    oc_shot_pick_result result;
    if (shot->pick.window == NULL) return;
    name[0] = '\0';
    result = oc_shot_pick_handle(&shot->pick, &box, name, sizeof(name));
    if (result == OC_SHOT_PICK_PENDING) return;
    perform(shot, oc_shot_flow_selected(&shot->flow, result == OC_SHOT_PICK_DONE, &box, name));
}

/* --- Public ---------------------------------------------------------------- */

int oc_shot_amiga_open(oc_shot_amiga *shot, const oc_shot_host *host)
{
    if (shot == NULL || host == NULL) return 0;
    memset(shot, 0, sizeof(*shot));
    shot->host = *host;
    oc_shot_flow_init(&shot->flow);
    oc_shot_options_defaults(&shot->options);
    oc_shot_cx_init(&shot->cx);
    oc_shot_req_init(&shot->req);
    oc_shot_pick_init(&shot->pick);
    oc_shot_refusal_init(&shot->refusal);
    shot->port = CreateMsgPort();
    if (shot->port == NULL) return 0;
    oc_amiga_worker_init(&shot->worker, shot->port, work_observer, shot);
    /* A person waits for it: not below the window's own priority. */
    oc_amiga_worker_set_priority_policy(&shot->worker, OC_WORKER_PRIORITY_SAME_AS_CALLER);
    shot->open = 1;
    return 1;
}

unsigned long oc_shot_amiga_apply(oc_shot_amiga *shot, const oc_shot_options *options)
{
    oc_shot_cx_state state;
    if (shot == NULL || !shot->open || options == NULL) return 0UL;
    shot->options = *options;
    state = oc_shot_cx_apply(&shot->cx, options);
    log_value(shot, "SHOT_BROKER", "state", (unsigned long)state);
    if (shot->host.log != NULL) {
        char line[64];
        char number[12];
        strcpy(line, "SHOT_KEYS live=");
        strcat(line, oc_text_number(number, (unsigned long)shot->cx.live));
        strcat(line, " invalid=");
        strcat(line, oc_text_number(number, (unsigned long)shot->cx.invalid));
        strcat(line, " same=");
        strcat(line, oc_text_number(number, (unsigned long)shot->cx.same));
        log_line(shot, line);
    }
    if (oc_shot_cx_state_text(state) != 0UL) return oc_shot_cx_state_text(state);
    return oc_shot_cx_keys_text(&shot->cx);
}

ULONG oc_shot_amiga_sigmask(const oc_shot_amiga *shot)
{
    if (shot == NULL || !shot->open) return 0UL;
    return (1UL << shot->port->mp_SigBit) | oc_shot_cx_sigmask(&shot->cx) |
        oc_shot_req_sigmask(&shot->req) | oc_shot_pick_sigmask(&shot->pick);
}

void oc_shot_amiga_handle(oc_shot_amiga *shot)
{
    if (shot == NULL || !shot->open) return;
    (void)oc_amiga_worker_dispatch(shot->port);
    if (shot->work_running && oc_amiga_worker_finished(&shot->worker)) work_finished(shot);
    handle_requester(shot);
    handle_pick(shot);
    handle_broker(shot);
}

void oc_shot_amiga_button(oc_shot_amiga *shot)
{
    if (shot == NULL || !shot->open) return;
    trigger(shot, OC_SHOT_ORIGIN_BUTTON, shot->options.mode);
}

void oc_shot_amiga_settings(oc_shot_amiga *shot)
{
    if (shot == NULL || !shot->open) return;
    trigger(shot, OC_SHOT_ORIGIN_SETTINGS, shot->options.mode);
}

int oc_shot_amiga_active(const oc_shot_amiga *shot)
{
    return shot != NULL && shot->open && oc_shot_flow_active(&shot->flow);
}

int oc_shot_amiga_showing(const oc_shot_amiga *shot)
{
    return shot != NULL && shot->open && (oc_shot_flow_visible(&shot->flow) || shot->stalled);
}

int oc_shot_amiga_tick(oc_shot_amiga *shot)
{
    if (shot == NULL || !shot->open || !shot->work_running) return 0;
    if (shot->stalled || !oc_shot_work_overdue(shot->work_started, now_ticks(),
            shot->work.wait_ticks))
        return 1;
    /* Overdue: ask it to stop, and do not wait for the answer with the
     * window gone. Its end, if it ever comes, ends the flow as cancelled. */
    shot->stalled = 1;
    log_line(shot, "SHOT_STALLED");
    notice_hide(shot);
    (void)oc_shot_flow_cancel(&shot->flow);
    (void)oc_amiga_worker_cancel(&shot->worker);
    show_window(shot);
    status_id(shot, MSG_SHOT_STALLED);
    shot->host.notice(shot->host.user, oc_text(MSG_SHOT_STALLED));
    shot->host.changed(shot->host.user);
    return 1;
}

unsigned long oc_shot_amiga_cue_tick(oc_shot_amiga *shot)
{
    oc_shot_origin origin;
    oc_shot_refusal_event event;
    if (shot == NULL || !shot->open) return 0UL;
    event = oc_shot_refusal_step(&shot->refusal, now_ticks(), &origin);
    if (event == OC_SHOT_REFUSAL_CLOSE) {
        refusal_close(shot, "time");
    } else if (event == OC_SHOT_REFUSAL_START) {
        log_line(shot, "SHOT_CUE_START");
        trigger(shot, origin, shot->refusal_mode);
    }
    return oc_shot_refusal_wake(&shot->refusal, now_ticks());
}

int oc_shot_amiga_cancel(oc_shot_amiga *shot)
{
    oc_shot_step step;
    if (!oc_shot_amiga_active(shot)) return 0;
    step = oc_shot_flow_cancel(&shot->flow);
    /* What the user had open goes with the flow. */
    if (step == OC_SHOT_STEP_END) {
        oc_shot_req_close(&shot->req);
        oc_shot_pick_close(&shot->pick);
    }
    perform(shot, step);
    return 1;
}

/* A capture that does not end, also one given up as stalled (B-W1): its
 * storage must stay, so the wait goes on; the status line says why. No log
 * here: the proof log takes the file lock, which the stuck worker may hold
 * (it is written once the worker has ended). */
static void shot_stop_overdue(void *user, unsigned long rounds)
{
    oc_shot_amiga *shot;
    shot = (oc_shot_amiga *)user;
    if (rounds == 1UL && shot->host.status != NULL)
        shot->host.status(shot->host.user, oc_text(MSG_BUSY_WAIT));
}

void oc_shot_amiga_close(oc_shot_amiga *shot)
{
    if (shot == NULL || !shot->open) return;
    (void)oc_shot_amiga_cancel(shot);
    /* A stopped wait or capture reports back before its storage goes. */
    if (shot->work_running) {
        unsigned long rounds;
        rounds = oc_amiga_worker_stop(&shot->worker, shot->port,
            OC_AMIGA_WORKER_STOP_ROUND_TICKS, shot_stop_overdue, shot);
        if (rounds != 0UL) log_value(shot, "SHOT_CLOSE_WAIT", "rounds", rounds);
    } else (void)oc_amiga_worker_dispatch(shot->port);
    if (shot->work_running) work_finished(shot);
    notice_hide(shot);
    refusal_close(shot, "exit");
    oc_shot_refusal_reset(&shot->refusal);
    oc_shot_req_close(&shot->req);
    oc_shot_pick_close(&shot->pick);
    oc_shot_cx_close(&shot->cx);
    oc_screen_grab_free(&shot->work.picture);
    shot->have_picture = 0;
    DeleteMsgPort(shot->port);
    shot->port = NULL;
    shot->open = 0;
}
