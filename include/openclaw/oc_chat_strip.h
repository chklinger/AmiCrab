#ifndef OPENCLAW_OC_CHAT_STRIP_H
#define OPENCLAW_OC_CHAT_STRIP_H

#include "openclaw/oc_chat_attach.h"

/*
 * The screenshot strip below the composer (0.9.32): the open chat's draft
 * pictures as small previews side by side, in the order they will be
 * sent, followed by a short text ("2 of 4 screenshots", or "No
 * screenshot"). Clicking a preview selects it; Remove takes out the
 * selected picture (the newest one when none is selected). Platform-free
 * and host-tested (tests/test_chat_strip.c): the geometry, the hit test,
 * the selection across changes and the scaling of a preview. The drawing
 * is oc_chat_strip_amiga.c.
 *
 * Geometry. The strip is one row of `height` pixels (from the screen
 * font: oc_chat_strip_height), as compact as the button row it replaced
 * plus a few pixels (2 pixels on a screen below 400 lines), so a 640x256
 * screen with topaz/8 keeps every transcript line. Each slot is a box of 4:3 inside the row with a 1 pixel frame;
 * the picture is scaled to fit inside the frame keeping its aspect. On a
 * narrow strip the slots shrink (never below OC_CHAT_STRIP_SLOT_MIN
 * wide); the text takes what is left and may be cut.
 */

#define OC_CHAT_STRIP_SLOTS OC_CHAT_ATTACH_PER_MESSAGE
/* Pixels between slots, and around the row. */
#define OC_CHAT_STRIP_GAP 4U
#define OC_CHAT_STRIP_PAD 1U
/* The smallest slot (frame included). */
#define OC_CHAT_STRIP_SLOT_MIN 12U
#define OC_CHAT_STRIP_HEIGHT_MIN 20U
#define OC_CHAT_STRIP_SMALL_MIN 16U
#define OC_CHAT_STRIP_HEIGHT_MAX 40U

typedef struct oc_chat_strip_box {
    long left;
    long top;
    unsigned int width;
    unsigned int height;
} oc_chat_strip_box;

typedef struct oc_chat_strip_layout {
    unsigned int count;
    oc_chat_strip_box slots[OC_CHAT_STRIP_SLOTS];
    /* What is left right of the slots for the text (width may be 0). */
    oc_chat_strip_box text;
} oc_chat_strip_layout;

/* The strip's height for a screen font of font_height pixels (0: 8). */
unsigned int oc_chat_strip_height(unsigned int font_height);
/*
 * The same for a screen of screen_height lines: below
 * OC_CHAT_STRIP_SMALL_SCREEN only two pixels above the button row
 * (font_height + 8, at least 16), so a 256-line chipset screen keeps its
 * transcript lines; otherwise oc_chat_strip_height.
 */
#define OC_CHAT_STRIP_SMALL_SCREEN 400UL
unsigned int oc_chat_strip_height_for(unsigned int font_height, unsigned long screen_height);

/*
 * Slots for `count` pictures (at most OC_CHAT_STRIP_SLOTS) in the area
 * left/top/width/height. Returns 0 (and no slots) when the area is too
 * small for even the smallest slot; the text box is then the whole area.
 */
int oc_chat_strip_place(long left, long top, unsigned int width, unsigned int height,
    unsigned int count, oc_chat_strip_layout *layout);

/* The slot under x/y, or -1. */
int oc_chat_strip_hit(const oc_chat_strip_layout *layout, long x, long y);

/* A picture of picture_width x picture_height inside a box (frame
 * excluded) of box_width x box_height: *width x *height keeping the
 * aspect, at least 1 x 1. 0 for an empty picture or box. */
int oc_chat_strip_fit(unsigned long picture_width, unsigned long picture_height,
    unsigned int box_width, unsigned int box_height, unsigned int *width, unsigned int *height);

/*
 * Scales an RGB picture (3 bytes per pixel) to output of width x height,
 * each output pixel the mean of the source pixels it covers. 0 for bad
 * arguments (nothing written).
 */
int oc_chat_strip_scale(const unsigned char *rgb, unsigned int source_width,
    unsigned int source_height, unsigned char *output, unsigned int width, unsigned int height);

/*
 * A file's mark in a slot (0.9.35): a page of 3:4 with a folded upper
 * right corner, centred in the frame's inside of box_width x box_height.
 * *fold is the corner's size. 0 when the inside is too small (below 5 x 6
 * pixels); then only the frame is drawn.
 */
int oc_chat_strip_page(unsigned int box_width, unsigned int box_height, oc_chat_strip_box *page,
    unsigned int *fold);

/* --- Selection ------------------------------------------------------------ */

typedef struct oc_chat_strip_state {
    /* The pictures shown, in order (oc_chat_attach ids). */
    unsigned long ids[OC_CHAT_STRIP_SLOTS];
    unsigned int count;
    /* The selected picture's id; 0: none. */
    unsigned long selected;
} oc_chat_strip_state;

void oc_chat_strip_state_init(oc_chat_strip_state *state);

/*
 * The draft now holds ids[0..count) (another chat, a picture attached or
 * removed). The selection stays on its picture while it is there; when
 * the selected picture went, the picture that took its place (or the one
 * before, when it was the last) is selected; another chat starts without
 * a selection (same_chat 0). Returns 1 when anything shown changed.
 */
int oc_chat_strip_update(oc_chat_strip_state *state, const unsigned long *ids,
    unsigned int count, int same_chat);

/* A click on slot `index` selects that picture; on a selected one it
 * stays selected. Returns 1 when the selection changed. */
int oc_chat_strip_select(oc_chat_strip_state *state, int index);

/* The picture Remove takes out: the selected one, else the newest; 0
 * when the strip is empty. */
unsigned long oc_chat_strip_remove_target(const oc_chat_strip_state *state);

/* The selected picture's place (1-based); 0 when none. */
unsigned int oc_chat_strip_selected_position(const oc_chat_strip_state *state);

#endif
