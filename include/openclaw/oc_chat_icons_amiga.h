#ifndef OPENCLAW_OC_CHAT_ICONS_AMIGA_H
#define OPENCLAW_OC_CHAT_ICONS_AMIGA_H

#include <exec/types.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>

#include "openclaw/oc_chat_icons.h"

/*
 * The attachment row's icons as Intuition Images (0.9.40, larger since
 * 1.0.16): one released and one pressed image per button, made for a
 * screen from its DrawInfo pens (oc_chat_icons), as tall as the screen's
 * pixel shape and the row's height ask for (oc_chat_icon_height_for: the
 * art row for row on a hires PAL/NTSC screen, rows repeated on square
 * pixels). The planar data lives in Chip RAM, where the
 * blitter can draw it on a chipset screen; RTG drivers draw it as well.
 * button.gadget shows them with DrawImageState() (GA_Image and
 * GA_SelectRender) and ghosts a disabled button over them.
 *
 * The images belong to the screen they were made for: make them before
 * the window, free them after the window object was disposed. Without
 * Chip RAM nothing is made and the buttons keep their words.
 */

typedef struct oc_chat_icons_amiga {
    int ready;
    unsigned int depth;
    /* Rows of every image, and the display mode's pixel size it was
     * chosen for (0 x 0: unknown, judged from the screen's size). */
    unsigned int height;
    unsigned long tick_x;
    unsigned long tick_y;
    /* [icon][0 released, 1 pressed] */
    struct Image images[OC_CHAT_ICONS][2];
    UWORD *chip;
    ULONG chip_bytes;
    /* The pens the logical colours were mapped to (proof log). */
    unsigned long pens[OC_CHAT_ICON_COLOURS];
} oc_chat_icons_amiga;

/* 1 when the images are ready for screen; row_height is the attachment
 * row's (the strip's) height. */
int oc_chat_icons_amiga_make(oc_chat_icons_amiga *icons, struct Screen *screen,
    unsigned int row_height);
/* NULL when not ready. */
struct Image *oc_chat_icons_amiga_image(oc_chat_icons_amiga *icons, oc_chat_icon icon,
    int pressed);
void oc_chat_icons_amiga_free(oc_chat_icons_amiga *icons);

#endif
