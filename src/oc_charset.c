#include "openclaw/oc_charset.h"

static int append_byte(char *output, size_t capacity, size_t *used, unsigned int value)
{
    if (*used + 1U >= capacity) return 0;
    output[(*used)++] = (char)value;
    return 1;
}

static int append_ascii(char *output, size_t capacity, size_t *used, const char *text)
{
    while (*text != '\0') {
        if (!append_byte(output, capacity, used, (unsigned char)*text++)) return 0;
    }
    return 1;
}

static size_t decode_utf8(const unsigned char *input, unsigned long *codepoint)
{
    unsigned int first;
    unsigned int second;
    unsigned int third;
    unsigned int fourth;
    first = input[0];
    if (first < 0x80U) {
        *codepoint = first;
        return 1U;
    }
    if (first >= 0xc2U && first <= 0xdfU) {
        second = input[1];
        if (second >= 0x80U && second <= 0xbfU) {
            *codepoint = ((unsigned long)(first & 0x1fU) << 6) |
                (unsigned long)(second & 0x3fU);
            return 2U;
        }
    } else if (first >= 0xe0U && first <= 0xefU) {
        second = input[1];
        if (second != 0U) {
            third = input[2];
            if (second >= 0x80U && second <= 0xbfU &&
                    third >= 0x80U && third <= 0xbfU &&
                    !(first == 0xe0U && second < 0xa0U) &&
                    !(first == 0xedU && second >= 0xa0U)) {
                *codepoint = ((unsigned long)(first & 0x0fU) << 12) |
                    ((unsigned long)(second & 0x3fU) << 6) |
                    (unsigned long)(third & 0x3fU);
                return 3U;
            }
        }
    } else if (first >= 0xf0U && first <= 0xf4U) {
        second = input[1];
        if (second != 0U) {
            third = input[2];
            if (third != 0U) {
                fourth = input[3];
                if (second >= 0x80U && second <= 0xbfU &&
                        third >= 0x80U && third <= 0xbfU &&
                        fourth >= 0x80U && fourth <= 0xbfU &&
                        !(first == 0xf0U && second < 0x90U) &&
                        !(first == 0xf4U && second > 0x8fU)) {
                    *codepoint = ((unsigned long)(first & 0x07U) << 18) |
                        ((unsigned long)(second & 0x3fU) << 12) |
                        ((unsigned long)(third & 0x3fU) << 6) |
                        (unsigned long)(fourth & 0x3fU);
                    return 4U;
                }
            }
        }
    }
    *codepoint = 0xfffdUL;
    return 1U;
}

static int append_amiga_codepoint(
    char *output,
    size_t capacity,
    size_t *used,
    unsigned long codepoint)
{
    if (codepoint == 0x09UL || codepoint == 0x0aUL || codepoint == 0x0dUL ||
            (codepoint >= 0x20UL && codepoint <= 0x7eUL))
        return append_byte(output, capacity, used, (unsigned int)codepoint);
    if (codepoint >= 0x00a0UL && codepoint <= 0x00ffUL)
        return append_byte(output, capacity, used, (unsigned int)codepoint);
    if (codepoint >= 0x0300UL && codepoint <= 0x036fUL) return 1;
    if (codepoint == 0xfe0fUL) return 1;
    if (codepoint == 0x2018UL || codepoint == 0x2019UL || codepoint == 0x2032UL)
        return append_byte(output, capacity, used, '\'');
    if (codepoint == 0x201cUL || codepoint == 0x201dUL || codepoint == 0x2033UL)
        return append_byte(output, capacity, used, '"');
    if (codepoint == 0x2013UL || codepoint == 0x2014UL || codepoint == 0x2212UL)
        return append_byte(output, capacity, used, '-');
    if (codepoint == 0x2026UL) return append_ascii(output, capacity, used, "...");
    if (codepoint == 0x2022UL) return append_byte(output, capacity, used, '*');
    if (codepoint == 0x20acUL) return append_ascii(output, capacity, used, "EUR");
    if (codepoint == 0x2190UL) return append_ascii(output, capacity, used, "<-");
    if (codepoint == 0x2192UL) return append_ascii(output, capacity, used, "->");
    if (codepoint == 0x2764UL) return append_ascii(output, capacity, used, "<3");
    if (codepoint == 0x1f44dUL) return append_ascii(output, capacity, used, "+1");
    if (codepoint == 0x1f47bUL) return append_ascii(output, capacity, used, ":-)");
    if (codepoint == 0x1f389UL) return append_byte(output, capacity, used, '*');
    return append_byte(output, capacity, used, '?');
}

int oc_utf8_to_amiga(
    const char *input,
    char *output,
    size_t capacity,
    size_t *output_length)
{
    const unsigned char *cursor;
    size_t used;
    if (input == NULL || output == NULL || capacity == 0U) return 0;
    cursor = (const unsigned char *)input;
    used = 0U;
    while (*cursor != '\0') {
        unsigned long codepoint;
        size_t consumed;
        consumed = decode_utf8(cursor, &codepoint);
        if (!append_amiga_codepoint(output, capacity, &used, codepoint)) {
            output[used] = '\0';
            return 0;
        }
        cursor += consumed;
    }
    output[used] = '\0';
    if (output_length != NULL) *output_length = used;
    return 1;
}

int oc_amiga_to_utf8(
    const char *input,
    char *output,
    size_t capacity,
    size_t *output_length)
{
    const unsigned char *cursor;
    size_t used;
    if (input == NULL || output == NULL || capacity == 0U) return 0;
    cursor = (const unsigned char *)input;
    used = 0U;
    while (*cursor != '\0') {
        unsigned int value;
        value = *cursor++;
        if (value < 0x80U) {
            if (!append_byte(output, capacity, &used, value)) goto full;
        } else if (value >= 0xa0U) {
            if (used + 2U >= capacity) goto full;
            if (!append_byte(output, capacity, &used, 0xc0U | (value >> 6)) ||
                    !append_byte(output, capacity, &used, 0x80U | (value & 0x3fU)))
                goto full;
        } else if (!append_byte(output, capacity, &used, '?')) {
            goto full;
        }
    }
    output[used] = '\0';
    if (output_length != NULL) *output_length = used;
    return 1;

full:
    output[used] = '\0';
    return 0;
}
