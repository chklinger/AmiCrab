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
 */

/* Role 0 is assistant/system text, role 1 the user's own lines. */
#define OC_TL_ROLE_NORMAL 0U
#define OC_TL_ROLE_OWN 1U
#define OC_TL_ROLES 2U
#define OC_TL_NONE ((unsigned long)-1)

typedef struct oc_tl_line {
    unsigned long start;
    unsigned short length;
    unsigned short role;
} oc_tl_line;

typedef struct oc_transcript_layout {
    oc_tl_line *lines;
    unsigned long count;
    unsigned long capacity;
    /* Pixel advance per byte and role; set by the caller before wrapping. */
    short advance[OC_TL_ROLES][256];
    /* Usable wrap width per role in pixels (at least 1). */
    int limit[OC_TL_ROLES];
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

/* Byte offset in text under pixel x of visual line `line`. */
size_t oc_tl_offset_at(const oc_transcript_layout *layout, const char *text,
    unsigned long line, int x);

/*
 * Pixel span [x0, x1) of bytes [select_start, select_end) on visual line
 * `line`. 0 when nothing on the line is selected.
 */
int oc_tl_span(const oc_transcript_layout *layout, const char *text,
    unsigned long line, size_t select_start, size_t select_end, int *x0, int *x1);

/* Pixel width of the line's bytes. */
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
