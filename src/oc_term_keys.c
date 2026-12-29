#include <string.h>

#include "openclaw/oc_term_keys.h"

oc_term_key oc_term_key_from_raw(unsigned int raw)
{
    switch (raw & 0x7FU) {
    case 0x4CU: return OC_TERM_KEY_UP;
    case 0x4DU: return OC_TERM_KEY_DOWN;
    case 0x4EU: return OC_TERM_KEY_RIGHT;
    case 0x4FU: return OC_TERM_KEY_LEFT;
    case 0x50U: return OC_TERM_KEY_F1;
    case 0x51U: return OC_TERM_KEY_F2;
    case 0x52U: return OC_TERM_KEY_F3;
    case 0x53U: return OC_TERM_KEY_F4;
    case 0x54U: return OC_TERM_KEY_F5;
    case 0x55U: return OC_TERM_KEY_F6;
    case 0x56U: return OC_TERM_KEY_F7;
    case 0x57U: return OC_TERM_KEY_F8;
    case 0x58U: return OC_TERM_KEY_F9;
    case 0x59U: return OC_TERM_KEY_F10;
    case 0x4BU: return OC_TERM_KEY_F11;
    case 0x6FU: return OC_TERM_KEY_F12;
    case 0x5FU: return OC_TERM_KEY_HELP;
    case 0x46U: return OC_TERM_KEY_DELETE;
    case 0x47U: return OC_TERM_KEY_INSERT;
    case 0x48U: return OC_TERM_KEY_PAGE_UP;
    case 0x49U: return OC_TERM_KEY_PAGE_DOWN;
    case 0x70U: return OC_TERM_KEY_HOME;
    case 0x71U: return OC_TERM_KEY_END;
    case 0x42U: return OC_TERM_KEY_TAB;
    case 0x41U: return OC_TERM_KEY_BACKSPACE;
    case 0x44U: return OC_TERM_KEY_RETURN;
    case 0x43U: return OC_TERM_KEY_RETURN;
    case 0x45U: return OC_TERM_KEY_ESCAPE;
    default: return OC_TERM_KEY_NONE;
    }
}

static int put(char *output, size_t capacity, const char *text)
{
    size_t length = strlen(text);
    if (length > capacity || length > OC_TERM_KEY_SEQUENCE_MAX) return 0;
    memcpy(output, text, length);
    return (int)length;
}

/* xterm's modifier parameter: 1 + shift + 2 alt + 4 ctrl. */
static unsigned int modifier_code(unsigned int mods)
{
    return 1U + ((mods & OC_TERM_MOD_SHIFT) ? 1U : 0U) + ((mods & OC_TERM_MOD_ALT) ? 2U : 0U) +
        ((mods & OC_TERM_MOD_CTRL) ? 4U : 0U);
}

/* CSI 1;m final or SS3/CSI final without modifiers. */
static int cursor_style(char final, unsigned int mods, int app, char *output, size_t capacity)
{
    char buffer[OC_TERM_KEY_SEQUENCE_MAX + 1U];
    unsigned int m = modifier_code(mods);
    if (m == 1U) {
        buffer[0] = '\033';
        buffer[1] = app ? 'O' : '[';
        buffer[2] = final;
        buffer[3] = '\0';
    } else {
        buffer[0] = '\033';
        buffer[1] = '[';
        buffer[2] = '1';
        buffer[3] = ';';
        buffer[4] = (char)('0' + m);
        buffer[5] = final;
        buffer[6] = '\0';
    }
    return put(output, capacity, buffer);
}

/* CSI n ~ or CSI n;m ~ */
static int tilde_style(unsigned int number, unsigned int mods, char *output, size_t capacity)
{
    char buffer[OC_TERM_KEY_SEQUENCE_MAX + 1U];
    unsigned int m = modifier_code(mods);
    size_t n = 0U;
    buffer[n++] = '\033';
    buffer[n++] = '[';
    if (number >= 10U) buffer[n++] = (char)('0' + number / 10U);
    buffer[n++] = (char)('0' + number % 10U);
    if (m != 1U) {
        buffer[n++] = ';';
        buffer[n++] = (char)('0' + m);
    }
    buffer[n++] = '~';
    buffer[n] = '\0';
    return put(output, capacity, buffer);
}

int oc_term_key_sequence(oc_term_key key, unsigned int mods, int app_cursor, char *output,
    size_t capacity)
{
    if (output == NULL) return 0;
    switch (key) {
    case OC_TERM_KEY_UP:
        if (mods == OC_TERM_MOD_SHIFT) return OC_TERM_KEY_RESULT_PAGE_UP;
        return cursor_style('A', mods, app_cursor, output, capacity);
    case OC_TERM_KEY_DOWN:
        if (mods == OC_TERM_MOD_SHIFT) return OC_TERM_KEY_RESULT_PAGE_DOWN;
        return cursor_style('B', mods, app_cursor, output, capacity);
    case OC_TERM_KEY_RIGHT:
        return cursor_style('C', mods, app_cursor, output, capacity);
    case OC_TERM_KEY_LEFT:
        return cursor_style('D', mods, app_cursor, output, capacity);
    case OC_TERM_KEY_HOME:
        return cursor_style('H', mods, app_cursor, output, capacity);
    case OC_TERM_KEY_END:
        return cursor_style('F', mods, app_cursor, output, capacity);
    case OC_TERM_KEY_F1:
    case OC_TERM_KEY_F2:
    case OC_TERM_KEY_F3:
    case OC_TERM_KEY_F4: {
        char final = (char)('P' + (key - OC_TERM_KEY_F1));
        if ((mods & OC_TERM_MOD_SHIFT) && (key == OC_TERM_KEY_F1 || key == OC_TERM_KEY_F2) &&
            !(mods & (OC_TERM_MOD_ALT | OC_TERM_MOD_CTRL)))
            /* Shift+F1/F2 stand for F11/F12 on a keyboard with ten keys. */
            return tilde_style(key == OC_TERM_KEY_F1 ? 23U : 24U, 0U, output, capacity);
        return cursor_style(final, mods, 1, output, capacity);
    }
    case OC_TERM_KEY_F5: return tilde_style(15U, mods, output, capacity);
    case OC_TERM_KEY_F6: return tilde_style(17U, mods, output, capacity);
    case OC_TERM_KEY_F7: return tilde_style(18U, mods, output, capacity);
    case OC_TERM_KEY_F8: return tilde_style(19U, mods, output, capacity);
    case OC_TERM_KEY_F9: return tilde_style(20U, mods, output, capacity);
    case OC_TERM_KEY_F10: return tilde_style(21U, mods, output, capacity);
    case OC_TERM_KEY_F11: return tilde_style(23U, mods, output, capacity);
    case OC_TERM_KEY_F12: return tilde_style(24U, mods, output, capacity);
    case OC_TERM_KEY_HELP: return tilde_style(28U, mods, output, capacity);
    case OC_TERM_KEY_INSERT: return tilde_style(2U, mods, output, capacity);
    case OC_TERM_KEY_DELETE: return tilde_style(3U, mods, output, capacity);
    case OC_TERM_KEY_PAGE_UP:
        if (mods == OC_TERM_MOD_SHIFT) return OC_TERM_KEY_RESULT_PAGE_UP;
        return tilde_style(5U, mods, output, capacity);
    case OC_TERM_KEY_PAGE_DOWN:
        if (mods == OC_TERM_MOD_SHIFT) return OC_TERM_KEY_RESULT_PAGE_DOWN;
        return tilde_style(6U, mods, output, capacity);
    case OC_TERM_KEY_TAB:
        return put(output, capacity, (mods & OC_TERM_MOD_SHIFT) ? "\033[Z" : "\t");
    case OC_TERM_KEY_BACKSPACE:
        return put(output, capacity, (mods & OC_TERM_MOD_CTRL) ? "\b" : "\177");
    case OC_TERM_KEY_RETURN:
        return put(output, capacity, "\r");
    case OC_TERM_KEY_ESCAPE:
        return put(output, capacity, "\033");
    default:
        return 0;
    }
}

static size_t utf8_of(unsigned char c, char *output)
{
    if (c < 0x80U) {
        output[0] = (char)c;
        return 1U;
    }
    output[0] = (char)(0xC0U | (c >> 6));
    output[1] = (char)(0x80U | (c & 0x3FU));
    return 2U;
}

size_t oc_term_key_text(const unsigned char *latin1, size_t length, unsigned int mods,
    char *output, size_t capacity)
{
    size_t used = 0U;
    size_t i;
    if (latin1 == NULL || output == NULL) return 0U;
    if ((mods & OC_TERM_MOD_CTRL) && length == 1U && (latin1[0] == ' ' || latin1[0] == '@' ||
            latin1[0] == '2')) {
        if (capacity < 1U) return 0U;
        output[0] = '\0';
        return 1U;
    }
    for (i = 0U; i < length; i++) {
        char bytes[2];
        size_t n = utf8_of(latin1[i], bytes);
        /* The keymap's CSI (0x9B) for unmapped keys is never text. */
        if (latin1[i] >= 0x80U && latin1[i] < 0xA0U) continue;
        if (used + n > capacity) return 0U;
        memcpy(output + used, bytes, n);
        used += n;
    }
    return used;
}

size_t oc_term_paste_chunk(const unsigned char *latin1, size_t length, size_t *offset,
    int bracketed, int *start_pending, int *end_pending, char *output, size_t capacity)
{
    static const char open_bracket[] = "\033[200~";
    static const char close_bracket[] = "\033[201~";
    size_t used = 0U;
    size_t i;
    if (latin1 == NULL || offset == NULL || start_pending == NULL || end_pending == NULL ||
        output == NULL)
        return 0U;
    if (*start_pending) {
        if (bracketed) {
            if (capacity < sizeof(open_bracket) - 1U) return 0U;
            memcpy(output, open_bracket, sizeof(open_bracket) - 1U);
            used = sizeof(open_bracket) - 1U;
        }
        *start_pending = 0;
    }
    for (i = *offset; i < length; i++) {
        unsigned char c = latin1[i];
        char bytes[2];
        size_t n;
        if (c == '\r') {
            if (i + 1U < length && latin1[i + 1U] == '\n') continue;
            c = '\r';
        } else if (c == '\n') {
            c = '\r';
        } else if ((c < 0x20U && c != '\t') || c == 0x7FU || (c >= 0x80U && c < 0xA0U)) {
            continue;
        }
        n = utf8_of(c, bytes);
        if (used + n > capacity) break;
        memcpy(output + used, bytes, n);
        used += n;
    }
    *offset = i;
    if (i >= length && *end_pending) {
        if (bracketed) {
            if (used + sizeof(close_bracket) - 1U > capacity) return used;
            memcpy(output + used, close_bracket, sizeof(close_bracket) - 1U);
            used += sizeof(close_bracket) - 1U;
        }
        *end_pending = 0;
    }
    return used;
}
