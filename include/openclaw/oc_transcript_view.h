#ifndef OPENCLAW_OC_TRANSCRIPT_VIEW_H
#define OPENCLAW_OC_TRANSCRIPT_VIEW_H

#include <stddef.h>

/*
 * Platform-free rules of the painted transcript: its view geometry, the
 * follow/anchor scroll policy, mouse selection, and which rows a repaint
 * must draw. oc_transcript_layout.h wraps the text into visual lines;
 * oc_transcript_amiga.c paints them and carries out these decisions;
 * tests/test_transcript_view.c pins them. Lines are visual (wrapped)
 * lines, offsets are byte offsets into the shown text.
 */

/* --- geometry --------------------------------------------------------- */

/* The last top line that still fills the view (0 when all lines fit). */
unsigned long oc_tv_last_top(unsigned long total, unsigned long visible);

/*
 * The view of line_count wrapped lines in an area of area_height pixels
 * with a font of font_height pixels (0: no font yet). total and visible
 * are at least 1; top is clamped so that the view stays filled.
 */
void oc_tv_metrics(unsigned long line_count, unsigned int font_height,
    unsigned int area_height, unsigned long *top, unsigned long *total,
    unsigned long *visible);

/* The usable wrap width: italic leans right by up to half the ascent, so
 * it keeps that much (plus one pixel) free. At least 1. */
int oc_tv_wrap_limit(int width, int italic, int baseline);

/* --- follow/anchor scrolling -------------------------------------------- */

/*
 * The view the window wants: the newest lines while following, else the
 * reader's position as its distance from the end (text inserted above,
 * like an older page, then keeps the reader's lines in place). Only
 * explicit scroll input changes it; every other change of the view (a
 * rewrap, a late relayout, clamping) is returned to it.
 */
typedef struct oc_tv_follow {
    int follow;
    /* Reader's distance from the end, in lines (0: none). */
    unsigned long anchor_tail;
    /* The top line the window last set or accepted. */
    unsigned long set_first;
    /* View geometry seen by the last check. */
    unsigned long seen_total;
    unsigned long seen_visible;
    /* Consecutive window checks without any view change since the last
     * contents; older pages load only on a settled view. */
    unsigned int settled_checks;
    /* Explicit scroll input arrived since the last check (scroller, wheel,
     * cursor/page keys, a selection drag past an edge). */
    int user_input;
    /* A resize or relayout rewrapped the text since the last check. */
    int relayout;
} oc_tv_follow;

void oc_tv_follow_init(oc_tv_follow *follow);

/* The wanted top line for a view of total lines with visible rows. */
unsigned long oc_tv_wanted_first(const oc_tv_follow *follow, unsigned long total,
    unsigned long visible);

typedef enum oc_tv_check {
    /* Nothing moved since the last check. */
    OC_TV_CHECK_SAME = 0,
    /* Explicit scroll input moved the view: it is the new wanted view
     * (following when it shows the newest line). */
    OC_TV_CHECK_USER = 1,
    /* The view moved by itself away from the wanted view: scroll to
     * *want, then report the top actually set (oc_tv_follow_scrolled). */
    OC_TV_CHECK_CORRECT = 2,
    /* The view changed but already shows the wanted lines: accepted. */
    OC_TV_CHECK_GADGET = 3
} oc_tv_check;

/*
 * One view check (after input, worker events and timer ticks). user says
 * explicit scroll input arrived since the last check. Updates the policy
 * state; *want is set for OC_TV_CHECK_CORRECT. Only a change is
 * corrected: a view clamped after the last correction stays.
 */
oc_tv_check oc_tv_follow_check(oc_tv_follow *follow, unsigned long first,
    unsigned long total, unsigned long visible, int user, unsigned long *want);

/* The window set the view's top line to first. */
void oc_tv_follow_scrolled(oc_tv_follow *follow, unsigned long first);

/* The window applied the wanted view for total/visible. */
void oc_tv_follow_applied(oc_tv_follow *follow, unsigned long total,
    unsigned long visible);

/* After a check: a change restarts the settle count, a quiet window check
 * advances it (up to 3). */
void oc_tv_follow_settle(oc_tv_follow *follow, int changed, int window_check);

/* New contents: unsettled; FOLLOW contents also follow the newest line. */
void oc_tv_follow_contents(oc_tv_follow *follow, int follow_newest);

/* Explicit scroll input (the scroller, the wheel, cursor/page keys). */
void oc_tv_follow_user_scrolled(oc_tv_follow *follow);
/* A selection drag scrolled past an edge: the reader stops following. */
void oc_tv_follow_dragged(oc_tv_follow *follow);
/* A resize or relayout rewrapped the text. */
void oc_tv_follow_relayout(oc_tv_follow *follow);
/*
 * The window's check with the input gathered since the last one
 * (oc_tv_follow_check with user_input, which is taken).
 */
oc_tv_check oc_tv_follow_track(oc_tv_follow *follow, unsigned long first,
    unsigned long total, unsigned long visible, unsigned long *want);
/* SCROLLLOG= reason of a correction: "resize" after a relayout, else
 * "settle" while following, else "anchor". */
const char *oc_tv_follow_correct_reason(const oc_tv_follow *follow);
/* After the check (oc_tv_follow_settle); the relayout is taken. */
void oc_tv_follow_tracked(oc_tv_follow *follow, int changed, int window_check);
/*
 * The view asks for the next older page: it settled after the last
 * contents, and a reader scrolled up to the top (a following view at the
 * top merely shows a transcript shorter than the window).
 */
int oc_tv_follow_wants_older(const oc_tv_follow *follow, unsigned long first,
    unsigned long total, unsigned long visible);

/* --- selection ---------------------------------------------------------- */

typedef struct oc_tv_selection {
    /* The left button is down over the transcript. */
    int selecting;
    /* Where the button went down. */
    size_t anchor;
    /* The marked bytes [start, end); empty when start >= end. */
    size_t start;
    size_t end;
} oc_tv_selection;

/*
 * Marks [start, end) (either order). 0 when that is already marked;
 * else 1 with the previous range in old_start and old_end (the painter
 * toggles both ranges: shared pixels are toggled twice and stay marked).
 */
int oc_tv_select(oc_tv_selection *selection, size_t start, size_t end,
    size_t *old_start, size_t *old_end);

/* Bytes that belong to a word for a double click: digits, letters, '_'
 * and every byte from 0x80 (Latin-1 letters and symbols alike). */
int oc_tv_word_byte(unsigned char byte);

/*
 * The double-clicked word at offset in text (length bytes); past the end
 * means the last byte. A non-word byte selects just itself. 0 (no change)
 * for an empty text or a line end.
 */
int oc_tv_word_at(const char *text, size_t length, size_t offset,
    size_t *start, size_t *end);

/*
 * A press (pressed 1), drag (1) or release (0) at offset. A drag or
 * release without an earlier press does nothing (0). Else 1 with the range
 * from the anchor to offset in start and end; a release ends the drag.
 */
int oc_tv_select_track(oc_tv_selection *selection, size_t offset, int pressed,
    size_t *start, size_t *end);

/*
 * New contents replace old_text (NULL: none). A selection survives only
 * while its bytes and everything before them are unchanged. 0 when it
 * was dropped (the painter must repaint the rows it marked).
 */
int oc_tv_selection_keep(oc_tv_selection *selection, const char *old_text,
    const char *new_text);

/* The marked text inside text, for the clipboard. 0 when nothing (or no
 * longer anything inside text) is marked. */
int oc_tv_marked(const oc_tv_selection *selection, const char *text,
    size_t *start, size_t *length);

/* A second click this close (pixels per axis) can be a double click. */
#define OC_TV_DOUBLE_CLICK_SLOP 4
int oc_tv_click_near(int x0, int y0, int x1, int y1);

/*
 * Where a press or drag at (x, y) relative to the painted area lands.
 * While selecting, a drag above or below the area scrolls one line per
 * event (returns 1 when *top moved) and lands at the start of the top line
 * or the end of the bottom line (*x becomes 0 or 0x7FFF). Otherwise y is
 * clamped to 0 and mapped to a line. font_height must be at least 1.
 */
int oc_tv_drag(int selecting, int *x, int y, unsigned int area_height,
    unsigned int font_height, unsigned long *top, unsigned long total,
    unsigned long visible, unsigned long *line);

/* --- repainting ----------------------------------------------------------- */

typedef struct oc_tv_paint_plan {
    /* Repaint every row (first paint, damage, a jump of a full page). */
    int full;
    /* Lines to scroll the shown pixels by first: > 0 moves the contents
     * up (the view moved down), < 0 down, 0 none. */
    long scroll;
    /* After scrolling down the contents: rows 0..head_rows-1 uncovered. */
    unsigned long head_rows;
    /* Rows from..visible-1 drawn last (uncovered rows and changed text);
     * from == visible draws none. */
    unsigned long from;
} oc_tv_paint_plan;

/*
 * The least drawing that brings a view drawn at drawn_top up to top: a
 * move of less than a page scrolls the pixels and draws only the
 * uncovered rows; text changed from visual line dirty_from (OC_TL_NONE:
 * none) is redrawn from its row. If scrolling damaged the layer the
 * painter still falls back to a full repaint.
 */
void oc_tv_plan(int drawn_valid, unsigned long drawn_top, unsigned long top,
    unsigned long visible, unsigned long dirty_from, oc_tv_paint_plan *plan);

#endif
