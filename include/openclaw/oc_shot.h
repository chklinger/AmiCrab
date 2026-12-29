#ifndef OPENCLAW_OC_SHOT_H
#define OPENCLAW_OC_SHOT_H

#include <stddef.h>

/*
 * Screenshots for the chat (0.9.27): the options, the geometry and the
 * order of one capture, without any system call. Platform-free and
 * host-tested (tests/test_shot.c).
 *
 * A capture starts from the Screenshot button (the options requester
 * first) or from one of the three global hotkeys (0.9.37: one key per
 * mode, no requester, no delay, AmiCrab not hidden, and nothing of AmiCrab
 * is activated before the pixels are read). It ends in a review of the
 * picture; only "Attach" there puts it into the draft of the chat that
 * was open when the capture started. Nothing here sends.
 *
 * The requester (0.9.37) has three answers: Capture takes one picture
 * with what it shows and changes no saved default; Apply saves what it
 * shows as the defaults (the requester starts from them next time) and
 * captures nothing; Cancel changes nothing. The hotkeys never read the
 * saved mode, delay or "hide": Ctrl Alt S is always a rectangle, Ctrl Alt
 * F the whole screen, Ctrl Alt W the active window.
 *
 * The native side (oc_shot_amiga) carries out each step this module
 * names and reports back what happened; the PNG itself and its ownership
 * are oc_chat_attach's.
 */

/* --- Options ------------------------------------------------------------- */

typedef enum oc_shot_mode {
    /* The whole front screen. */
    OC_SHOT_MODE_SCREEN = 0,
    /* One window as it is visible: the active one for the hotkey, the one
     * clicked for the button. */
    OC_SHOT_MODE_WINDOW = 1,
    /* A rectangle dragged on the front screen. */
    OC_SHOT_MODE_RECT = 2
} oc_shot_mode;

#define OC_SHOT_MODES 3U
/* Longest delay before the capture, seconds. */
#define OC_SHOT_DELAY_MAX 30U
/* A Commodities input description with its terminator. */
#define OC_SHOT_HOTKEY_CAPACITY 64U
/* The rectangle's key: the one hotkey up to 0.9.36 (HOTKEY=), whose
 * description a user may have changed; it keeps it. */
#define OC_SHOT_HOTKEY_DEFAULT "ctrl alt s"
#define OC_SHOT_HOTKEY_RECT_DEFAULT OC_SHOT_HOTKEY_DEFAULT
#define OC_SHOT_HOTKEY_SCREEN_DEFAULT "ctrl alt f"
#define OC_SHOT_HOTKEY_WINDOW_DEFAULT "ctrl alt w"

typedef struct oc_shot_options {
    /* The defaults of the Screenshot button (the requester starts from
     * them; Apply changes them). No hotkey uses them. */
    oc_shot_mode mode;
    /* Seconds between the trigger and the capture (0..OC_SHOT_DELAY_MAX). */
    unsigned int delay;
    /* Take the chat window off the screen while capturing. */
    int hide;
    /* The global hotkeys exist (one Commodities broker for all three). */
    int hotkey_enabled;
    /* One key per mode; "" switches that key off (0.9.37). hotkey is the
     * rectangle's (HOTKEY=, kept from 0.9.36), hotkey_screen the whole
     * screen's (HOTKEYSCREEN=), hotkey_window the active window's
     * (HOTKEYWINDOW=). */
    char hotkey[OC_SHOT_HOTKEY_CAPACITY];
    char hotkey_screen[OC_SHOT_HOTKEY_CAPACITY];
    char hotkey_window[OC_SHOT_HOTKEY_CAPACITY];
} oc_shot_options;

/* Whole screen, no delay, window stays; hotkeys on: "ctrl alt s"
 * (rectangle), "ctrl alt f" (whole screen), "ctrl alt w" (window). */
void oc_shot_options_defaults(oc_shot_options *options);

/* The key description of one mode's hotkey ("" when switched off). */
const char *oc_shot_options_hotkey(const oc_shot_options *options, oc_shot_mode mode);
char *oc_shot_options_hotkey_slot(oc_shot_options *options, oc_shot_mode mode);

/* The order the hotkeys are built and checked in: rectangle first (its
 * key is the oldest and may be the user's own), then screen, window. */
extern const oc_shot_mode oc_shot_hotkey_order[OC_SHOT_MODES];

/*
 * What a hotkey of `mode` captures: the mode itself, no delay, AmiCrab not
 * hidden, whatever the saved defaults say (they belong to the button).
 * The hotkey fields are copied from saved.
 */
void oc_shot_hotkey_options(const oc_shot_options *saved, oc_shot_mode mode,
    oc_shot_options *options);

/* The requester's choice (mode, delay, hide) taken over into options;
 * the hotkey fields stay. */
void oc_shot_options_take_choice(oc_shot_options *options, const oc_shot_options *choice);
/* 1 when mode, delay and hide are the same. */
int oc_shot_options_same_choice(const oc_shot_options *a, const oc_shot_options *b);

/* "SCREEN", "WINDOW", "RECT" (the settings file's SHOT= values). */
const char *oc_shot_mode_name(oc_shot_mode mode);
/* 1 and the mode for one of those names, else 0 (mode untouched). */
int oc_shot_mode_parse(const char *name, oc_shot_mode *mode);

/*
 * What a hotkey description may be before commodities.library sees it:
 * 1..63 printable ASCII characters, not only blanks, and nothing that
 * could break the one-line settings file. Whether it names a key is
 * decided by ParseIX() on the Amiga.
 */
int oc_shot_hotkey_plausible(const char *description);

/* Copies a description without leading/trailing blanks; 0 when it is not
 * plausible (output then holds ""). */
int oc_shot_hotkey_copy(char *output, size_t capacity, const char *description);

/*
 * 1 when two descriptions plainly name the same key: the same words in
 * any order, letters in any case, any blanks between them (ParseIX also
 * ignores order and case). Empty descriptions are never the same. On the
 * Amiga the broker also compares what ParseIX made of them.
 */
int oc_shot_hotkey_same(const char *a, const char *b);

/*
 * Which hotkeys can be built (bit 1 << mode in *used): switched on, a
 * plausible description, and not the same key as one before it in
 * oc_shot_hotkey_order (those are set in *same and stay off). Empty keys
 * are in neither mask. 0 hotkeys when !options->hotkey_enabled.
 */
void oc_shot_hotkey_plan(const oc_shot_options *options, unsigned int *used,
    unsigned int *same);

/*
 * What the hotkeys dialog (0.9.40, "Show hotkeys ..." in the options) says
 * about one key: the key as it is set and whether it works now. The
 * broker's view comes in as a report (oc_shot_cx: bit 1 << mode in live,
 * invalid and same; paused when Exchange switched the keys off or removed
 * them; unavailable when no broker could be made at all). The first that
 * holds, in this order, decides:
 */
typedef enum oc_shot_key_state {
    OC_SHOT_KEY_ALL_OFF = 0,     /* Settings: all hotkeys off */
    OC_SHOT_KEY_EMPTY = 1,       /* this key's field is empty */
    OC_SHOT_KEY_INVALID = 2,     /* not a valid key description */
    OC_SHOT_KEY_SAME = 3,        /* the same key as one before it */
    OC_SHOT_KEY_PAUSED = 4,      /* Exchange: inactive or removed */
    OC_SHOT_KEY_UNAVAILABLE = 5, /* no commodities.library, other AmiCrab */
    OC_SHOT_KEY_LIVE = 6,        /* it works */
    OC_SHOT_KEY_LIVE_CUSTOM = 7  /* it works, and is not the default key */
} oc_shot_key_state;

typedef struct oc_shot_key_report {
    unsigned int live;
    unsigned int invalid;
    unsigned int same;
    int paused;
    int unavailable;
} oc_shot_key_report;

/* The default description of one mode's key ("ctrl alt s" ...). */
const char *oc_shot_hotkey_default(oc_shot_mode mode);
oc_shot_key_state oc_shot_key_state_of(const oc_shot_options *options, oc_shot_mode mode,
    const oc_shot_key_report *report);
/* The dialog's text for a state: a text id with one %s for the key
 * (OC_SHOT_KEY_EMPTY's has none: there is no key); 0 for
 * OC_SHOT_KEY_LIVE, whose key is shown as it is. */
unsigned long oc_shot_key_state_text(oc_shot_key_state state);

/* --- Geometry ------------------------------------------------------------ */

typedef struct oc_shot_rect {
    long left;
    long top;
    unsigned long width;
    unsigned long height;
} oc_shot_rect;

/* A pointer movement of less than this many pixels in both directions is
 * a click, not a rectangle. */
#define OC_SHOT_DRAG_MIN 4L

/* The rectangle spanned by two pointer positions, both included. */
void oc_shot_rect_from_drag(long x0, long y0, long x1, long y1, oc_shot_rect *rect);
int oc_shot_drag_is_click(long x0, long y0, long x1, long y1);

/* Cuts rect down to a screen of width x height; 0 when nothing of it is
 * on the screen (rect is then unchanged). */
int oc_shot_rect_clip(oc_shot_rect *rect, unsigned long width, unsigned long height);

/*
 * The size width x height takes inside max_width x max_height: unchanged
 * when it fits, else proportionally smaller, never 0 and never larger.
 * A limit of 0 means no limit in that direction.
 */
void oc_shot_fit(unsigned long width, unsigned long height,
    unsigned long max_width, unsigned long max_height,
    unsigned long *out_width, unsigned long *out_height);

/*
 * Native screens whose pens are not plain palette indices (B-W17 #40).
 *
 * Extra Half-Brite (6 planes): pens 32..63 show pens 0..31 at half
 * brightness. palette holds 64 RGB triples; 32..63 are set from 0..31.
 */
void oc_shot_ehb_palette(unsigned char *palette);

/*
 * Hold-And-Modify: one row of pens, from the row's left edge on (each
 * pixel depends on the one before it), as RGB triples. The row starts from
 * palette colour 0. Control bits 00 take a base colour, 01 set blue, 10
 * red, 11 green.
 *   depth 6 (HAM6): control in pen bits 4-5, base colour pen & 15, a set
 *     channel takes the 4 bits as both nibbles (as GetRGB32 widens them);
 *   depth 8 (HAM8): control in pen bits 0-1, base colour pen >> 2, a set
 *     channel takes the 6 bits as its top bits and keeps its low two.
 * palette: the base colours (16 or 64 RGB triples). 0 for another depth
 * (rgb untouched), else 1.
 */
int oc_shot_ham_row(const unsigned char *pens, unsigned long count, unsigned int depth,
    const unsigned char *palette, unsigned char *rgb);

/*
 * 1 when a row read returned at least the wanted pixels (ReadPixelLine8's
 * count: "the number of pixels read"). A negative, short or failed read is
 * 0: the capture then stops before the row is encoded, so no stale or
 * never-written buffer reaches the picture.
 */
int oc_shot_read_complete(long count, unsigned long wanted);

/*
 * The hint shown on the screen before the first click of a pick: a box
 * around a text of text_width x font_height pixels, centred, a quarter of
 * the way down below the screen's bar (bar_height rows), cut to the
 * screen's width. 0 (no hint) when the screen is too small for it.
 */
#define OC_SHOT_HINT_PAD_X 16UL
#define OC_SHOT_HINT_PAD_Y 8UL
int oc_shot_hint_box(unsigned long screen_width, unsigned long screen_height,
    unsigned long text_width, unsigned long font_height, unsigned long bar_height,
    oc_shot_rect *box);

/*
 * The crosshair pointer of a pick: OC_SHOT_CROSS_SIZE rows of a two-plane
 * sprite, 16 pixels wide, pixel x in bit 15 - x. A light line (both
 * planes: pointer colour 3) one pixel wide through row and column
 * OC_SHOT_CROSS_CENTER, with a dark edge (high plane only: colour 2) on
 * both sides, so that it shows on any background. The hot spot is the
 * centre.
 */
#define OC_SHOT_CROSS_SIZE 15U
#define OC_SHOT_CROSS_CENTER 7U
void oc_shot_cross_row(unsigned int row, unsigned int *low_plane, unsigned int *high_plane);

/*
 * The notice on the screen during a countdown shows the whole seconds
 * left, from the first moment on (also of a one-second delay), and must
 * be gone before the capture reads the screen: it is taken away
 * OC_SHOT_NOTICE_CLEAR_TICKS before the end, which is the time the
 * programs below it get to redraw what it covered. The delay itself is
 * not made longer. When the screen cannot be frozen (no memory for the
 * copy) the key is acknowledged by a cue shown for OC_SHOT_CUE_TICKS and
 * cleared the same way before the live screen is read (1/50 s).
 */
#define OC_SHOT_NOTICE_CLEAR_TICKS 20UL
#define OC_SHOT_CUE_TICKS 20UL
/* The seconds a countdown with left_ticks to go shows (rounded up). */
unsigned long oc_shot_countdown_seconds(unsigned long left_ticks);
/* 1 once the notice has to be taken away. */
int oc_shot_countdown_clear_due(unsigned long left_ticks);

/* --- One capture --------------------------------------------------------- */

#define OC_SHOT_SESSION_CAPACITY 192U
/* A public screen name (MAXPUBSCREENNAME + 1). */
#define OC_SHOT_SCREEN_CAPACITY 140U
/* Waits: after the window left the screen, and after the selection frame
 * was removed, the other programs redraw (1/50 s). */
#define OC_SHOT_HIDE_SETTLE_TICKS 30UL
#define OC_SHOT_SELECT_SETTLE_TICKS 10UL
#define OC_SHOT_TICKS_PER_SECOND 50UL

typedef enum oc_shot_origin {
    OC_SHOT_ORIGIN_BUTTON = 0,
    OC_SHOT_ORIGIN_HOTKEY = 1,
    /* The menu item "Screenshot options" (0.9.37): the requester, also
     * when nothing can be captured now (its Capture is then off). */
    OC_SHOT_ORIGIN_SETTINGS = 2
} oc_shot_origin;

/* How the options requester was closed (0.9.37). */
typedef enum oc_shot_choice {
    /* Cancel or the close gadget: nothing changes. */
    OC_SHOT_CHOICE_CANCEL = 0,
    /* Capture once with the requester's options; no default changes. */
    OC_SHOT_CHOICE_CAPTURE = 1,
    /* Save the requester's options as the defaults; nothing is captured. */
    OC_SHOT_CHOICE_APPLY = 2
} oc_shot_choice;

typedef enum oc_shot_phase {
    OC_SHOT_PHASE_IDLE = 0,
    /* The options requester is open. */
    OC_SHOT_PHASE_OPTIONS = 1,
    /* A wait runs (wait_ticks): the delay or a settle pause. */
    OC_SHOT_PHASE_WAIT = 2,
    /* The user picks a rectangle or a window on the screen. */
    OC_SHOT_PHASE_SELECT = 3,
    /* The pixels are read and encoded. */
    OC_SHOT_PHASE_GRAB = 4,
    /* The picture is shown; Attach or Discard. */
    OC_SHOT_PHASE_REVIEW = 5
} oc_shot_phase;

/* What the caller does next. */
typedef enum oc_shot_step {
    /* Nothing; wait for the running step's result. */
    OC_SHOT_STEP_NONE = 0,
    /* Open the options requester (flow->options are its start values);
     * then oc_shot_flow_options. */
    OC_SHOT_STEP_OPTIONS = 1,
    /* Wait flow->wait_ticks (flow->counting: show the seconds left);
     * then oc_shot_flow_waited. */
    OC_SHOT_STEP_WAIT = 2,
    /* Read the active window's box now; then oc_shot_flow_sampled. */
    OC_SHOT_STEP_SAMPLE = 3,
    /* Take the chat window off the screen; then oc_shot_flow_hidden. */
    OC_SHOT_STEP_HIDE = 4,
    /* Let the user pick (flow->pick_window: a window by click, else a
     * rectangle by dragging); then oc_shot_flow_selected. */
    OC_SHOT_STEP_SELECT = 5,
    /* Capture flow->target; then oc_shot_flow_grabbed. */
    OC_SHOT_STEP_GRAB = 6,
    /* Bring the chat window back and to the front, show the picture;
     * then oc_shot_flow_reviewed. */
    OC_SHOT_STEP_REVIEW = 7,
    /* Ask the running wait or capture to stop; its result ends the flow. */
    OC_SHOT_STEP_STOP = 8,
    /* Over (flow->end says how). Bring the chat window back when
     * flow->hidden; the flow is idle again. */
    OC_SHOT_STEP_END = 9
} oc_shot_step;

typedef enum oc_shot_end {
    OC_SHOT_END_NONE = 0,
    /* Attach: the picture belongs to flow->session_key's draft. */
    OC_SHOT_END_ATTACH = 1,
    /* Discard in the review: the picture is freed. */
    OC_SHOT_END_DISCARDED = 2,
    /* Cancelled before a picture existed. */
    OC_SHOT_END_CANCELLED = 3,
    /* The capture failed (no memory, no screen). */
    OC_SHOT_END_FAILED = 4,
    /* Apply in the requester: the defaults were saved, nothing was
     * captured (0.9.37; flow->options are the new defaults). */
    OC_SHOT_END_APPLIED = 5
} oc_shot_end;

/* What is captured. */
typedef struct oc_shot_target {
    /* 1: the whole screen; rect is not used. */
    int whole;
    oc_shot_rect rect;
    /* The public screen rect belongs to ("": the front screen at the
     * moment of the capture). */
    char screen[OC_SHOT_SCREEN_CAPACITY];
} oc_shot_target;

/* What the trigger saw. */
typedef struct oc_shot_trigger {
    oc_shot_origin origin;
    /* OC_SHOT_ORIGIN_HOTKEY: the mode of the key that was pressed. */
    oc_shot_mode mode;
    /* The open chat (the draft the picture may join). */
    const char *session_key;
    /* The chat window is on a screen now (not iconified, not closed). */
    int window_visible;
    /* Nothing can be attached now (no identity, read-only archive). */
    int refused;
    /* The open chat's draft can take no further picture (0.9.32: four
     * attached, or the memory budget used): the text id said instead of
     * capturing; 0 when it can. */
    unsigned long refusal;
} oc_shot_trigger;

typedef struct oc_shot_flow {
    oc_shot_phase phase;
    oc_shot_origin origin;
    oc_shot_options options;
    char session_key[OC_SHOT_SESSION_CAPACITY];
    oc_shot_target target;
    /* OC_SHOT_STEP_WAIT. */
    unsigned long wait_ticks;
    int counting;
    /* OC_SHOT_STEP_SELECT. */
    int pick_window;
    /* The chat window was on a screen at the trigger. */
    int window_visible;
    /* The requester may capture (0: only Apply and Cancel; the settings
     * menu item while nothing can be attached). */
    int capture_allowed;
    /* The trigger was refused for want of a device identity (B-W20). */
    int refused;
    /* This flow took it off the screen (bring it back at the end). */
    int hidden;
    /* The window to capture is the chat window itself: it is not hidden. */
    int target_own;
    /* A stop was requested; the running step's result ends the flow. */
    int stopping;
    /* Steps done, so the order below is decided in one place. */
    int delayed;
    int sampled;
    int hide_settled;
    int selected;
    int select_settled;
    oc_shot_end end;
} oc_shot_flow;

void oc_shot_flow_init(oc_shot_flow *flow);
/* A capture is under way (another trigger is ignored). */
int oc_shot_flow_active(const oc_shot_flow *flow);
/*
 * The chat window may show that a capture is under way (lock Screenshot,
 * offer Abbrechen, count down): only while the user is asked or waited
 * for, that is with the options or the review open and during the
 * countdown. From there to the end of the capture the window must look
 * exactly as it did, or the picture would show AmiCrab reacting to its own
 * screenshot; the hotkey without a delay never shows anything before the
 * review.
 */
int oc_shot_flow_visible(const oc_shot_flow *flow);

/*
 * Button, hotkey or settings item. Ignored (OC_SHOT_STEP_NONE) while a
 * capture is under way; button and hotkey also without an open chat or
 * when trigger->refused. The button opens the options first, starting
 * from `options` (the saved defaults); a hotkey captures at once with
 * oc_shot_hotkey_options(options, trigger->mode). The settings item opens
 * the options in any case, with Capture only when a capture could start
 * (an open chat, nothing refused).
 */
oc_shot_step oc_shot_flow_trigger(oc_shot_flow *flow, const oc_shot_trigger *trigger,
    const oc_shot_options *options);

/*
 * B-W20 (1.0.20): what a button or hotkey press says when
 * oc_shot_flow_trigger gave OC_SHOT_STEP_NONE for it: MSG_SHOT_NO_IDENTITY
 * while trigger->refused (no device identity yet), else MSG_SHOT_NO_CHAT.
 */
unsigned long oc_shot_trigger_none_text(const oc_shot_trigger *trigger);
/* Why the options requester has Capture off (flow->capture_allowed == 0):
 * MSG_SHOT_NO_IDENTITY when the trigger was refused, else
 * MSG_SHOT_OPTIONS_FULL (message full or no chat). */
unsigned long oc_shot_flow_capture_off_text(const oc_shot_flow *flow);

/*
 * The options requester closed. CAPTURE starts the capture with these
 * options, once (ignored, ending as cancelled, when the requester may not
 * capture); APPLY ends the flow as OC_SHOT_END_APPLIED with flow->options
 * the options to save; CANCEL ends it as cancelled. Neither CAPTURE nor
 * CANCEL changes any default: saving is the caller's, on APPLY only.
 */
oc_shot_step oc_shot_flow_options(oc_shot_flow *flow, oc_shot_choice choice,
    const oc_shot_options *options);
/* The wait ended (completed = 0: it was stopped or could not run). */
oc_shot_step oc_shot_flow_waited(oc_shot_flow *flow, int completed);
/* The active window (valid = 0: there is none; the whole screen is taken).
 * own: it is the chat window. */
oc_shot_step oc_shot_flow_sampled(oc_shot_flow *flow, int valid, int own,
    const oc_shot_rect *rect, const char *screen);
/* The chat window left the screen (hidden = 0: it could not; it stays). */
oc_shot_step oc_shot_flow_hidden(oc_shot_flow *flow, int hidden);
/* The pick ended: a rectangle or window box on `screen`, or cancelled. */
oc_shot_step oc_shot_flow_selected(oc_shot_flow *flow, int picked,
    const oc_shot_rect *rect, const char *screen);
/* The capture ended: 1 a picture exists, 0 failed or stopped. */
oc_shot_step oc_shot_flow_grabbed(oc_shot_flow *flow, int ok);
/* The review closed: Attach or Discard. */
oc_shot_step oc_shot_flow_reviewed(oc_shot_flow *flow, int attach);
/*
 * The user cancels (Abbrechen, quitting). With a requester, a pick or a
 * review open the flow ends at once (the caller closes what is open and
 * frees a reviewed picture); a running wait or capture is asked to stop.
 */
oc_shot_step oc_shot_flow_cancel(oc_shot_flow *flow);

/*
 * A wait or capture that has not reported back for this long beyond its
 * own wait is taken for stuck: the chat window is brought back and the
 * user is told, whatever became of the capture (1/50 s).
 */
#define OC_SHOT_WORK_LIMIT_TICKS (45UL * OC_SHOT_TICKS_PER_SECOND)

/* 1 when work started at `started` with a wait of wait_ticks is overdue at
 * `now` (a clock that went backwards is not overdue). */
int oc_shot_work_overdue(unsigned long started, unsigned long now, unsigned long wait_ticks);

/* The status line for an ended flow (a text id; 0: none). */
unsigned long oc_shot_end_text(oc_shot_end end);

/* --- The cue of a refused press (0.9.33) ---------------------------------- */

/*
 * A press of the hotkey or the Screenshot button that cannot capture
 * because the message already has OC_CHAT_ATTACH_PER_MESSAGE pictures is
 * answered by a short framed text on the screen in front (the notice of
 * oc_shot_cue_amiga.h: it takes no input and is not activated, so the
 * program in front keeps its focus; the window may be iconified). Nothing
 * is captured, no requester opens, the draft stays as it is; the status
 * line says it as before (also when the cue cannot be shown).
 *
 * The cue goes after OC_SHOT_REFUSAL_CUE_TICKS. A refused press while it
 * is shown only starts that time again. A press that may capture while
 * it is shown takes it away first and the capture starts
 * OC_SHOT_NOTICE_CLEAR_TICKS later, the time the programs below it get to
 * redraw what it covered, so it never reaches a picture; presses during
 * that wait are ignored. Times are 1/50 s; a clock that went backwards
 * makes everything due.
 */
#define OC_SHOT_REFUSAL_CUE_TICKS (5UL * OC_SHOT_TICKS_PER_SECOND / 2UL)

typedef struct oc_shot_refusal {
    /* The cue is on the screen since `since`; refused presses seen
     * while it was (the first included). */
    int shown;
    unsigned long since;
    unsigned long presses;
    /* A capture waits for the screen under the taken cue. */
    int pending;
    oc_shot_origin pending_origin;
    unsigned long pending_since;
} oc_shot_refusal;

typedef enum oc_shot_refusal_go {
    /* Capture now. */
    OC_SHOT_REFUSAL_GO_NOW = 0,
    /* Take the cue away now; the capture follows (oc_shot_refusal_step). */
    OC_SHOT_REFUSAL_GO_CLEAR = 1,
    /* A capture waits already: this press does nothing. */
    OC_SHOT_REFUSAL_GO_IGNORE = 2
} oc_shot_refusal_go;

typedef enum oc_shot_refusal_event {
    OC_SHOT_REFUSAL_NONE = 0,
    /* The cue's time is over: take it away. */
    OC_SHOT_REFUSAL_CLOSE = 1,
    /* The waiting capture starts now (*origin). */
    OC_SHOT_REFUSAL_START = 2
} oc_shot_refusal_event;

void oc_shot_refusal_init(oc_shot_refusal *refusal);
/* A refused press at now. 1: open the cue (then oc_shot_refusal_opened);
 * 0: it is shown already and stays for the full time again. */
int oc_shot_refusal_press(oc_shot_refusal *refusal, unsigned long now);
/* Whether the cue could be opened (0: the status line alone says it). */
void oc_shot_refusal_opened(oc_shot_refusal *refusal, int shown);
/* A press that may capture. */
oc_shot_refusal_go oc_shot_refusal_capture(oc_shot_refusal *refusal, oc_shot_origin origin,
    unsigned long now);
/* Called now and then: what is due at now (at most one thing). */
oc_shot_refusal_event oc_shot_refusal_step(oc_shot_refusal *refusal, unsigned long now,
    oc_shot_origin *origin);
/* Ticks until the next oc_shot_refusal_step has something to do (at least
 * 1), or 0 when nothing is shown and nothing waits. */
unsigned long oc_shot_refusal_wake(const oc_shot_refusal *refusal, unsigned long now);
/* Exit: nothing shown (the caller closed it), nothing waits. */
void oc_shot_refusal_reset(oc_shot_refusal *refusal);

#endif
