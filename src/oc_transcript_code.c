#include "openclaw/oc_transcript_code.h"
#include "openclaw/oc_text.h"
#include "openclaw/oc_transcript_figure.h"

#include <stdlib.h>
#include <string.h>

int oc_code_line(const char *line, size_t length)
{
    return line != NULL && length != 0U && line[0] == OC_CODE_MARK;
}

/* line[0..length) is exactly label followed by ':'. */
static int is_label_line(const char *line, size_t length, const char *label)
{
    size_t size;
    if (label == NULL) return 0;
    size = strlen(label);
    return size != 0U && length == size + 1U && memcmp(line, label, size) == 0 &&
        line[size] == ':';
}

unsigned int oc_transcript_speaker(const char *line, size_t length)
{
    if (line == NULL || length < 2U || line[length - 1U] != ':') return OC_SPEAKER_NONE;
    if (is_label_line(line, length, oc_text(MSG_SPEAKER_USER)) ||
            is_label_line(line, length, oc_text(MSG_SPEAKER_USER_QUEUED)) ||
            is_label_line(line, length, oc_text(MSG_SPEAKER_USER_HELD)) ||
            is_label_line(line, length, oc_text(MSG_SPEAKER_USER_UNCONFIRMED)))
        return OC_SPEAKER_OWN;
    if (is_label_line(line, length, oc_text(MSG_SPEAKER_ASSISTANT)) ||
            is_label_line(line, length, oc_text(MSG_SPEAKER_ASSISTANT_LIVE)) ||
            is_label_line(line, length, "OpenClaw"))
        return OC_SPEAKER_OTHER;
    return OC_SPEAKER_NONE;
}

/* A speaker heading starts a new message: an open block ends before it. */
static int heading_line(const char *line, size_t length)
{
    return oc_transcript_speaker(line, length) != OC_SPEAKER_NONE;
}

typedef struct fence {
    char kind;
    size_t run;
    size_t indent;
} fence;

/* Leading spaces of a fence line (at most OC_CODE_FENCE_INDENT_MAX). */
static int fence_start(const char *line, size_t length, size_t *at)
{
    size_t i;
    i = 0U;
    while (i < length && line[i] == ' ') {
        i++;
        if (i > OC_CODE_FENCE_INDENT_MAX) return 0;
    }
    if (i >= length || (line[i] != '`' && line[i] != '~')) return 0;
    *at = i;
    return 1;
}

/* An opening fence: three or more ` or ~, then an optional info string
 * (a backtick fence's info string holds no backtick, so "```x```" is
 * inline code, not a fence). */
static int fence_open(const char *line, size_t length, fence *open)
{
    size_t at;
    size_t run;
    size_t i;
    char kind;
    if (!fence_start(line, length, &at)) return 0;
    kind = line[at];
    run = 0U;
    while (at + run < length && line[at + run] == kind) run++;
    if (run < 3U) return 0;
    if (kind == '`')
        for (i = at + run; i < length; i++)
            if (line[i] == '`') return 0;
    open->kind = kind;
    open->run = run;
    open->indent = at;
    return 1;
}

/* The closing fence of open: the same character at least as often, then
 * only blanks. */
static int fence_close(const char *line, size_t length, const fence *open)
{
    size_t at;
    size_t run;
    if (!fence_start(line, length, &at) || line[at] != open->kind) return 0;
    run = 0U;
    while (at + run < length && line[at + run] == open->kind) run++;
    if (run < open->run) return 0;
    for (at += run; at < length; at++)
        if (line[at] != ' ' && line[at] != '\t' && line[at] != '\r') return 0;
    return 1;
}

typedef struct sink {
    char *output;
    size_t capacity;
    size_t used;
    int full;
} sink;

static void put(sink *s, char byte)
{
    if (s->output != NULL) {
        if (s->used + 1U >= s->capacity) {
            s->full = 1;
            return;
        }
        s->output[s->used] = byte;
    }
    s->used++;
}

/* Plain text: as it is, a stray MARK replaced. */
static void put_plain(sink *s, const char *line, size_t length)
{
    size_t i;
    for (i = 0U; i < length && !s->full; i++)
        put(s, line[i] == OC_CODE_MARK ? '?' : line[i]);
}

/* One line inside a block: MARK, the line without the fence's own
 * indentation, tabs expanded, a trailing carriage return dropped. */
static void put_code(sink *s, const char *line, size_t length, size_t indent)
{
    size_t i;
    size_t column;
    i = 0U;
    while (i < indent && i < length && line[i] == ' ') i++;
    if (length > i && line[length - 1U] == '\r') length--;
    put(s, OC_CODE_MARK);
    column = 0U;
    for (; i < length && !s->full; i++) {
        char byte;
        byte = line[i];
        if (byte == '\t') {
            do {
                put(s, ' ');
                column++;
            } while (column % OC_CODE_TAB != 0U && !s->full);
            continue;
        }
        put(s, byte == OC_CODE_MARK ? '?' : byte);
        column++;
    }
}

static void run(sink *s, const char *text, unsigned long *lines)
{
    fence open;
    int inside;
    const char *line;
    unsigned long marked;
    inside = 0;
    marked = 0UL;
    open.kind = 0;
    open.run = 0U;
    open.indent = 0U;
    for (line = text; *line != '\0' && !s->full;) {
        const char *end;
        size_t length;
        int newline;
        end = strchr(line, '\n');
        newline = end != NULL;
        if (end == NULL) end = line + strlen(line);
        length = (size_t)(end - line);
        if (inside && (heading_line(line, length) ||
                (length != 0U && line[0] == OC_FIGURE_BEGIN)))
            inside = 0;
        if (inside) {
            if (fence_close(line, length, &open)) {
                inside = 0;
            } else {
                put_code(s, line, length, open.indent);
                marked++;
                if (newline) put(s, '\n');
            }
        } else if (fence_open(line, length, &open)) {
            inside = 1;
        } else {
            put_plain(s, line, length);
            if (newline) put(s, '\n');
        }
        line = newline ? end + 1 : end;
    }
    if (lines != NULL) *lines = marked;
}

size_t oc_code_rendered_length(const char *text, unsigned long *lines)
{
    sink s;
    s.output = NULL;
    s.capacity = 0U;
    s.used = 0U;
    s.full = 0;
    if (text == NULL) {
        if (lines != NULL) *lines = 0UL;
        return 0U;
    }
    run(&s, text, lines);
    return s.used;
}

size_t oc_code_render(char *output, size_t capacity, const char *text)
{
    sink s;
    if (output == NULL || capacity == 0U) return 0U;
    output[0] = '\0';
    if (text == NULL) return 0U;
    s.output = output;
    s.capacity = capacity;
    s.used = 0U;
    s.full = 0;
    run(&s, text, NULL);
    if (s.full) {
        output[0] = '\0';
        return 0U;
    }
    output[s.used] = '\0';
    return s.used;
}

/* Every MARK of text replaced by '?' (in place). */
static void scrub(char *text)
{
    for (; *text != '\0'; text++)
        if (*text == OC_CODE_MARK) *text = '?';
}

char *oc_code_render_owned(char *text)
{
    size_t size;
    unsigned long lines;
    char *rendered;
    if (text == NULL) return NULL;
    /* Fast path: no fence character at all. */
    if (strchr(text, '`') == NULL && strchr(text, '~') == NULL) {
        scrub(text);
        return text;
    }
    size = oc_code_rendered_length(text, &lines);
    if (lines == 0UL && size == strlen(text)) {
        scrub(text);
        return text;
    }
    rendered = (char *)malloc(size + 1U);
    if (rendered == NULL) {
        scrub(text);
        return text;
    }
    if (oc_code_render(rendered, size + 1U, text) != size) {
        free(rendered);
        scrub(text);
        return text;
    }
    free(text);
    return rendered;
}
