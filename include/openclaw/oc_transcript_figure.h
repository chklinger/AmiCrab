#ifndef OPENCLAW_OC_TRANSCRIPT_FIGURE_H
#define OPENCLAW_OC_TRANSCRIPT_FIGURE_H

#include <stddef.h>

/*
 * A picture inside the transcript text (0.9.30): the small preview of a
 * screenshot shown below the line that names it. Platform-free and
 * host-tested (tests/test_transcript_figure.c).
 *
 * In the shown text a figure is one physical line
 *
 *     <BEGIN><id>:<height><END><label>\n
 *
 * BEGIN and END are the control bytes 0x1E and 0x1F, id the picture's
 * thumbnail id (oc_chat_thumbs.h, never 0) and height its pixel height in
 * decimal. The label ("[Screenshot]") is the line's visible text. The
 * marker carries everything the wrap needs, so a figure's rows are a pure
 * function of the text and the font: any change of the picture shown is
 * a change of the text, and the wrap cache rewraps exactly from there.
 *
 * The two bytes can never come from anyone else: UTF-8 text is converted
 * by oc_utf8_to_amiga, which turns every C0 control except tab, line feed
 * and carriage return into '?', and the window's own texts are scrubbed
 * with oc_figure_scrub. The clipboard and the proof logs get the text
 * through oc_figure_strip, without markers.
 */

#define OC_FIGURE_BEGIN '\036'
#define OC_FIGURE_END '\037'

/* The marker, without the label: BEGIN, 10 + 1 + 5 digits, END, NUL. */
#define OC_FIGURE_MARKER_CAPACITY 20U

/* A figure never takes more rows than this (a tiny font, a tall picture). */
#define OC_FIGURE_ROWS_MAX 64U

/* The tallest picture a marker may name. */
#define OC_FIGURE_HEIGHT_MAX 1024U

/*
 * Writes the marker for picture id of height pixels into output. Returns
 * its length, 0 when id is 0, height is 0 or above OC_FIGURE_HEIGHT_MAX,
 * or capacity is below OC_FIGURE_MARKER_CAPACITY.
 */
size_t oc_figure_format(char *output, size_t capacity, unsigned long id,
    unsigned int height);

/*
 * The physical line line[0..length) starts with a valid marker: 1 with
 * its id, height and the marker's length (where the label starts).
 */
int oc_figure_parse(const char *line, size_t length, unsigned long *id,
    unsigned int *height, size_t *marker_length);

/*
 * A picture that can still be loaded (0.9.31): the line
 *     <BEGIN>?<seq><END><label>\n
 * shows its label ("[Image]") and no rows; the window looks for these in
 * view to load their pictures. seq is the history message's.
 */
size_t oc_figure_format_pending(char *output, size_t capacity, unsigned long seq);
int oc_figure_parse_pending(const char *line, size_t length, unsigned long *seq,
    size_t *marker_length);

/*
 * A message's later picture (0.9.32): <BEGIN>?<seq>.<index><END> names
 * picture `index` (1 to OC_FIGURE_INDEX_MAX) of history message seq; the
 * first picture keeps the form above (index 0). parse_pending_at reads
 * both forms; parse_pending reads both and ignores the index.
 */
#define OC_FIGURE_INDEX_MAX 63U
size_t oc_figure_format_pending_at(char *output, size_t capacity, unsigned long seq,
    unsigned int index);
int oc_figure_parse_pending_at(const char *line, size_t length, unsigned long *seq,
    unsigned int *index, size_t *marker_length);

/* Rows of row_height pixels a picture of height pixels covers (at least
 * 1, at most OC_FIGURE_ROWS_MAX); 0 without a row height. */
unsigned int oc_figure_rows(unsigned int height, unsigned int row_height);

/*
 * Copies text[0..length) without the markers of figure lines into output
 * (capacity at least length + 1; NUL-terminated). A lone BEGIN or END
 * byte is dropped as well, and so is the code line mark (0.9.38,
 * oc_transcript_code.h). Returns the bytes written.
 */
size_t oc_figure_strip(char *output, size_t capacity, const char *text, size_t length);

/* Bytes oc_figure_strip would write for text[0..length). */
size_t oc_figure_stripped_length(const char *text, size_t length);

/* Replaces every BEGIN or END byte of text by '?' (in place). Returns how
 * many were replaced. */
unsigned int oc_figure_scrub(char *text);

#endif
