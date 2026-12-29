#ifndef OPENCLAW_OC_CHAT_SPLIT_H
#define OPENCLAW_OC_CHAT_SPLIT_H

#include <stddef.h>

/*
 * The chat window's two movable dividers (0.9.36), without AmigaOS:
 *
 *  - the tree bar between the session tree (left) and the conversation
 *    (right), dragged left and right;
 *  - the composer bar between the transcript (above) and the status line,
 *    composer and buttons (below), dragged up and down.
 *
 * A divider is pressed with the left button, a reversible guide follows
 * the pointer while the button is held, and the new split is applied once
 * on release (oc_split_step). A double click on a divider puts it back to
 * the default layout; Esc or the right button during a drag cancels it.
 *
 * A split is a pair of layout weights for the first pane (tree,
 * transcript) and the second (conversation, composer), each 1 .. 100:
 * layout.gadget 47 clamps a child's weight to 100 and gives the first of
 * two weighted children floor(room * first / (first + second)) pixels, the
 * second the rest (measured natively with layout.gadget 47.32).
 * The pair is chosen so that this lands on the pixel the guide showed and
 * its ratio stays closest to the guide's proportion, which then holds when
 * the window is resized. 0:0 is the default layout (tree 32:68, the
 * composer at its established fixed height). The pairs are kept per screen
 * resolution (oc_split_store) in their own ENV:/ENVARC: variable, so
 * Companion.prefs is never touched.
 *
 * oc_chat_split_amiga measures the gadgets, draws the guide, sets the
 * pointer, applies the weights to the ReAction layout and loads and saves
 * the store. tests/test_chat_split.c pins these rules.
 */

/* layout.gadget's largest effective weight. */
#define OC_SPLIT_WEIGHT_MAX 100U

enum {
    OC_SPLIT_NONE = 0,
    OC_SPLIT_TREE = 1,
    OC_SPLIT_COMPOSER = 2,
    OC_SPLIT_BARS = 3
};

/* One split: the two panes' weights; 0:0 = the default layout. */
typedef struct oc_split_weights {
    unsigned int first;
    unsigned int second;
} oc_split_weights;

/* The two splits. */
typedef struct oc_split_pos {
    oc_split_weights tree;
    oc_split_weights composer;
} oc_split_pos;

/* 1 when w is a split (not the default). */
int oc_split_weights_set(const oc_split_weights *w);

/* The tree's default share (the 0.9.35 layout weights 32:68). */
#define OC_SPLIT_TREE_DEFAULT_WEIGHT 32UL
#define OC_SPLIT_DETAIL_DEFAULT_WEIGHT 68UL

/*
 * One divider, measured along its axis (x for the tree bar, y for the
 * composer bar) in window coordinates:
 *  first_start/first_size  the first pane (tree group, transcript group);
 *  second_size             the other pane that shares the room (the
 *                          conversation column, the composer);
 *  zone_start/zone_end     where a press grabs the bar (end exclusive);
 *  cross_start/cross_end   the zone and the guide across the axis;
 *  min_first/min_second    the least sizes a drag may leave.
 */
typedef struct oc_split_axis {
    int present;
    long first_start;
    long first_size;
    long second_size;
    long zone_start;
    long zone_end;
    long cross_start;
    long cross_end;
    long min_first;
    long min_second;
} oc_split_axis;

typedef struct oc_split_frame {
    oc_split_axis bar[OC_SPLIT_BARS];
} oc_split_frame;

/* The bar under the pointer (OC_SPLIT_NONE: none). */
unsigned int oc_split_hit(const oc_split_frame *frame, long x, long y);

/* The first pane's size layout.gadget gives for w in total (as its
 * weights: each clamped to 1 .. OC_SPLIT_WEIGHT_MAX); 0 for the default. */
long oc_split_first_of(const oc_split_weights *w, long total);

/*
 * The weights for first of total: among all pairs 1..100 those whose
 * oc_split_first_of is nearest to first (exact where one exists), and of
 * them the one whose ratio is nearest to (first + 1/2) / total. total <= 0
 * gives 1:1.
 */
void oc_split_weights_for(long first, long total, oc_split_weights *w);

/* The first pane's share of the room in 1/1000 (for the proof log). */
unsigned long oc_split_permille(const oc_split_weights *w);

/*
 * The first pane's size for a pointer position during a drag: the pointer
 * minus the offset it had from the first pane's end when pressed, kept
 * between min_first and total - min_second (min_first when both do not
 * fit).
 */
long oc_split_clamp(long wanted, long total, long min_first, long min_second);

/* --- The divider's input --------------------------------------------------- */

typedef enum oc_split_event_kind {
    OC_SPLIT_EVENT_MOVE = 0,
    OC_SPLIT_EVENT_PRESS = 1,
    OC_SPLIT_EVENT_RELEASE = 2,
    /* The right button or Esc: a drag is cancelled. */
    OC_SPLIT_EVENT_CANCEL = 3,
    /* The window closed, iconified or was resized: everything is dropped. */
    OC_SPLIT_EVENT_LOST = 4
} oc_split_event_kind;

typedef struct oc_split_event {
    oc_split_event_kind kind;
    long x;
    long y;
    /* PRESS: Intuition's DoubleClick() with the previous press. */
    int double_click;
} oc_split_event;

/* What the window does for an event, in this order. */
typedef struct oc_split_plan {
    /* The event belongs to the divider; nothing else sees it. */
    int consumed;
    /* Set the window pointer: OC_SPLIT_NONE normal, OC_SPLIT_TREE
     * east-west resize, OC_SPLIT_COMPOSER north-south resize. */
    int pointer_change;
    unsigned int pointer;
    /* Erase the guide shown at erase_at, then draw it at draw_at (on bar). */
    unsigned int bar;
    int erase;
    long erase_at;
    int draw;
    long draw_at;
    /* Keep the right button away from the menus during a drag (set at
     * the press, restored when the drag ends). */
    int trap_begin;
    int trap_end;
    /* Apply weights to bar (0:0 = default) and save the store. */
    int commit;
    oc_split_weights weights;
    int reset;
} oc_split_plan;

typedef struct oc_split_ctl {
    /* The bar the pointer is over and the pointer shown. */
    unsigned int hover;
    unsigned int pointer;
    /* The drag: its bar (0 none), the room, the pointer's offset from the
     * guide, the first pane's size at the press and now. */
    unsigned int drag;
    long first_start;
    long total;
    long min_first;
    long min_second;
    long grab;
    long guide_offset;
    long press_first;
    long first;
    int guide_shown;
    long guide_at;
    /* The last press that did not move a bar (for the double click). */
    unsigned int last_press;
} oc_split_ctl;

void oc_split_ctl_init(oc_split_ctl *ctl);

/* One event against the window's current frame; ctl is updated. */
void oc_split_step(oc_split_ctl *ctl, const oc_split_frame *frame,
    const oc_split_event *event, oc_split_plan *plan);

/* --- Least sizes ------------------------------------------------------------ */

/* What the minimums depend on (oc_chat_window_layout and the screen). */
typedef struct oc_split_metrics {
    unsigned long window_width;
    unsigned long window_height;
    unsigned long screen_width;
    unsigned long screen_height;
    unsigned int font_height;
    /* The 0.9.35 least transcript size (oc_chat_window_layout_for). */
    unsigned long transcript_min_width;
    unsigned long transcript_min_height;
    /* The composer's established fixed height. */
    unsigned long composer_height;
} oc_split_metrics;

typedef struct oc_split_limits {
    /* Layout minimums (CHILD_MinWidth/Height): never above the 0.9.35
     * values, so the window can always shrink as far as before. */
    unsigned long sidebar_min_width;
    unsigned long transcript_min_width;
    unsigned long transcript_min_height;
    unsigned long composer_min_height;
    /* How far a drag may go (the layout can still squeeze a pane below
     * these when the window itself is made smaller). */
    unsigned long drag_min_transcript_height;
    /* The bars' thickness: thinner on lores and non-interlaced screens. */
    unsigned long tree_bar_width;
    unsigned long composer_bar_height;
    /* The guide's thickness. */
    unsigned long guide;
} oc_split_limits;

void oc_split_limits_for(const oc_split_metrics *metrics, oc_split_limits *limits);

/* --- The store: one split per screen resolution ---------------------------- */

#define OC_SPLIT_STORE_MAX 8U
/* Far more than OC_SPLIT_STORE_MAX formatted entries. */
#define OC_SPLIT_STORE_TEXT_CAPACITY 512U

typedef struct oc_split_entry {
    unsigned long width;
    unsigned long height;
    oc_split_pos pos;
} oc_split_entry;

/* Most recently changed first. */
typedef struct oc_split_store {
    unsigned int count;
    oc_split_entry entries[OC_SPLIT_STORE_MAX];
} oc_split_store;

void oc_split_store_init(oc_split_store *store);

/*
 * "AMICRAB-LAYOUT 1" and one "WIDTHxHEIGHT tree=A:B chat=A:B" line per
 * resolution ("0" for a default split). Unknown or malformed lines and out-of-range values are
 * skipped (a later version may add keys); a wrong first line gives an
 * empty store. Returns the entries read.
 */
unsigned int oc_split_store_parse(oc_split_store *store, const char *text, size_t length);

/* The text for store; its length, 0 when capacity is too small. */
size_t oc_split_store_format(const oc_split_store *store, char *output, size_t capacity);

/* The split for a resolution (defaults when none is kept). */
void oc_split_store_get(const oc_split_store *store, unsigned long width,
    unsigned long height, oc_split_pos *pos);

/* Keeps pos for the resolution as the most recent entry; an all-default
 * pos removes the entry. Returns 1 when the store changed. */
int oc_split_store_put(oc_split_store *store, unsigned long width, unsigned long height,
    const oc_split_pos *pos);

#endif
