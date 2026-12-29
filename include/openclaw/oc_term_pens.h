#ifndef OPENCLAW_OC_TERM_PENS_H
#define OPENCLAW_OC_TERM_PENS_H

#include "openclaw/oc_term_screen.h"

/*
 * The colours of a terminal window on the pens the screen has (1.0.17).
 *
 * The window never changes the screen's palette. On a screen of up to 16
 * colours (the classic four-colour Workbench, an 8 or 16 colour screen)
 * the 16 ANSI colours are mapped to the nearest of the screen's own pens;
 * on a deeper or RTG screen the native side obtains shared pens for them
 * (ObtainBestPen) and lists those here.
 *
 * Schemes (1.0.19). Workbench: the window's default text and background
 * are the screen's TEXTPEN and BACKGROUNDPEN, so a terminal on the grey
 * Workbench looks like an AmigaShell window. Light: dark text on the
 * lightest background, Dark: light text on the darkest one (on a deep
 * screen black on white and light grey on black; on a few-colour screen
 * the screen's own lightest or darkest pen).
 *
 * Contrast (1.0.19). Text is drawn only where it can be read: every
 * foreground against its background must reach a contrast ratio of
 * OC_TERM_CONTRAST_TENTHS / 10 (WCAG relative luminance). On a deep screen
 * the ANSI foreground pens are obtained already made readable against the
 * scheme's background (cyan or white on grey become a darker cyan or
 * grey: oc_term_pens_readable_rgb), the background pens as they are; text
 * on an ANSI background colour uses the unchanged colour pens. Any
 * other pair (a colour on a coloured background, reverse video, a
 * few-colour screen) that falls short is drawn in the nearest entry that
 * reaches it, else in the one of most contrast. The scheme's own text on
 * its background is always kept.
 *
 * Entries are indices into the caller's palette list (rgb 0xRRGGBB per
 * entry, at most OC_TERM_PENS_MAX); the caller keeps the pen numbers.
 * Plain C, integer only, host-tested (tests/test_term_input.c).
 */

#define OC_TERM_PENS_MAX 40U
#define OC_TERM_CONTRAST_TENTHS 30U
/* What a scheme's own default text gets at least, where it can choose. */
#define OC_TERM_TEXT_CONTRAST_TENTHS 45U

typedef enum oc_term_scheme {
    OC_TERM_SCHEME_WORKBENCH = 0,
    OC_TERM_SCHEME_LIGHT = 1,
    OC_TERM_SCHEME_DARK = 2
} oc_term_scheme;

#define OC_TERM_SCHEMES 3U

typedef struct oc_term_pens {
    unsigned int count;
    unsigned long rgb[OC_TERM_PENS_MAX];
    /* Entry of each ANSI colour 0..15 as text and as background. */
    unsigned char ansi[16];
    unsigned char ansi_bg[16];
    unsigned char text;
    unsigned char back;
    /* Relative luminance 0..65535 of each entry. */
    unsigned short lum[OC_TERM_PENS_MAX];
    /* The entry text of entry f is drawn in on background b. */
    unsigned char fix[OC_TERM_PENS_MAX][OC_TERM_PENS_MAX];
} oc_term_pens;

/* Relative luminance (sRGB, 0..65535) and the contrast rule: 1 when the
 * ratio of a and b reaches tenths / 10. */
unsigned int oc_term_pens_luminance(unsigned long rgb);
int oc_term_pens_readable(unsigned long a, unsigned long b, unsigned int tenths);

/*
 * rgb itself when it reads on back (tenths), else the same hue made
 * lighter or darker, away from back, just far enough (white or black at
 * the end).
 */
unsigned long oc_term_pens_readable_rgb(unsigned long rgb, unsigned long back, unsigned int tenths);

/* The text and background RGB of a scheme on a deep screen; 0 for the
 * Workbench scheme (the screen's own pens). */
int oc_term_pens_scheme_rgb(oc_term_scheme scheme, unsigned long *text, unsigned long *back);

/* The text and background entry of a scheme among a few-colour screen's
 * rgb[0..count); the Workbench scheme gives screen_text and screen_back. */
void oc_term_pens_scheme_entries(const unsigned long *rgb, unsigned int count, oc_term_scheme scheme,
    unsigned int screen_text, unsigned int screen_back, unsigned int *text, unsigned int *back);

/*
 * rgb[0..count) are the usable entries; text and back the default
 * foreground and background entries. ansi_fg / ansi_bg, when not NULL,
 * give an exact entry per ANSI colour as text / as background (pens
 * obtained for them, -1 = map by nearest colour); NULL maps every ANSI
 * colour to its nearest entry. Returns 0 for bad arguments.
 */
int oc_term_pens_init(oc_term_pens *pens, const unsigned long *rgb, unsigned int count,
    unsigned int text, unsigned int back, const int *ansi_fg, const int *ansi_bg);

/* The standard xterm RGB of ANSI colour 0..15. */
unsigned long oc_term_pens_ansi_rgb(unsigned int colour);

/*
 * Foreground and background entry of a cell: default colours, bold
 * making colours 0..7 bright, reverse video (cell attribute, the whole
 * screen, a selection: each one inverts), conceal and the contrast rule.
 */
void oc_term_pens_cell(const oc_term_pens *pens, const oc_term_cell *cell, int inverted,
    unsigned int *fg, unsigned int *bg);

#endif
