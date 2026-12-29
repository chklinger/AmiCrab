#include <string.h>

#include "openclaw/oc_screen_mode.h"
#include "openclaw/oc_text.h"

static void copy_bounded(char *output, size_t capacity, const char *input)
{
    size_t length;
    if (output == NULL || capacity == 0U) return;
    if (input == NULL) input = "";
    length = strlen(input);
    if (length >= capacity) length = capacity - 1U;
    memcpy(output, input, length);
    output[length] = '\0';
}

static void append_bounded(char *output, size_t capacity, const char *input)
{
    size_t used;
    if (output == NULL || capacity == 0U) return;
    used = strlen(output);
    if (used + 1U >= capacity) return;
    copy_bounded(output + used, capacity - used, input);
}

static void append_decimal(char *output, size_t capacity, unsigned long value)
{
    char digits[12];
    char text[12];
    unsigned int count;
    unsigned int i;
    count = 0U;
    do {
        digits[count++] = (char)('0' + (int)(value % 10UL));
        value /= 10UL;
    } while (value != 0UL && count < sizeof(digits) - 1U);
    for (i = 0U; i < count; i++) text[i] = digits[count - 1U - i];
    text[count] = '\0';
    append_bounded(output, capacity, text);
}

void oc_screen_mode_clear(oc_screen_mode *mode)
{
    if (mode == NULL) return;
    memset(mode, 0, sizeof(*mode));
    mode->display_id = OC_SCREEN_INVALID_ID;
}

int oc_screen_mode_plausible(const oc_screen_mode *mode)
{
    if (mode == NULL || !mode->set) return 0;
    return mode->display_id != OC_SCREEN_INVALID_ID &&
        mode->width >= OC_SCREEN_MIN_WIDTH && mode->width <= OC_SCREEN_MAX_SIZE &&
        mode->height >= OC_SCREEN_MIN_HEIGHT && mode->height <= OC_SCREEN_MAX_SIZE &&
        mode->depth >= OC_SCREEN_MIN_DEPTH && mode->depth <= OC_SCREEN_MAX_DEPTH;
}

static int hex_digit(char c, unsigned long *value)
{
    if (c >= '0' && c <= '9') *value = (unsigned long)(c - '0');
    else if (c >= 'a' && c <= 'f') *value = (unsigned long)(c - 'a') + 10UL;
    else if (c >= 'A' && c <= 'F') *value = (unsigned long)(c - 'A') + 10UL;
    else return 0;
    return 1;
}

/* Decimal field up to the next ',' or the end; at most 5 digits. */
static int parse_field(const char **cursor, unsigned long *value, int last)
{
    const char *text;
    unsigned long result;
    unsigned int digits;
    text = *cursor;
    result = 0UL;
    digits = 0U;
    while (*text >= '0' && *text <= '9') {
        if (++digits > 5U) return 0;
        result = result * 10UL + (unsigned long)(*text - '0');
        text++;
    }
    if (digits == 0U) return 0;
    if (last) {
        if (*text != '\0') return 0;
    } else {
        if (*text != ',') return 0;
        text++;
    }
    *cursor = text;
    *value = result;
    return 1;
}

int oc_screen_mode_parse(const char *text, oc_screen_mode *mode)
{
    oc_screen_mode parsed;
    unsigned long id;
    unsigned long digit;
    unsigned long depth;
    unsigned int count;
    if (mode == NULL) return 0;
    oc_screen_mode_clear(mode);
    if (text == NULL || text[0] != '0' || (text[1] != 'x' && text[1] != 'X')) return 0;
    text += 2;
    id = 0UL;
    count = 0U;
    while (count < 9U && hex_digit(*text, &digit)) {
        id = (id << 4) | digit;
        text++;
        count++;
    }
    if (count != 8U || *text != ',') return 0;
    text++;
    oc_screen_mode_clear(&parsed);
    parsed.set = 1;
    parsed.display_id = id & 0xFFFFFFFFUL;
    if (!parse_field(&text, &parsed.width, 0) ||
        !parse_field(&text, &parsed.height, 0) ||
        !parse_field(&text, &depth, 1)) return 0;
    if (depth > OC_SCREEN_MAX_DEPTH) return 0;
    parsed.depth = (unsigned int)depth;
    if (!oc_screen_mode_plausible(&parsed)) return 0;
    *mode = parsed;
    return 1;
}

int oc_screen_mode_format(const oc_screen_mode *mode, char *output, size_t capacity)
{
    static const char hex[] = "0123456789ABCDEF";
    char id[11];
    int i;
    unsigned long value;
    if (output == NULL || capacity == 0U) return 0;
    output[0] = '\0';
    if (!oc_screen_mode_plausible(mode) || capacity < OC_SCREEN_MODE_TEXT_CAPACITY) return 0;
    id[0] = '0';
    id[1] = 'x';
    value = mode->display_id;
    for (i = 9; i >= 2; i--) {
        id[i] = hex[value & 15UL];
        value >>= 4;
    }
    id[10] = '\0';
    copy_bounded(output, capacity, id);
    append_bounded(output, capacity, ",");
    append_decimal(output, capacity, mode->width);
    append_bounded(output, capacity, ",");
    append_decimal(output, capacity, mode->height);
    append_bounded(output, capacity, ",");
    append_decimal(output, capacity, (unsigned long)mode->depth);
    return 1;
}

int oc_screen_kind_parse(const char *text, int *custom)
{
    if (text == NULL || custom == NULL) return 0;
    if (strcmp(text, "WORKBENCH") == 0) { *custom = 0; return 1; }
    if (strcmp(text, "CUSTOM") == 0) { *custom = 1; return 1; }
    return 0;
}

const char *oc_screen_kind_text(int custom)
{
    return custom ? "CUSTOM" : "WORKBENCH";
}

oc_screen_result oc_screen_mode_check(const oc_screen_mode *mode,
    const oc_screen_caps *caps)
{
    if (mode == NULL || !mode->set) return OC_SCREEN_NOT_SET;
    if (!oc_screen_mode_plausible(mode)) return OC_SCREEN_INVALID;
    if (caps == NULL || !caps->available) return OC_SCREEN_UNAVAILABLE;
    if (caps->max_depth != 0U && mode->depth > caps->max_depth) return OC_SCREEN_TOO_DEEP;
    /* Zero limits mean graphics.library did not report them. */
    if ((caps->min_width != 0UL && mode->width < caps->min_width) ||
        (caps->min_height != 0UL && mode->height < caps->min_height) ||
        (caps->max_width != 0UL && mode->width > caps->max_width) ||
        (caps->max_height != 0UL && mode->height > caps->max_height))
        return OC_SCREEN_BAD_SIZE;
    return OC_SCREEN_OK;
}

void oc_screen_fallback_text(oc_screen_result result, long open_error,
    char *output, size_t capacity)
{
    const char *reason;
    switch (result) {
    case OC_SCREEN_NOT_SET:
        reason = oc_text(MSG_SCR_NOT_SET);
        break;
    case OC_SCREEN_INVALID:
        reason = oc_text(MSG_SCR_INVALID);
        break;
    case OC_SCREEN_UNAVAILABLE:
        reason = oc_text(MSG_SCR_UNAVAILABLE);
        break;
    case OC_SCREEN_TOO_DEEP:
        reason = oc_text(MSG_SCR_TOO_DEEP);
        break;
    case OC_SCREEN_BAD_SIZE:
        reason = oc_text(MSG_SCR_BAD_SIZE);
        break;
    case OC_SCREEN_OPEN_FAILED:
        reason = open_error == 3L || open_error == 4L
            ? oc_text(MSG_SCR_NO_MEMORY)
            : oc_text(MSG_SCR_OPEN_FAILED);
        break;
    case OC_SCREEN_WINDOW_FAILED:
        reason = oc_text(MSG_SCR_WINDOW);
        break;
    default:
        reason = oc_text(MSG_SCR_UNKNOWN);
        break;
    }
    if (output == NULL || capacity == 0U) return;
    (void)oc_text_format(output, capacity, MSG_SCR_FALLBACK, reason, NULL);
}

void oc_screen_mode_describe(const oc_screen_mode *mode, const char *name,
    char *output, size_t capacity)
{
    if (output == NULL || capacity == 0U) return;
    if (!oc_screen_mode_plausible(mode)) {
        copy_bounded(output, capacity, oc_text(MSG_SCR_NO_MODE));
        return;
    }
    output[0] = '\0';
    append_decimal(output, capacity, mode->width);
    append_bounded(output, capacity, " x ");
    append_decimal(output, capacity, mode->height);
    append_bounded(output, capacity, ", ");
    append_decimal(output, capacity, (unsigned long)mode->depth);
    append_bounded(output, capacity, " ");
    append_bounded(output, capacity, oc_text(MSG_SCR_BITS));
    if (name != NULL && name[0] != '\0') {
        append_bounded(output, capacity, " (");
        append_bounded(output, capacity, name);
        append_bounded(output, capacity, ")");
    }
}

int oc_screen_window_box(unsigned long screen_width, unsigned long screen_height,
    unsigned long bar_height, long *left, long *top,
    unsigned long *width, unsigned long *height)
{
    unsigned long first;
    if (left == NULL || top == NULL || width == NULL || height == NULL) return 0;
    /* The title bar is BarHeight + 1 lines high. */
    first = bar_height + 1UL;
    if (screen_width < OC_SCREEN_MIN_WIDTH || screen_height <= first ||
        screen_height - first < OC_SCREEN_MIN_HEIGHT - 50UL) return 0;
    *left = 0L;
    *top = (long)first;
    *width = screen_width;
    *height = screen_height - first;
    return 1;
}

static unsigned long tab_row_need(const unsigned long *widths, unsigned int count)
{
    unsigned long need;
    unsigned int i;
    need = OC_SCREEN_TAB_ENDS;
    for (i = 0U; i < count; i++) need += widths[i] + OC_SCREEN_TAB_FRAME;
    return need;
}

int oc_screen_tab_row(const unsigned long *screen_widths, const unsigned long *fallback_widths,
    unsigned int count, unsigned long screen_width, unsigned long *min_width)
{
    unsigned long room;
    unsigned long need;
    unsigned long fallback;
    if (min_width == NULL) return 0;
    room = screen_width > OC_SCREEN_TAB_MARGIN ? screen_width - OC_SCREEN_TAB_MARGIN : 0UL;
    if (screen_widths == NULL) {
        *min_width = room;
        return 0;
    }
    need = tab_row_need(screen_widths, count);
    if (need <= room) {
        *min_width = need;
        return 0;
    }
    /* A wider screen font on a narrow screen: the last tabs would be left
     * out, so the row's titles take the fallback font when that fits
     * (or at least is narrower). */
    if (fallback_widths != NULL) {
        fallback = tab_row_need(fallback_widths, count);
        if (fallback < need) {
            *min_width = fallback < room ? fallback : room;
            return 1;
        }
    }
    *min_width = room;
    return 0;
}

/* Pixels by which a size passes the screen, in both directions. */
static unsigned long overflow(unsigned long screen_width, unsigned long screen_height,
    unsigned long width, unsigned long height)
{
    unsigned long over;
    over = width > screen_width ? width - screen_width : 0UL;
    over += height > screen_height ? height - screen_height : 0UL;
    return over;
}

int oc_screen_prefs_font(unsigned long screen_width, unsigned long screen_height,
    unsigned long need_width, unsigned long need_height,
    unsigned long fallback_width, unsigned long fallback_height)
{
    unsigned long over;
    over = overflow(screen_width, screen_height, need_width, need_height);
    if (over == 0UL) return 0;
    if (fallback_width == 0UL && fallback_height == 0UL) return 0;
    return overflow(screen_width, screen_height, fallback_width, fallback_height) < over;
}

unsigned int oc_screen_prefs_layout(unsigned long screen_width, unsigned long screen_height,
    const unsigned long *widths, const unsigned long *heights, unsigned int count)
{
    unsigned int i;
    unsigned int best;
    unsigned long best_over;
    unsigned long over;
    int found;
    if (widths == NULL || heights == NULL) return 0U;
    best = 0U;
    best_over = 0UL;
    found = 0;
    for (i = 0U; i < count; i++) {
        if (widths[i] == 0UL && heights[i] == 0UL) continue;
        over = overflow(screen_width, screen_height, widths[i], heights[i]);
        if (over == 0UL) return i;
        if (!found || over < best_over) {
            best = i;
            best_over = over;
            found = 1;
        }
    }
    return best;
}

int oc_screen_prefs_status_beside(unsigned int variant)
{
    return variant == OC_SCREEN_PREFS_COMPACT || variant == OC_SCREEN_PREFS_SHORT;
}

int oc_screen_prefs_hotkeys_apart(unsigned int variant)
{
    return variant == OC_SCREEN_PREFS_SHORT;
}
