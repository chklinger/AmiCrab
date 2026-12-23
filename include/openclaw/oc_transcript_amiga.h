#ifndef OPENCLAW_OC_TRANSCRIPT_AMIGA_H
#define OPENCLAW_OC_TRANSCRIPT_AMIGA_H

#include <stddef.h>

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
 * Resources and who owns them:
 *  - the shown text: handed over with oc_transcript_amiga_set_text (a
 *    malloc'd string, freed here when replaced or disposed);
 *  - the wrap cache: built and freed here;
 *  - up to two palette pens for user/assistant colours: obtained lazily on
 *    the screen given by oc_transcript_amiga_set_screen and released on
 *    that same screen (oc_transcript_amiga_set_appearance,
 *    oc_transcript_amiga_detach, oc_transcript_amiga_dispose), before
 *    the screen closes;
 *  - the render hook (oc_transcript_amiga_hook) for SPACE_RenderHook.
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

/* oc_transcript_amiga_input result bit: a drag scrolled the view (an
 * explicit scroll: the window stops following). */
#define OC_TRANSCRIPT_SCROLLED 1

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
    oc_transcript_report_fn report;
    void *report_user;
} oc_transcript_amiga;

/* The struct must be zeroed first. */
void oc_transcript_amiga_init(oc_transcript_amiga *transcript,
    oc_transcript_report_fn report, void *user);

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

/* Brings the window up to date with the least drawing. */
void oc_transcript_amiga_refresh(oc_transcript_amiga *transcript);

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
