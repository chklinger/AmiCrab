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

struct oc_transcript_layout;

/*
 * The visual line that shows byte offset: the first of the lines starting
 * at the greatest start not after offset (the first row of a picture whose
 * rows share one start). 0 for an empty or invalid layout.
 */
unsigned long oc_tv_line_of(const struct oc_transcript_layout *layout, size_t offset);

/* Bytes old_text and new_text share at their start. */
size_t oc_tv_common_prefix(const char *old_text, const char *new_text);

/*
 * Where byte offset of old_text is in new_text (0.9.40): unchanged while
 * everything before it is; moved by the length difference while
 * everything from it on is (text inserted or removed above, like an older
 * page); otherwise just after the occurrence of the OC_TV_CONTEXT bytes
 * before it (at least 8) that ends nearest to it. Without one, the start
 * of the line holding the first changed byte: never after where the
 * offset belongs, so a reply's beginning is not skipped.
 */
#define OC_TV_CONTEXT 40U
size_t oc_tv_relocate(const char *old_text, const char *new_text, size_t offset);

/*
 * One text change, measured once (1.0.20, #32): both lengths, the common
 * prefix and the common suffix (never overlapping the prefix). The window
 * measures each new text once and hands the result to every step that
 * carries something across it (oc_tv_follow_text_with,
 * oc_tv_selection_keep_with, oc_tl_update_at) instead of each walking
 * both texts again. NULL texts count as empty; old_text NULL gives prefix
 * and suffix 0.
 */
typedef struct oc_tv_change {
    size_t old_length;
    size_t new_length;
    size_t prefix;
    size_t suffix;
} oc_tv_change;

void oc_tv_change_of(oc_tv_change *change, const char *old_text, const char *new_text);
/* oc_tv_relocate with change = oc_tv_change_of(old_text, new_text). */
size_t oc_tv_relocate_with(const oc_tv_change *change, const char *old_text,
    const char *new_text, size_t offset);

/* The start of the line that holds offset (just after its '\n'). */
size_t oc_tv_line_start(const char *text, size_t offset);

/*
 * The view the window wants: the newest lines while following, else the
 * reader's position as its distance from the end (text inserted above,
 * like an older page, then keeps the reader's lines in place). Only
 * explicit scroll input changes it; every other change of the view (a
 * rewrap, a late relayout, clamping) is returned to it.
 *
 * With a layout (0.9.40) a following view that pinned a reply stops at
 * the reply's first line, and a reader's position is the byte at the top
 * line (see the fields below); the line rules remain the fallback.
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
    /*
     * Smart follow (0.9.40). The wrap of the shown text (the painter's;
     * NULL or invalid: only the line rules above apply).
     *
     * pin: an incoming reply arrived while the view showed the newest
     * line. The view follows the reply only until its first line
     * (pin_offset, a byte of the shown text) is the top line, then holds
     * it there while the reply grows below. Relocated with every new
     * text (oc_tv_relocate), so a rewrap, the live reply becoming the
     * final entry, or the history refresh replacing it keep its start.
     * A reader's scroll parks it (it applies only while following);
     * back at the newest line it holds again while its first line is
     * still in view, else it is dropped.
     *
     * read: a reader's position as the byte at the start of the top line
     * and the rows into it (a picture's rows), relocated likewise: text
     * added below or inserted above leaves the reader's lines in place.
     *
     * news: reply text arrived below the view since it last showed the
     * newest line (the window's down arrow).
     */
    const struct oc_transcript_layout *layout;
    int pin;
    size_t pin_offset;
    int read;
    size_t read_offset;
    unsigned long read_rows;
    int news;
    /*
     * Stable reader position (1.0.16). reply: a reply is open (its first
     * text arrived, the window has not ended it with
     * oc_tv_follow_reply_done); later output of the same run (a tail merge
     * that took the live text away, the next live draw, the final entry,
     * the history refresh) is more of it and never pins a later line.
     *
     * hold: a following view during a reply never moves back by itself.
     * The byte at its top line (top_offset, top_rows rows into it) is
     * relocated with every new text; while the text shrinks for a moment
     * (the live text replaced by the final answer, a tail merge before the
     * next live draw) the view keeps that line at the top and the window
     * shows empty rows below (oc_tv_follow_floor). Explicit scrolling ends
     * it; back at the newest line during the reply it holds again.
     */
    int reply;
    int hold;
    int top_known;
    size_t top_offset;
    unsigned long top_rows;
    /* The top line was rewritten or removed by the last text: held by its
     * line number (the lines above it are unchanged) until the window
     * sets the view again. */
    int top_by_line;
    unsigned long top_line;
    /* The last text changed bytes up to news_end: news when that end is
     * below the view the window then shows (oc_tv_follow_arrow). */
    int news_pending;
    size_t news_end;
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

/* The wrap the byte anchors are resolved with (stays the caller's). */
void oc_tv_follow_set_layout(oc_tv_follow *follow, const struct oc_transcript_layout *layout);

/*
 * Contents that start over at the newest line (another chat, a cleared or
 * new one, the user's own message): following, no pin, no reader anchor,
 * no news.
 */
void oc_tv_follow_newest(oc_tv_follow *follow);

/* How the shown text changes (oc_tv_follow_text). */
typedef enum oc_tv_text {
    /* Nothing arrives for the reader (an older page, a marker, a picture
     * loaded): the anchors are only relocated. */
    OC_TV_TEXT_ANCHOR = 0,
    /* More of a reply already shown (the next live draw, its final entry,
     * the history refresh after it): the anchors are relocated. */
    OC_TV_TEXT_MORE = 1,
    /* A reply begins (the first live draw, a reply or notice without a
     * live one before it, messages a tail merge brought): pinned when the
     * view shows the newest line. */
    OC_TV_TEXT_REPLY = 2
} oc_tv_text;

/*
 * old_text (NULL: none) is about to become new_text, the view now shows
 * first/total/visible of old_text and the layout still holds old_text's
 * wrap. Call before the painter takes new_text. Relocates pin and reader
 * anchor; MORE and REPLY mark news when bytes from the last row in view
 * on changed; REPLY pins its first new line (never above the line at the
 * top of the view) when the view shows the newest line and no earlier
 * reply is held above.
 */
void oc_tv_follow_text(oc_tv_follow *follow, const char *old_text, const char *new_text,
    oc_tv_text kind, unsigned long first, unsigned long total, unsigned long visible);
/* The same with the change already measured (oc_tv_change_of). */
void oc_tv_follow_text_with(oc_tv_follow *follow, const char *old_text, const char *new_text,
    const oc_tv_change *change, oc_tv_text kind, unsigned long first, unsigned long total,
    unsigned long visible);

/* The down arrow: reply text below a view that does not show the newest
 * line. A view at the bottom clears the news. Call after the window set
 * the view of a new text: changed text ending below it is news (1.0.16:
 * also when the change began in view). */
int oc_tv_follow_arrow(oc_tv_follow *follow, unsigned long first, unsigned long total,
    unsigned long visible);

/* The arrow (or End) was clicked: follow the newest line again. */
void oc_tv_follow_bottom(oc_tv_follow *follow);

/* The open reply is complete (its run ended and what follows it is
 * shown): the next REPLY text may pin anew. Pin and hold stay. */
void oc_tv_follow_reply_done(oc_tv_follow *follow);

/*
 * The line count the window keeps at least for a view whose top is
 * first (1.0.16): first + visible while a following view holds (so a
 * shorter text leaves empty rows instead of moving the view), else 0.
 */
unsigned long oc_tv_follow_floor(const oc_tv_follow *follow, unsigned long first,
    unsigned long visible);

/* The pinned reply's first line in the current wrap; 0 when there is no
 * pin (or no layout). */
int oc_tv_follow_pin_line(const oc_tv_follow *follow, unsigned long *line);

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
/* The same with the change already measured (oc_tv_change_of). */
int oc_tv_selection_keep_with(oc_tv_selection *selection, const oc_tv_change *change);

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
