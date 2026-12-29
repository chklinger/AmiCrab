#ifndef OPENCLAW_OC_TRANSCRIPT_LAYOUT_H
#define OPENCLAW_OC_TRANSCRIPT_LAYOUT_H

#include <stddef.h>

/*
 * Cached word wrap of the chat transcript. Each visual line records its
 * byte start, byte length and speaker role, so painting, hit testing and
 * selection all use one geometry. Advances come from the platform (the
 * Amiga fills them with TextLength() under the role's soft style), so the
 * wrap matches exactly what Text() draws. The cache is rebuilt only when
 * text, width, font or style change; a changed tail rewraps only from the
 * physical line that contains the first changed byte.
 *
 * A figure line (oc_transcript_figure.h) wraps its label like any text
 * and is followed by the picture's rows: visual lines without bytes
 * (length 0, start at the physical line's end) whose `figure` field
 * counts them from 1. Their number comes from the marker's height and
 * row_height, so the wrap stays a function of text and font.
 *
 * A code line (oc_transcript_code.h, 0.9.38) wraps its bytes after the
 * mark with code_advance (the fixed-width code font), code_indent pixels
 * right of the left edge. It breaks at the column edge only: no word is
 * moved and no space is dropped, so indentation and columns stay as they
 * are; a blank code line keeps its row. Its visual lines have `code` set;
 * the mark itself belongs to none of them.
 */

/* Role 0 is assistant/system text, role 1 the user's own lines. */
#define OC_TL_ROLE_NORMAL 0U
#define OC_TL_ROLE_OWN 1U
#define OC_TL_ROLES 2U
#define OC_TL_NONE ((unsigned long)-1)

typedef struct oc_tl_line {
    unsigned long start;
    unsigned short length;
    unsigned char role;
    /* 0 for text; 1.. for the rows of a figure's picture. */
    unsigned char figure;
    /* 1 for the rows of a code line (drawn in the code font). */
    unsigned char code;
} oc_tl_line;

typedef struct oc_transcript_layout {
    oc_tl_line *lines;
    unsigned long count;
    unsigned long capacity;
    /* Pixel advance per byte and role; set by the caller before wrapping. */
    short advance[OC_TL_ROLES][256];
    /* Usable wrap width per role in pixels (at least 1). */
    int limit[OC_TL_ROLES];
    /* Code lines: pixel advance per byte in the code font and the left
     * indent in pixels (both set by the caller; advance 1, indent 0 by
     * default). */
    short code_advance[256];
    int code_indent;
    /* Pixel height of one visual line (the font's); 0 shows no figure
     * rows. Set by the caller before wrapping. */
    unsigned int row_height;
    int valid;
} oc_transcript_layout;

void oc_tl_init(oc_transcript_layout *layout);
void oc_tl_free(oc_transcript_layout *layout);

/* Role of one physical line given the previous physical line's role. */
/* 1 when line[0..length) is a speaker heading ("You:", "Assistant:", ...). */
int oc_tl_speaker_line(const char *line, size_t length);

unsigned int oc_tl_physical_role(const char *line, size_t length,
    unsigned int previous);

/* Full wrap of text. 0 when memory is short (the cache is then invalid). */
int oc_tl_wrap_all(oc_transcript_layout *layout, const char *text);

/*
 * The text changed from old_text to new_text. Rewraps only from the
 * physical line containing the first differing byte. *first_changed gets
 * the first visual line whose contents may differ (OC_TL_NONE when the
 * texts are equal). 0 when memory is short (the cache is then invalid).
 */
int oc_tl_update(oc_transcript_layout *layout, const char *old_text,
    const char *new_text, unsigned long *first_changed);
/*
 * The same with the change already measured (#32; the window measures it
 * once per text, oc_tv_change_of in oc_transcript_view.h): old_length and
 * new_length are strlen of the texts (new_text NULL counts as empty),
 * prefix the number of leading bytes both share. Nothing is scanned again
 * to check them; a prefix beyond either length is a caller error and
 * leads to a full wrap (*first_changed 0) instead of a read past a text.
 */
int oc_tl_update_at(oc_transcript_layout *layout, const char *old_text, size_t old_length,
    const char *new_text, size_t new_length, size_t prefix, unsigned long *first_changed);

/*
 * Visual line `line` is a row of a figure's picture: 1 with the picture's
 * id and height (from the marker) and the row's index from 0.
 */
int oc_tl_figure_row(const oc_transcript_layout *layout, const char *text,
    unsigned long line, unsigned long *id, unsigned int *height, unsigned int *row);

/* Byte offset in text under pixel x of visual line `line`. */
size_t oc_tl_offset_at(const oc_transcript_layout *layout, const char *text,
    unsigned long line, int x);

/*
 * Pixel span [x0, x1) of bytes [select_start, select_end) on visual line
 * `line`. 0 when nothing on the line is selected.
 */
int oc_tl_span(const oc_transcript_layout *layout, const char *text,
    unsigned long line, size_t select_start, size_t select_end, int *x0, int *x1);

/* Pixel width of the line's bytes (a code line's from the left edge,
 * its indent included). */
int oc_tl_line_width(const oc_transcript_layout *layout, const char *text,
    unsigned long line);

/*
 * Index of the palette entry nearest to rgb (0xRRGGBB), weighted toward
 * perceived brightness; the lowest index wins a tie. count must be > 0.
 */
unsigned int oc_palette_nearest(const unsigned long *palette, unsigned int count,
    unsigned long rgb);

/* Pens offered by the colour chooser for a screen depth: 2^depth, at most 16. */
unsigned int oc_palette_offer_count(unsigned int depth);

#endif
