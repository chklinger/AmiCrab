#include "openclaw/oc_transcript_layout.h"
#include "openclaw/oc_text.h"
#include "openclaw/oc_transcript_figure.h"
#include "openclaw/oc_transcript_code.h"

#include <stdlib.h>
#include <string.h>

/* Unchanged leading lines of a rewrapped paragraph that are compared. */
#define OC_TL_KEPT 64U

void oc_tl_init(oc_transcript_layout *layout)
{
    unsigned int role;
    unsigned int byte;
    memset(layout, 0, sizeof(*layout));
    for (role = 0U; role < OC_TL_ROLES; role++) {
        layout->limit[role] = 1;
        for (byte = 0U; byte < 256U; byte++) layout->advance[role][byte] = 1;
    }
    for (byte = 0U; byte < 256U; byte++) layout->code_advance[byte] = 1;
    layout->code_indent = 0;
}

void oc_tl_free(oc_transcript_layout *layout)
{
    free(layout->lines);
    layout->lines = NULL;
    layout->count = 0UL;
    layout->capacity = 0UL;
    layout->valid = 0;
}

/* Speaker headings: the one list (oc_transcript_speaker, #31). */
int oc_tl_speaker_line(const char *line, size_t length)
{
    return oc_transcript_speaker(line, length) != OC_SPEAKER_NONE;
}

/* An own message waiting or held is drawn as own, like "You:" (#31). */
unsigned int oc_tl_physical_role(const char *line, size_t length,
    unsigned int previous)
{
    unsigned int speaker;
    speaker = oc_transcript_speaker(line, length);
    if (speaker == OC_SPEAKER_OWN) return OC_TL_ROLE_OWN;
    if (speaker == OC_SPEAKER_OTHER) return OC_TL_ROLE_NORMAL;
    return previous == OC_TL_ROLE_OWN ? OC_TL_ROLE_OWN : OC_TL_ROLE_NORMAL;
}

static int push_line(oc_transcript_layout *layout, size_t start, size_t length,
    unsigned int role, unsigned int figure, unsigned int code)
{
    oc_tl_line *line;
    if (layout->count == layout->capacity) {
        unsigned long capacity;
        oc_tl_line *grown;
        capacity = layout->capacity != 0UL ? layout->capacity * 2UL : 256UL;
        if (capacity > ((size_t)-1) / sizeof(oc_tl_line)) return 0;
        grown = (oc_tl_line *)realloc(layout->lines,
            (size_t)capacity * sizeof(oc_tl_line));
        if (grown == NULL) return 0;
        layout->lines = grown;
        layout->capacity = capacity;
    }
    line = &layout->lines[layout->count++];
    line->start = (unsigned long)start;
    line->length = (unsigned short)length;
    line->role = (unsigned char)role;
    line->figure = (unsigned char)figure;
    line->code = (unsigned char)code;
    return 1;
}

/* A code line's bytes start..end: broken at the column edge only, every
 * space kept; a blank one keeps its row. */
static int wrap_code(oc_transcript_layout *layout, const char *text, size_t start,
    size_t end, unsigned int role)
{
    int width;
    size_t position;
    width = layout->limit[role] - layout->code_indent;
    if (width < 1) width = 1;
    position = start;
    if (position == end) return push_line(layout, position, 0U, role, 0U, 1U);
    while (position < end) {
        size_t cursor;
        int pixels;
        cursor = position;
        pixels = 0;
        while (cursor < end && cursor - position < 0xFFFFU) {
            int step;
            step = layout->code_advance[(unsigned char)text[cursor]];
            if (pixels + step > width && cursor > position) break;
            pixels += step;
            cursor++;
        }
        if (!push_line(layout, position, cursor - position, role, 0U, 1U)) return 0;
        position = cursor;
    }
    return 1;
}

/* Appends the visual lines of every physical line from `start` on. */
static int wrap_from(oc_transcript_layout *layout, const char *text,
    size_t start, unsigned int role)
{
    for (;;) {
        size_t end;
        size_t position;
        size_t marker;
        const short *advance;
        int width;
        unsigned int rows;
        unsigned int height;
        unsigned int row;
        end = start;
        while (text[end] != '\0' && text[end] != '\n') end++;
        role = oc_tl_physical_role(text + start, end - start, role);
        if (end > start && text[start] == OC_CODE_MARK) {
            if (!wrap_code(layout, text, start + 1U, end, role)) return 0;
            if (text[end] == '\0') break;
            start = end + 1U;
            continue;
        }
        advance = layout->advance[role];
        width = layout->limit[role] > 0 ? layout->limit[role] : 1;
        position = start;
        rows = 0U;
        /* A figure line: its label wraps, the marker itself takes no room. */
        if (oc_figure_parse(text + start, end - start, NULL, &height, &marker)) {
            position = start + marker;
            rows = oc_figure_rows(height, layout->row_height);
        } else if (oc_figure_parse_pending(text + start, end - start, NULL, &marker)) {
            position = start + marker;
        }
        if (position == end && !push_line(layout, position, 0U, role, 0U, 0U)) return 0;
        while (position < end) {
            size_t cursor;
            size_t last_space;
            int pixels;
            cursor = position;
            last_space = (size_t)-1;
            pixels = 0;
            while (cursor < end && cursor - position < 0xFFFFU) {
                int step;
                if (text[cursor] == ' ' || text[cursor] == '\t') last_space = cursor;
                step = advance[(unsigned char)text[cursor]];
                if (pixels + step > width && cursor > position) break;
                pixels += step;
                cursor++;
                if (pixels >= width) break;
            }
            if (cursor < end && last_space != (size_t)-1 && last_space >= position) {
                cursor = last_space;
                if (cursor == position) cursor++;
            }
            if (cursor == position) cursor++;
            if (!push_line(layout, position, cursor - position, role, 0U, 0U)) return 0;
            position = cursor;
            while (position < end && (text[position] == ' ' || text[position] == '\t'))
                position++;
        }
        for (row = 0U; row < rows; row++)
            if (!push_line(layout, end, 0U, role, row + 1U, 0U)) return 0;
        if (text[end] == '\0') break;
        start = end + 1U;
    }
    return 1;
}

int oc_tl_wrap_all(oc_transcript_layout *layout, const char *text)
{
    layout->count = 0UL;
    layout->valid = wrap_from(layout, text != NULL ? text : "", 0U, OC_TL_ROLE_NORMAL);
    if (!layout->valid) layout->count = 0UL;
    return layout->valid;
}

/* Rewrap new_text from the physical line holding byte prefix, the first
 * that differs (prefix <= its length, a valid cache, texts not equal). */
static int rewrap_from(oc_transcript_layout *layout, const char *new_text, size_t prefix,
    unsigned long *first_changed)
{
    size_t start;
    unsigned long low;
    unsigned long high;
    unsigned long index;
    unsigned int role;
    oc_tl_line kept[OC_TL_KEPT];
    unsigned int kept_count;
    start = prefix;
    while (start > 0U && new_text[start - 1U] != '\n') start--;
    /* First cached line at or after the physical line start; the bytes
     * before it are unchanged, and so is their wrap. */
    low = 0UL;
    high = layout->count;
    while (low < high) {
        unsigned long middle;
        middle = low + (high - low) / 2UL;
        if (layout->lines[middle].start < (unsigned long)start) low = middle + 1UL;
        else high = middle;
    }
    role = low > 0UL ? layout->lines[low - 1UL].role : OC_TL_ROLE_NORMAL;
    /* Visual lines of the changed paragraph that lie wholly before the first
     * changed byte keep their pixels when they wrap the same way again. */
    kept_count = 0U;
    for (index = low; index < layout->count && kept_count < OC_TL_KEPT; index++) {
        if (layout->lines[index].start + layout->lines[index].length >
                (unsigned long)prefix)
            break;
        kept[kept_count++] = layout->lines[index];
    }
    layout->count = low;
    if (!wrap_from(layout, new_text, start, role)) {
        layout->count = 0UL;
        layout->valid = 0;
        return 0;
    }
    index = low;
    while (index - low < kept_count && index < layout->count &&
            layout->lines[index].start == kept[index - low].start &&
            layout->lines[index].length == kept[index - low].length &&
            layout->lines[index].role == kept[index - low].role &&
            layout->lines[index].figure == kept[index - low].figure &&
            layout->lines[index].code == kept[index - low].code)
        index++;
    *first_changed = index;
    return 1;
}

int oc_tl_update(oc_transcript_layout *layout, const char *old_text,
    const char *new_text, unsigned long *first_changed)
{
    size_t prefix;
    if (new_text == NULL) new_text = "";
    *first_changed = 0UL;
    if (!layout->valid || old_text == NULL) return oc_tl_wrap_all(layout, new_text);
    prefix = 0U;
    while (old_text[prefix] != '\0' && old_text[prefix] == new_text[prefix]) prefix++;
    if (old_text[prefix] == '\0' && new_text[prefix] == '\0') {
        *first_changed = OC_TL_NONE;
        return 1;
    }
    return rewrap_from(layout, new_text, prefix, first_changed);
}

int oc_tl_update_at(oc_transcript_layout *layout, const char *old_text, size_t old_length,
    const char *new_text, size_t new_length, size_t prefix, unsigned long *first_changed)
{
    if (new_text == NULL) {
        new_text = "";
        new_length = 0U;
    }
    *first_changed = 0UL;
    if (!layout->valid || old_text == NULL) return oc_tl_wrap_all(layout, new_text);
    /* The prefix is only trusted within both measured lengths (#32): one
     * beyond either text would index past its terminator. Such a caller
     * error costs one full wrap, never a read outside the buffers. */
    if (prefix > old_length || prefix > new_length) return oc_tl_wrap_all(layout, new_text);
    if (prefix == old_length && prefix == new_length) {
        *first_changed = OC_TL_NONE;
        return 1;
    }
    return rewrap_from(layout, new_text, prefix, first_changed);
}

int oc_tl_figure_row(const oc_transcript_layout *layout, const char *text,
    unsigned long line, unsigned long *id, unsigned int *height, unsigned int *row)
{
    const oc_tl_line *entry;
    size_t end;
    size_t start;
    if (text == NULL || !layout->valid || line >= layout->count) return 0;
    entry = &layout->lines[line];
    if (entry->figure == 0U) return 0;
    end = (size_t)entry->start;
    start = end;
    while (start > 0U && text[start - 1U] != '\n') start--;
    if (!oc_figure_parse(text + start, end - start, id, height, NULL)) return 0;
    if (row != NULL) *row = (unsigned int)entry->figure - 1U;
    return 1;
}

/* The advances and the left edge of a visual line's bytes. */
static const short *line_advance(const oc_transcript_layout *layout, const oc_tl_line *entry)
{
    return entry->code ? layout->code_advance : layout->advance[entry->role];
}

static int line_left(const oc_transcript_layout *layout, const oc_tl_line *entry)
{
    return entry->code ? layout->code_indent : 0;
}

size_t oc_tl_offset_at(const oc_transcript_layout *layout, const char *text,
    unsigned long line, int x)
{
    const oc_tl_line *entry;
    const short *advance;
    size_t character;
    int position;
    if (text == NULL) return 0U;
    if (!layout->valid || line >= layout->count) return strlen(text);
    entry = &layout->lines[line];
    advance = line_advance(layout, entry);
    position = line_left(layout, entry);
    for (character = 0U; character < entry->length; character++) {
        int step;
        step = advance[(unsigned char)text[entry->start + character]];
        if (x < position + step / 2) return (size_t)entry->start + character;
        position += step;
    }
    return (size_t)entry->start + entry->length;
}

int oc_tl_span(const oc_transcript_layout *layout, const char *text,
    unsigned long line, size_t select_start, size_t select_end, int *x0, int *x1)
{
    const oc_tl_line *entry;
    const short *advance;
    size_t base;
    size_t character;
    int position;
    int found;
    *x0 = 0;
    *x1 = 0;
    if (text == NULL || !layout->valid || line >= layout->count ||
            select_start >= select_end)
        return 0;
    entry = &layout->lines[line];
    base = (size_t)entry->start;
    if (base >= select_end || base + entry->length <= select_start) return 0;
    advance = line_advance(layout, entry);
    position = line_left(layout, entry);
    found = 0;
    for (character = 0U; character < entry->length; character++) {
        int step;
        step = advance[(unsigned char)text[base + character]];
        if (base + character >= select_start && base + character < select_end) {
            if (!found) *x0 = position;
            found = 1;
            *x1 = position + step;
        }
        position += step;
    }
    return found && *x1 > *x0;
}

int oc_tl_line_width(const oc_transcript_layout *layout, const char *text,
    unsigned long line)
{
    const oc_tl_line *entry;
    const short *advance;
    size_t character;
    int width;
    if (text == NULL || !layout->valid || line >= layout->count) return 0;
    entry = &layout->lines[line];
    advance = line_advance(layout, entry);
    width = line_left(layout, entry);
    for (character = 0U; character < entry->length; character++)
        width += advance[(unsigned char)text[entry->start + character]];
    return width;
}

unsigned int oc_palette_nearest(const unsigned long *palette, unsigned int count,
    unsigned long rgb)
{
    unsigned int index;
    unsigned int best;
    unsigned long best_distance;
    best = 0U;
    best_distance = (unsigned long)-1;
    for (index = 0U; index < count; index++) {
        long red;
        long green;
        long blue;
        unsigned long distance;
        red = (long)((palette[index] >> 16) & 0xFFUL) - (long)((rgb >> 16) & 0xFFUL);
        green = (long)((palette[index] >> 8) & 0xFFUL) - (long)((rgb >> 8) & 0xFFUL);
        blue = (long)(palette[index] & 0xFFUL) - (long)(rgb & 0xFFUL);
        distance = (unsigned long)(red * red) * 3UL + (unsigned long)(green * green) * 4UL +
            (unsigned long)(blue * blue) * 2UL;
        if (distance < best_distance) {
            best = index;
            best_distance = distance;
        }
    }
    return best;
}

unsigned int oc_palette_offer_count(unsigned int depth)
{
    if (depth >= 4U) return 16U;
    if (depth <= 1U) return 2U;
    return 1U << depth;
}
