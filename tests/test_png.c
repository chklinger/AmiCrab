#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_png.h"

/*
 * Encodes test images and writes <dir>/<name>.png plus <name>.raw (the packed
 * rows that were fed). scripts/check-png-roundtrip.mjs inflates every PNG
 * with zlib and compares it byte for byte with the raw rows.
 * Without a <dir> argument the images are encoded and checked in memory only;
 * nothing is written, so a bare run never drops output into the source tree.
 */

static int failures = 0;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

typedef struct sink_buffer {
    unsigned char *data;
    size_t length;
    size_t capacity;
    unsigned long calls;
} sink_buffer;

static int sink_append(void *user, const unsigned char *data, size_t length)
{
    sink_buffer *sink;
    sink = (sink_buffer *)user;
    sink->calls++;
    if (sink->length + length > sink->capacity) {
        size_t capacity;
        unsigned char *grown;
        capacity = sink->capacity != 0U ? sink->capacity : 4096U;
        while (capacity < sink->length + length) capacity *= 2U;
        grown = (unsigned char *)realloc(sink->data, capacity);
        if (grown == NULL) return 0;
        sink->data = grown;
        sink->capacity = capacity;
    }
    memcpy(sink->data + sink->length, data, length);
    sink->length += length;
    return 1;
}

static int sink_fail_after(void *user, const unsigned char *data, size_t length)
{
    unsigned long *budget;
    (void)data;
    (void)length;
    budget = (unsigned long *)user;
    if (*budget == 0UL) return 0;
    (*budget)--;
    return 1;
}

static unsigned long seed = 12345UL;

static unsigned int next_random(void)
{
    seed = seed * 1103515245UL + 12345UL;
    return (unsigned int)((seed >> 16) & 0x7fffU);
}

enum { PATTERN_FLAT, PATTERN_TEXT, PATTERN_NOISE, PATTERN_GRADIENT };

static unsigned int pixel(int pattern, unsigned long x, unsigned long y, unsigned int colors)
{
    switch (pattern) {
    case PATTERN_FLAT: return (x / 37UL + y / 23UL) % 2UL == 0UL ? 0U : 1U % colors;
    case PATTERN_TEXT:
        /* Glyph-like 8x8 cells on a window background. */
        if (y % 12UL < 8UL && x % 9UL < 8UL && ((x * 7UL + y * 13UL + (x / 9UL) * 5UL) % 5UL) < 2UL)
            return 1U % colors;
        return (y < 11UL) ? 3U % colors : 0U;
    case PATTERN_NOISE: return next_random() % colors;
    default: return (unsigned int)((x + y) % colors);
    }
}

static void encode(const char *dir, const char *name, unsigned long width, unsigned long height,
    unsigned int bit_depth, unsigned int color_type, int pattern)
{
    static oc_png_encoder encoder;
    sink_buffer sink;
    unsigned char palette[768];
    unsigned char *pens;
    unsigned char *row;
    unsigned char *raw;
    size_t row_bytes;
    unsigned long x;
    unsigned long y;
    unsigned int colors;
    unsigned int i;
    char path[512];
    FILE *file;
    memset(&sink, 0, sizeof(sink));
    colors = color_type == 2U ? 256U : (1U << bit_depth);
    for (i = 0U; i < 256U; i++) {
        palette[i * 3U] = (unsigned char)i;
        palette[i * 3U + 1U] = (unsigned char)(255U - i);
        palette[i * 3U + 2U] = (unsigned char)(i * 3U);
    }
    row_bytes = oc_png_row_bytes(width, bit_depth, color_type);
    pens = (unsigned char *)malloc((size_t)width * 3U);
    row = (unsigned char *)malloc(row_bytes);
    raw = (unsigned char *)malloc(row_bytes * (size_t)height);
    if (pens == NULL || row == NULL || raw == NULL) {
        expect_true(0, "allocation");
        return;
    }
    expect_true(oc_png_begin(&encoder, width, height, bit_depth, color_type, palette,
        color_type == 3U ? colors : 0U, sink_append, &sink) == OC_PNG_OK, name);
    for (y = 0UL; y < height; y++) {
        if (color_type == 2U) {
            for (x = 0UL; x < width; x++) {
                unsigned int value;
                value = pixel(pattern, x, y, 4U);
                row[x * 3UL] = (unsigned char)(value * 80U);
                row[x * 3UL + 1UL] = (unsigned char)(pattern == PATTERN_NOISE ? next_random() : value * 20U);
                row[x * 3UL + 2UL] = (unsigned char)(x & 255UL);
            }
        } else {
            for (x = 0UL; x < width; x++) pens[x] = (unsigned char)pixel(pattern, x, y, colors);
            oc_png_pack_row(pens, width, bit_depth, row);
        }
        memcpy(raw + row_bytes * (size_t)y, row, row_bytes);
        expect_true(oc_png_row(&encoder, row) == OC_PNG_OK, "row accepted");
    }
    expect_true(oc_png_row(&encoder, row) == OC_PNG_STATE, "extra row refused");
    expect_true(oc_png_end(&encoder) == OC_PNG_OK, "end");
    expect_true(oc_png_end(&encoder) == OC_PNG_STATE, "second end refused");
    printf("%s %lux%lu depth=%u type=%u raw=%lu png=%lu (%lu%%) sink_calls=%lu repeated_rows=%lu\n", name, width, height,
        bit_depth, color_type, encoder.raw_bytes, (unsigned long)sink.length,
        encoder.raw_bytes != 0UL ? (unsigned long)sink.length * 100UL / encoder.raw_bytes : 0UL, sink.calls,
        encoder.repeated_rows);
    if (dir == NULL || strlen(dir) + strlen(name) + 6U > sizeof(path)) {
        free(sink.data);
        free(pens);
        free(row);
        free(raw);
        return;
    }
    strcpy(path, dir);
    strcat(path, "/");
    strcat(path, name);
    strcat(path, ".png");
    file = fopen(path, "wb");
    if (file != NULL) { fwrite(sink.data, 1U, sink.length, file); fclose(file); }
    strcpy(path + strlen(path) - 4U, ".raw");
    file = fopen(path, "wb");
    if (file != NULL) { fwrite(raw, 1U, row_bytes * (size_t)height, file); fclose(file); }
    free(sink.data);
    free(pens);
    free(row);
    free(raw);
}

int main(int argc, char **argv)
{
    static oc_png_encoder encoder;
    const char *dir;
    unsigned char palette[6] = { 0, 0, 0, 255, 255, 255 };
    unsigned char row[4] = { 0, 1, 0, 1 };
    unsigned long budget;
    dir = argc > 1 ? argv[1] : NULL;
    encode(dir, "tiny-1x1-d1", 1UL, 1UL, 1U, 3U, PATTERN_FLAT);
    encode(dir, "odd-13x7-d2", 13UL, 7UL, 2U, 3U, PATTERN_GRADIENT);
    encode(dir, "wb-640x256-d2", 640UL, 256UL, 2U, 3U, PATTERN_TEXT);
    encode(dir, "wb-640x512-d3as4", 640UL, 512UL, 4U, 3U, PATTERN_TEXT);
    encode(dir, "aga-800x600-d8", 800UL, 600UL, 8U, 3U, PATTERN_TEXT);
    encode(dir, "rtg-1024x768-d8", 1024UL, 768UL, 8U, 3U, PATTERN_TEXT);
    encode(dir, "rtg-1024x768-rgb", 1024UL, 768UL, 8U, 2U, PATTERN_TEXT);
    encode(dir, "noise-300x200-d8", 300UL, 200UL, 8U, 3U, PATTERN_NOISE);
    encode(dir, "noise-300x200-rgb", 300UL, 200UL, 8U, 2U, PATTERN_NOISE);
    encode(dir, "flat-1000x40-d1", 1000UL, 40UL, 1U, 3U, PATTERN_FLAT);

    expect_true(oc_png_begin(&encoder, 0UL, 1UL, 1U, 3U, palette, 2U, sink_append, NULL) == OC_PNG_INVALID,
        "zero width refused");
    expect_true(oc_png_begin(&encoder, 4UL, 1UL, 1U, 3U, palette, 3U, sink_append, NULL) == OC_PNG_INVALID,
        "palette larger than depth refused");
    expect_true(oc_png_begin(&encoder, 4UL, 1UL, 4U, 2U, palette, 0U, sink_append, NULL) == OC_PNG_INVALID,
        "RGB with depth 4 refused");
    budget = 2UL;
    expect_true(oc_png_begin(&encoder, 4UL, 1UL, 1U, 3U, palette, 2U, sink_fail_after, &budget) == OC_PNG_SINK_FAILED,
        "sink failure reported");
    budget = 100UL;
    expect_true(oc_png_begin(&encoder, 4UL, 1UL, 8U, 3U, palette, 2U, sink_fail_after, &budget) == OC_PNG_OK &&
        oc_png_row(&encoder, row) == OC_PNG_OK, "state before end");
    budget = 0UL;
    expect_true(oc_png_end(&encoder) == OC_PNG_SINK_FAILED, "sink failure at end reported");
    if (failures > 0) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("test_png: all tests passed\n");
    return 0;
}
