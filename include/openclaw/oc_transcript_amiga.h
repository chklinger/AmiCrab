#ifndef OPENCLAW_OC_TRANSCRIPT_AMIGA_H
#define OPENCLAW_OC_TRANSCRIPT_AMIGA_H

#include <stddef.h>

#include <exec/tasks.h>
#include <exec/types.h>
#include <graphics/text.h>
#include <intuition/intuition.h>
#include <utility/hooks.h>

#include "openclaw/oc_transcript_layout.h"
#include "openclaw/oc_transcript_style.h"
#include "openclaw/oc_transcript_view.h"

/*
 * The painted chat transcript: a read-only space.gadget whose render hook
 * draws the text with the system's own calls (Text() in the screen font,
 * SetSoftStyle() for bold/italic, RectFill() for the background and a
 * COMPLEMENT RectFill() for marked bytes), plus its scroller. One wrap
 * cache (oc_transcript_layout.h) serves painting, hit testing and
 * selection, so all three use the same geometry and font. The rules come
 * from oc_transcript_view.h.
 *
 * A figure line (oc_transcript_figure.h) shows its label and then its
 * picture's rows; the picture comes from the figure callback, one row of
 * lines at a time, so scrolling, partial repaints and the render hook
 * draw it exactly like text rows.
 *
 * A code line (oc_transcript_code.h, 0.9.38) is drawn in a fixed-width
 * font: the screen font itself when it is not proportional, otherwise
 * the ROM's topaz 8 (when it fits the row), in plain style and the role's
 * pen, one column right of the edge, with a two-pixel bar in the screen's
 * fill pen at the left so a block stands out from the text around it.
 *
 * Resources and who owns them:
 *  - the shown text: handed over with oc_transcript_amiga_set_text (a
 *    malloc'd string, freed here when replaced or disposed);
 *  - the wrap cache: built and freed here;
 *  - up to two palette pens for user/assistant colours: obtained lazily on
 *    the screen given by oc_transcript_amiga_set_screen and released on
 *    that same screen (oc_transcript_amiga_set_appearance,
 *    oc_transcript_amiga_detach, oc_transcript_amiga_dispose), before
 *    the screen closes;
 *  - the render hook (oc_transcript_amiga_hook) for SPACE_RenderHook;
 *  - the code font, when topaz had to be opened for it: closed when the
 *    text font changes and in oc_transcript_amiga_detach/_dispose.
 * The window, the transcript space gadget and its scroller stay the
 * caller's; their current pointers are handed in as they change.
 *
 * Scrolling policy (follow/anchor) stays with the window: this module
 * reports and sets the view (top line, total lines, visible rows). The
 * fields are private to src/oc_transcript_amiga.c; the struct is public so
 * that the window can embed it without an allocation.
 */

/* Shown text could not be laid out for lack of memory: the caller shows
 * message_id (oc_text_ids.h) in its status line. May run in the render
 * hook's context. */
typedef void (*oc_transcript_report_fn)(void *user, unsigned long message_id);

/* The two text roles' styles and colours (oc_app_config). Index 0 is the
 * normal/assistant role, index 1 the own/user role. A non-system colour
 * is drawn with the nearest pen the colour chooser offers. */
typedef struct oc_transcript_appearance {
    oc_transcript_style_spec styles[2];
    int user_system_color;
    unsigned long user_rgb;
    int assistant_system_color;
    unsigned long assistant_rgb;
} oc_transcript_appearance;

/*
 * Draws `lines` rows of the picture of figure id from its row src_y at
 * left/top, at most max_width pixels wide (0.9.30; the window's
 * oc_chat_thumb_amiga_draw). *width gets the pixels drawn across. 0 when
 * nothing was drawn: the rows then show the background. May run in the
 * render hook's context.
 */
typedef int (*oc_transcript_figure_fn)(void *user, struct RastPort *rp, unsigned long id,
    long left, long top, unsigned int src_y, unsigned int lines, unsigned int max_width,
    unsigned int *width);

/* A figure as it is shown now (oc_transcript_amiga_figures): its id, the
 * picture's box in window coordinates (top may lie above the painted
 * area when the view starts inside the picture) and the rows of it in
 * view. */
typedef struct oc_transcript_figure_seen {
    unsigned long id;
    struct IBox box;
    unsigned int rows_visible;
    unsigned int rows;
} oc_transcript_figure_seen;

/* Figures whose drawn width is remembered (the proof's boxes). */
#define OC_TRANSCRIPT_FIGURE_WIDTHS 8U

/* A code row as it is shown now (oc_transcript_amiga_code_rows): its
 * text's box in window coordinates (left is where the first column
 * starts) and its bytes in the shown text. */
typedef struct oc_transcript_code_seen {
    struct IBox box;
    unsigned long start;
    unsigned int length;
} oc_transcript_code_seen;

/* oc_transcript_amiga_input result bit: a drag scrolled the view (an
 * explicit scroll: the window stops following). */
#define OC_TRANSCRIPT_SCROLLED 1
/* ... a press on the down arrow (0.9.40): jump to the newest line. */
#define OC_TRANSCRIPT_ARROW 2

typedef struct oc_transcript_amiga {
    char *text;
    oc_transcript_layout layout;
    struct TextFont *layout_font;
    UWORD layout_width;
    int layout_key;
    /* Box and font of the last paint by the render hook. */
    struct TextFont *font;
    struct IBox area;
    int area_valid;
    UWORD width;
    UWORD height;
    ULONG top;
    ULONG total;
    ULONG visible;
    /* Lines the view keeps at least (1.0.16, oc_tv_follow_floor): empty
     * rows below a held view instead of moving it. 0: none. */
    ULONG floor_total;
    ULONG drawn_top;
    int drawn_valid;
    /* First visual line whose text changed since the last paint. */
    ULONG dirty_from;
    unsigned long paints;
    oc_transcript_appearance appearance;
    struct Screen *screen;
    struct Screen *pen_screen;
    ULONG pen_text;
    ULONG pen_background;
    ULONG pen_user;
    ULONG pen_assistant;
    ULONG pen_code_bar;
    LONG obtained_user;
    LONG obtained_assistant;
    oc_tv_selection selection;
    ULONG last_click_seconds;
    ULONG last_click_micros;
    WORD last_click_x;
    WORD last_click_y;
    int last_click_valid;
    /* Values last handed to the scroller, so unchanged ones are not redrawn. */
    int synced;
    ULONG synced_top;
    ULONG synced_total;
    ULONG synced_visible;
    struct Window *window;
    struct Gadget *gadget;
    struct Gadget *scroller;
    struct Hook render_hook;
    /* Font of code lines; code_font_opened when it was opened here. */
    struct TextFont *code_font;
    int code_font_opened;
    oc_transcript_report_fn report;
    void *report_user;
    /* Pictures of figure rows (0.9.30); without them figure rows stay
     * empty. The width last drawn per figure, for the proof. */
    oc_transcript_figure_fn figure;
    void *figure_user;
    unsigned long figure_ids[OC_TRANSCRIPT_FIGURE_WIDTHS];
    UWORD figure_widths[OC_TRANSCRIPT_FIGURE_WIDTHS];
    unsigned int figure_next;
    /* The down arrow (0.9.40): wanted by the window, drawn now, and its
     * box relative to the window when drawn. */
    int arrow_wanted;
    int arrow_drawn;
    struct IBox arrow_box;
    ULONG pen_shine;
    ULONG pen_shadow;
    /* The window's task (review A-36). The render hook paints only there;
     * on another task it clears its box, sets deferred and wakes the owner
     * with wake_signal, and the window repaints through
     * oc_transcript_amiga_take_deferred. */
    struct Task *owner;
    ULONG wake_signal;
    volatile int deferred;
} oc_transcript_amiga;

/* The struct must be zeroed first. */
void oc_transcript_amiga_init(oc_transcript_amiga *transcript,
    oc_transcript_report_fn report, void *user);

/* Who draws the pictures of figure rows (oc_transcript_figure.h). */
void oc_transcript_amiga_set_figures(oc_transcript_amiga *transcript,
    oc_transcript_figure_fn figure, void *user);

/* Every code row currently in view (at most capacity), top to bottom,
 * and the code font (*font may be NULL). Returns how many; 0 before a
 * paint. */
unsigned int oc_transcript_amiga_code_rows(const oc_transcript_amiga *transcript,
    oc_transcript_code_seen *seen, unsigned int capacity, struct TextFont **font);

/* Every figure currently in view (at most capacity), top to bottom.
 * Returns how many; 0 before a paint. */
unsigned int oc_transcript_amiga_figures(const oc_transcript_amiga *transcript,
    oc_transcript_figure_seen *seen, unsigned int capacity);

/* The pictures still to be loaded (oc_figure_parse_pending_at) on the
 * lines in view and `margin` lines around them, nearest to the view first
 * (at most capacity): their message's seq and, when indexes is not NULL,
 * their index in the message. 0 before a paint. */
unsigned int oc_transcript_amiga_pending(const oc_transcript_amiga *transcript,
    unsigned long margin, unsigned long *seqs, unsigned int *indexes, unsigned int capacity);

/* Styles and colours; drops obtained pens, the next paint is full. */
void oc_transcript_amiga_set_appearance(oc_transcript_amiga *transcript,
    const oc_transcript_appearance *appearance);

/* The screen pens are obtained on (the window's screen). */
void oc_transcript_amiga_set_screen(oc_transcript_amiga *transcript,
    struct Screen *screen);

/* The space gadget the hook paints and its scroller (after creation). */
void oc_transcript_amiga_set_gadgets(oc_transcript_amiga *transcript,
    struct Gadget *gadget, struct Gadget *scroller);

/* The open window (NULL while iconified or before it opened). */
void oc_transcript_amiga_set_window(oc_transcript_amiga *transcript,
    struct Window *window);

/* The box may have moved (resize, relayout, reopened window): the next
 * render hook call reports it and paints everything. */
void oc_transcript_amiga_invalidate(oc_transcript_amiga *transcript);

/* The scroller must be set again on the next sync (reopened window). */
void oc_transcript_amiga_unsync(oc_transcript_amiga *transcript);

/* The window failed on its screen: release the pens there and forget the
 * font, box and paint state the hook cached for it. */
void oc_transcript_amiga_detach(oc_transcript_amiga *transcript);

/* Exit, after the window closed and before the screen goes: pens, text
 * and wrap cache. */
void oc_transcript_amiga_dispose(oc_transcript_amiga *transcript);

struct Hook *oc_transcript_amiga_hook(oc_transcript_amiga *transcript);

/*
 * New contents (malloc'd, ownership passes here). A selection survives
 * only while its bytes are unchanged; the wrap cache rewraps only the
 * changed tail. The view is not redrawn: measure and scroll next.
 */
void oc_transcript_amiga_set_text(oc_transcript_amiga *transcript, char *contents);
/* The same with the change from the shown text to contents already
 * measured (oc_tv_change_of, #32). */
void oc_transcript_amiga_set_text_with(oc_transcript_amiga *transcript, char *contents,
    const oc_tv_change *change);
/* The shown text, or NULL before any. */
const char *oc_transcript_amiga_text(const oc_transcript_amiga *transcript);

/* Updates the line counts from the wrap cache without drawing. */
void oc_transcript_amiga_measure(oc_transcript_amiga *transcript);

/* First line shown, total lines and visible rows (both at least 1). */
void oc_transcript_amiga_view(const oc_transcript_amiga *transcript,
    ULONG *first, ULONG *total, ULONG *visible);

/* Scrolls to first (clamped to a filled view), draws and syncs the
 * scroller; *set is the top actually set. 0 (nothing) without a window. */
int oc_transcript_amiga_scroll_to(oc_transcript_amiga *transcript, ULONG first,
    ULONG *set);

/* The view keeps at least lines lines (empty rows below the text) so a
 * held top is not moved when the text is shorter for a moment (1.0.16).
 * 0: only the text's lines. */
void oc_transcript_amiga_set_floor(oc_transcript_amiga *transcript, ULONG lines);

/* Brings the window up to date with the least drawing. */
void oc_transcript_amiga_refresh(oc_transcript_amiga *transcript);

/*
 * 1 (once) when the render hook ran on another task and only cleared its
 * box: the next refresh then repaints the whole view. Window task only;
 * checked on every wakeup of the event loop.
 */
int oc_transcript_amiga_take_deferred(oc_transcript_amiga *transcript);

/* Sets the scroller to the view when it changed. */
void oc_transcript_amiga_sync_scroller(oc_transcript_amiga *transcript);

/* The user moved the scroller (GADGETUP): show its position. */
void oc_transcript_amiga_scroller_moved(oc_transcript_amiga *transcript);

/*
 * Mouse input of the window (IDCMP hook): a press, double click, drag or
 * release over the painted area marks text. Returns OC_TRANSCRIPT_SCROLLED
 * when a drag past the top or bottom scrolled the view.
 */
int oc_transcript_amiga_input(oc_transcript_amiga *transcript,
    const struct IntuiMessage *message);

/*
 * The down arrow (0.9.40): a small classic button at the right end of the
 * last full row, over the text, saying that reply text arrived below the
 * view. Drawn after every paint while wanted, removed by repainting its
 * row; a press on it is OC_TRANSCRIPT_ARROW instead of a selection.
 */
void oc_transcript_amiga_set_arrow(oc_transcript_amiga *transcript, int wanted);
/* Its box in window coordinates while drawn; 0 when not drawn. */
int oc_transcript_amiga_arrow_box(const oc_transcript_amiga *transcript, struct IBox *box);

/* The wrap cache (the window's follow policy resolves byte anchors with
 * it; it always holds the shown text's wrap once measured). */
const oc_transcript_layout *oc_transcript_amiga_layout(const oc_transcript_amiga *transcript);

/* The marked text for the clipboard; 0 when nothing is marked. */
int oc_transcript_amiga_marked(const oc_transcript_amiga *transcript,
    const char **text, size_t *length);

/* Proof hooks: the painted box and font height (0 when not painted yet),
 * full and partial paints made, and wrapped lines. */
int oc_transcript_amiga_box(const oc_transcript_amiga *transcript, struct IBox *box,
    unsigned int *font_height);
unsigned long oc_transcript_amiga_paints(const oc_transcript_amiga *transcript);
unsigned long oc_transcript_amiga_lines(const oc_transcript_amiga *transcript);

#endif
