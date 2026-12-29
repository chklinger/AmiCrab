#include "openclaw/oc_transcript_figure.h"
#include "openclaw/oc_transcript_code.h"

#include <string.h>

/* Writes value in decimal; returns the digits written. */
static size_t put_decimal(char *output, unsigned long value)
{
    char digits[12];
    size_t count;
    size_t i;
    count = 0U;
    do {
        digits[count++] = (char)('0' + (int)(value % 10UL));
        value /= 10UL;
    } while (value != 0UL && count < sizeof(digits));
    for (i = 0U; i < count; i++) output[i] = digits[count - 1U - i];
    return count;
}

size_t oc_figure_format(char *output, size_t capacity, unsigned long id,
    unsigned int height)
{
    size_t used;
    if (output == NULL || capacity < OC_FIGURE_MARKER_CAPACITY) return 0U;
    output[0] = '\0';
    if (id == 0UL || height == 0U || height > OC_FIGURE_HEIGHT_MAX) return 0U;
    used = 0U;
    output[used++] = OC_FIGURE_BEGIN;
    used += put_decimal(output + used, id);
    output[used++] = ':';
    used += put_decimal(output + used, (unsigned long)height);
    output[used++] = OC_FIGURE_END;
    output[used] = '\0';
    return used;
}

/* Reads decimal digits from text[*at..length); 0 without any or on overflow. */
static int read_decimal(const char *text, size_t length, size_t *at, unsigned long limit,
    unsigned long *value)
{
    size_t start;
    unsigned long result;
    start = *at;
    result = 0UL;
    while (*at < length && text[*at] >= '0' && text[*at] <= '9') {
        unsigned long digit;
        digit = (unsigned long)(text[*at] - '0');
        if (result > (limit - digit) / 10UL) return 0;
        result = result * 10UL + digit;
        (*at)++;
        if (*at - start > 10U) return 0;
    }
    if (*at == start) return 0;
    *value = result;
    return 1;
}

int oc_figure_parse(const char *line, size_t length, unsigned long *id,
    unsigned int *height, size_t *marker_length)
{
    size_t at;
    unsigned long parsed_id;
    unsigned long parsed_height;
    if (line == NULL || length < 5U || line[0] != OC_FIGURE_BEGIN) return 0;
    at = 1U;
    if (!read_decimal(line, length, &at, 0xFFFFFFFFUL, &parsed_id) || parsed_id == 0UL)
        return 0;
    if (at >= length || line[at] != ':') return 0;
    at++;
    if (!read_decimal(line, length, &at, (unsigned long)OC_FIGURE_HEIGHT_MAX, &parsed_height) ||
            parsed_height == 0UL)
        return 0;
    if (at >= length || line[at] != OC_FIGURE_END) return 0;
    at++;
    if (id != NULL) *id = parsed_id;
    if (height != NULL) *height = (unsigned int)parsed_height;
    if (marker_length != NULL) *marker_length = at;
    return 1;
}

size_t oc_figure_format_pending(char *output, size_t capacity, unsigned long seq)
{
    return oc_figure_format_pending_at(output, capacity, seq, 0U);
}

size_t oc_figure_format_pending_at(char *output, size_t capacity, unsigned long seq,
    unsigned int index)
{
    size_t used;
    if (output == NULL || capacity < OC_FIGURE_MARKER_CAPACITY) return 0U;
    output[0] = '\0';
    if (seq == 0UL || index > OC_FIGURE_INDEX_MAX) return 0U;
    used = 0U;
    output[used++] = OC_FIGURE_BEGIN;
    output[used++] = '?';
    used += put_decimal(output + used, seq);
    /* The first picture keeps the 0.9.31 form. */
    if (index != 0U) {
        output[used++] = '.';
        used += put_decimal(output + used, (unsigned long)index);
    }
    output[used++] = OC_FIGURE_END;
    output[used] = '\0';
    return used;
}

int oc_figure_parse_pending(const char *line, size_t length, unsigned long *seq,
    size_t *marker_length)
{
    return oc_figure_parse_pending_at(line, length, seq, NULL, marker_length);
}

int oc_figure_parse_pending_at(const char *line, size_t length, unsigned long *seq,
    unsigned int *index, size_t *marker_length)
{
    size_t at;
    unsigned long parsed;
    unsigned long picture;
    if (line == NULL || length < 4U || line[0] != OC_FIGURE_BEGIN || line[1] != '?') return 0;
    at = 2U;
    if (!read_decimal(line, length, &at, 0xFFFFFFFFUL, &parsed) || parsed == 0UL) return 0;
    picture = 0UL;
    if (at < length && line[at] == '.') {
        at++;
        /* ".0" is never written: the first picture has no index. */
        if (!read_decimal(line, length, &at, (unsigned long)OC_FIGURE_INDEX_MAX, &picture) ||
            picture == 0UL)
            return 0;
    }
    if (at >= length || line[at] != OC_FIGURE_END) return 0;
    if (seq != NULL) *seq = parsed;
    if (index != NULL) *index = (unsigned int)picture;
    if (marker_length != NULL) *marker_length = at + 1U;
    return 1;
}

unsigned int oc_figure_rows(unsigned int height, unsigned int row_height)
{
    unsigned int rows;
    if (row_height == 0U || height == 0U) return 0U;
    rows = (height + row_height - 1U) / row_height;
    if (rows > OC_FIGURE_ROWS_MAX) rows = OC_FIGURE_ROWS_MAX;
    return rows;
}

/* Length of a marker starting at text[at] (0: none) within length bytes. */
static size_t marker_at(const char *text, size_t length, size_t at)
{
    size_t marker;
    if (oc_figure_parse(text + at, length - at, NULL, NULL, &marker)) return marker;
    if (oc_figure_parse_pending(text + at, length - at, NULL, &marker)) return marker;
    return 0U;
}

size_t oc_figure_stripped_length(const char *text, size_t length)
{
    size_t at;
    size_t count;
    if (text == NULL) return 0U;
    count = 0U;
    at = 0U;
    while (at < length) {
        size_t marker;
        if (text[at] == OC_FIGURE_BEGIN) {
            marker = marker_at(text, length, at);
            at += marker != 0U ? marker : 1U;
            continue;
        }
        if (text[at] != OC_FIGURE_END && text[at] != OC_CODE_MARK) count++;
        at++;
    }
    return count;
}

size_t oc_figure_strip(char *output, size_t capacity, const char *text, size_t length)
{
    size_t at;
    size_t used;
    if (output == NULL || capacity == 0U) return 0U;
    output[0] = '\0';
    if (text == NULL) return 0U;
    used = 0U;
    at = 0U;
    while (at < length && used + 1U < capacity) {
        size_t marker;
        if (text[at] == OC_FIGURE_BEGIN) {
            marker = marker_at(text, length, at);
            at += marker != 0U ? marker : 1U;
            continue;
        }
        if (text[at] != OC_FIGURE_END && text[at] != OC_CODE_MARK) output[used++] = text[at];
        at++;
    }
    output[used] = '\0';
    return used;
}

unsigned int oc_figure_scrub(char *text)
{
    unsigned int count;
    count = 0U;
    if (text == NULL) return 0U;
    for (; *text != '\0'; text++) {
        if (*text == OC_FIGURE_BEGIN || *text == OC_FIGURE_END) {
            *text = '?';
            count++;
        }
    }
    return count;
}
