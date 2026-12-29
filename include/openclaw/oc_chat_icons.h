#ifndef OPENCLAW_OC_CHAT_ICONS_H
#define OPENCLAW_OC_CHAT_ICONS_H

#include <stddef.h>

/*
 * The buttons of the attachment row as classic Workbench pixel icons: a
 * camera (Screenshot), two overlapping pages (File...), a trash can
 * (Remove) and, since 1.0.17, a monitor with a shell prompt (Gateway
 * terminal). Since 1.0.16 they are drawn larger (30 x 12 instead
 * of 18 x 10) on wide rectangular buttons. The art is our own, kept in the
 * four Workbench colours for a hires screen, whose pixels are twice as
 * tall as wide, like the icons of Workbench 1.3 to 3.x.
 *
 * On a screen with square pixels (RTG, hires interlace, lores) the same
 * art would look squashed to half its height, so its rows are repeated
 * (oc_chat_icon_height_for): up to twice as many as the row of the
 * attachment buttons has room for. A PAL or NTSC hires screen keeps the
 * art row for row, so the 16-pixel row and the transcript's lines of a
 * 640 x 256 screen stay as they were.
 *
 * The art is kept in four logical colours, mapped to the screen's
 * DrawInfo pens when the images are made (oc_chat_icons_amiga):
 *
 *   OC_CHAT_ICON_BACKGROUND  '.'  BACKGROUNDPEN  (Workbench grey)
 *   OC_CHAT_ICON_SHADOW      '#'  SHADOWPEN      (black)
 *   OC_CHAT_ICON_SHINE       'o'  SHINEPEN       (white)
 *   OC_CHAT_ICON_FILL        '+'  FILLPEN        (blue)
 *
 * The pressed state is the classic complement of Workbench's icon
 * highlighting: every colour turns into its opposite (grey <-> blue,
 * black <-> white), so pressed and released never look alike.
 *
 * This module is plain C (host tests): the art, the colour lookup, the
 * image height for a screen and the planar data an Intuition Image needs.
 */

/* The art: pixels across and rows. */
#define OC_CHAT_ICON_WIDTH 30U
#define OC_CHAT_ICON_HEIGHT 12U
/* The most rows an image gets (the art twice, square pixels). */
#define OC_CHAT_ICON_MAX_HEIGHT (OC_CHAT_ICON_HEIGHT * 2U)
/* 16-bit words per row of one bit plane. */
#define OC_CHAT_ICON_ROW_WORDS ((OC_CHAT_ICON_WIDTH + 15U) / 16U)
/* The deepest image made: pens up to 255. */
#define OC_CHAT_ICON_MAX_DEPTH 8U
/* The rows a button's frame takes from the attachment row (above and
 * below together), so the image fits the row without making it taller. */
#define OC_CHAT_ICON_FRAME_ROWS 4U
/* The least width of an icon button: the icon and room on either side,
 * a wide rectangle like the other buttons of the window. */
#define OC_CHAT_ICON_BUTTON_WIDTH (OC_CHAT_ICON_WIDTH + 14U)

typedef enum oc_chat_icon {
    OC_CHAT_ICON_CAMERA = 0,
    OC_CHAT_ICON_FILES = 1,
    OC_CHAT_ICON_TRASH = 2,
    /* 1.0.17: the Gateway terminal (not an attachment; it sits at the
     * end of the row). */
    OC_CHAT_ICON_TERMINAL = 3,
    OC_CHAT_ICONS = 4
} oc_chat_icon;

enum {
    OC_CHAT_ICON_BACKGROUND = 0,
    OC_CHAT_ICON_SHADOW = 1,
    OC_CHAT_ICON_SHINE = 2,
    OC_CHAT_ICON_FILL = 3,
    OC_CHAT_ICON_COLOURS = 4
};

/* The logical colour of one pixel of the art (released or pressed); the
 * background for anything outside the icon. */
unsigned int oc_chat_icon_colour(oc_chat_icon icon, int pressed, unsigned int x, unsigned int y);

/*
 * The rows of the images for a screen. tick_x and tick_y are the size of
 * one pixel (DisplayInfo Resolution; 0 when unknown: then a screen at
 * least twice as wide as tall counts as one with tall pixels).
 * row_height is the height of the attachment row (the strip). The art's
 * pixels are meant twice as tall as wide; square pixels want twice the
 * rows. The result never goes below OC_CHAT_ICON_HEIGHT, above
 * OC_CHAT_ICON_MAX_HEIGHT or (when above the art) beyond the room the
 * row leaves inside a button frame.
 */
unsigned int oc_chat_icon_height_for(unsigned long tick_x, unsigned long tick_y,
    unsigned long screen_width, unsigned long screen_height, unsigned int row_height);

/* The art row shown in row y of an image of height rows (rows repeated
 * evenly); the last art row past the end. */
unsigned int oc_chat_icon_art_row(unsigned int y, unsigned int height);

/* The fewest bit planes that hold every one of the four pens (1..8);
 * 0 when a pen is above 255. */
unsigned int oc_chat_icon_depth(const unsigned long pens[OC_CHAT_ICON_COLOURS]);

/* 16-bit words of one image's planar data at that depth and height. */
size_t oc_chat_icon_words(unsigned int depth, unsigned int height);

/*
 * Writes the planar data of an Intuition Image of height rows
 * (OC_CHAT_ICON_HEIGHT..OC_CHAT_ICON_MAX_HEIGHT; plane after plane, rows
 * of OC_CHAT_ICON_ROW_WORDS 16-bit words, leftmost pixel in bit 15) with
 * each logical colour replaced by its pen. 0 when the buffer is too
 * small, the height is out of range or the depth cannot hold the pens.
 */
int oc_chat_icon_planar(oc_chat_icon icon, int pressed,
    const unsigned long pens[OC_CHAT_ICON_COLOURS], unsigned int depth, unsigned int height,
    unsigned short *words, size_t capacity);

/* The pen of one pixel as the planar data holds it (tests, proofs). */
unsigned long oc_chat_icon_planar_pen(const unsigned short *words, unsigned int depth,
    unsigned int height, unsigned int x, unsigned int y);

/* The activation key of a catalog label ("Sc_reenshot" -> "r", in lower
 * case), so a button that shows an icon keeps the shortcut of its words;
 * "" when the label marks none. */
void oc_chat_icon_label_key(const char *label, char key[2]);

#endif
