#ifndef OPENCLAW_OC_TRANSCRIPT_CODE_H
#define OPENCLAW_OC_TRANSCRIPT_CODE_H

#include <stddef.h>

/*
 * Markdown fenced code blocks in the transcript (0.9.38). Platform-free and
 * host-tested (tests/test_transcript_code.c).
 *
 * oc_code_render rewrites the shown text once it is assembled
 * (oc_ct_contents): every line inside a fence becomes one physical line
 *
 *     <MARK><code>\n
 *
 * MARK is the control byte 0x1D. The fence lines themselves (``` or ~~~,
 * with an optional language word) are dropped, so neither the delimiters
 * nor the language marker are shown. Inside the block spaces, indentation
 * and blank lines are kept byte for byte; only the opening fence's own
 * indentation is removed from each line (as CommonMark does), a tab
 * becomes spaces up to the next multiple of OC_CODE_TAB columns and a
 * carriage return before the line end is dropped. The wrap
 * (oc_transcript_layout.h) gives a marked line the fixed-width code font
 * and wraps it at the column edge without moving words; the painter
 * (oc_transcript_amiga.h) draws it in that font.
 *
 * A block ends at its closing fence. One that is still open (a reply that
 * is being streamed, or a message that never closes it) ends with its
 * message: at the next speaker heading ("You:", "Assistant:", ...) or the
 * next figure line, so it can never swallow later messages. While a reply
 * streams its open block grows line by line and the earlier lines keep
 * their bytes, so the wrap cache only rewraps the tail.
 *
 * The byte can never come from anyone else: UTF-8 text is converted by
 * oc_utf8_to_amiga, which turns every C0 control except tab, line feed and
 * carriage return into '?', and oc_code_render itself first replaces any
 * MARK that it finds in its input. The clipboard and the proof logs get
 * the text through oc_figure_strip, which drops MARK bytes as well.
 */

#define OC_CODE_MARK '\035'

/* Tab stops inside a code block, in columns. */
#define OC_CODE_TAB 4U

/* Leading spaces a fence may have (nested list items indent theirs). */
#define OC_CODE_FENCE_INDENT_MAX 8U

/*
 * Speaker headings (1.0.20, #31): the one list of labels the window writes
 * before a message, "<label>:" alone on its line. Own: "You" and the own
 * messages still waiting or held (MSG_SPEAKER_USER, _QUEUED, _HELD); other:
 * the assistant, its live reply and "OpenClaw". The wrap's colours
 * (oc_transcript_layout.h), the end of an open code block and the legacy
 * style helper (oc_transcript_style.h) all read this one.
 */
#define OC_SPEAKER_NONE 0U
#define OC_SPEAKER_OWN 1U
#define OC_SPEAKER_OTHER 2U
unsigned int oc_transcript_speaker(const char *line, size_t length);

/* The physical line line[0..length) is a code line (starts with MARK). */
int oc_code_line(const char *line, size_t length);

/*
 * Bytes oc_code_render writes for text (without the terminating NUL), and
 * how many code lines it marks (lines may be NULL).
 */
size_t oc_code_rendered_length(const char *text, unsigned long *lines);

/*
 * Writes text with its fenced blocks marked into output (capacity at least
 * oc_code_rendered_length(text) + 1; NUL-terminated). Returns the bytes
 * written, or 0 with output[0] = NUL when the capacity is too small (an
 * empty text also returns 0).
 */
size_t oc_code_render(char *output, size_t capacity, const char *text);

/*
 * The malloc'd text with its fenced blocks marked. Returns text itself
 * (any stray MARK replaced in place) when it holds no block; otherwise a
 * new malloc'd string, and text is freed. When memory is short the text
 * stays as it is, fences shown as plain lines. NULL only for NULL.
 */
char *oc_code_render_owned(char *text);

#endif
