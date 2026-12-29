/*
 * Pictures loaded from the Gateway (0.9.31): zlib (oc_inflate), PNG and
 * baseline JPEG into the transcript's preview (oc_image_decode). The
 * fixtures (tests/image_fixtures.h) come from tests/gen_image_fixtures.py:
 * PNG pixels follow png_pixel() below; JPEG previews are compared with
 * libjpeg's own decoding (djpeg -nosmooth -dct int).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_image_decode.h"
#include "openclaw/oc_inflate.h"
#include "image_fixtures.h"

static unsigned int failures;
static unsigned int checks;

#define CHECK(condition) check((condition) != 0, #condition, __LINE__)

static void check(int ok, const char *text, int line)
{
    checks++;
    if (ok) return;
    failures++;
    printf("FAIL line %d: %s\n", line, text);
}

/* --- allocator: counts, fails on request, and every block comes back ---- */

static long live_blocks;
static long fail_at = -1L;
static long allocations;
static size_t peak;
static size_t in_use;
static int cancel_after = -1;
static int cancel_polls;

static void *test_alloc(void *user, size_t bytes)
{
    void *block;
    (void)user;
    if (fail_at >= 0L && allocations++ >= fail_at) return NULL;
    block = malloc(bytes != 0U ? bytes : 1U);
    if (block != NULL) {
        live_blocks++;
        in_use += bytes;
        if (in_use > peak) peak = in_use;
    }
    return block;
}

static void test_free(void *user, void *block, size_t bytes)
{
    (void)user;
    free(block);
    live_blocks--;
    in_use -= bytes;
}

static int test_cancelled(void *user)
{
    (void)user;
    if (cancel_after < 0) return 0;
    return ++cancel_polls > cancel_after;
}

static const oc_image_env env = { test_alloc, test_free, test_cancelled, NULL };

static unsigned char preview[160U * 120U * 3U];

static void png_pixel(unsigned long x, unsigned long y, unsigned char *rgb)
{
    rgb[0] = (unsigned char)((x * 7UL + y * 3UL) & 255UL);
    rgb[1] = (unsigned char)((x * 2UL + y) & 255UL);
    rgb[2] = (unsigned char)((y * 5UL) & 255UL);
}

static unsigned char over_white(unsigned int value, unsigned int alpha)
{
    return (unsigned char)((value * alpha + 255U * (255U - alpha) + 127U) / 255U);
}

/* The colour the PNG fixture `kind` has at (x, y). */
static void expected(int kind, unsigned long x, unsigned long y, unsigned char *rgb)
{
    static const unsigned char palette[4][3] = { { 0, 0, 0 }, { 255, 0, 0 }, { 0, 255, 0 }, { 10, 20, 240 } };
    unsigned int value;
    switch (kind) {
    case 0:
        png_pixel(x, y, rgb);
        break;
    case 1:
        memcpy(rgb, palette[(x / 7UL + y / 5UL) % 4UL], 3U);
        break;
    case 2:
        png_pixel(x, y, rgb);
        value = (unsigned int)((x * 5UL + y * 3UL) & 255UL);
        rgb[0] = over_white(rgb[0], value);
        rgb[1] = over_white(rgb[1], value);
        rgb[2] = over_white(rgb[2], value);
        break;
    case 3:
        value = (unsigned int)(((x * 200UL + y * 90UL) & 0xFFFFUL) >> 8);
        rgb[0] = rgb[1] = rgb[2] = (unsigned char)value;
        break;
    default:
        rgb[0] = rgb[1] = rgb[2] = (unsigned char)(((x ^ y) & 1UL) ? 255U : 0U);
        break;
    }
}

static void test_png(const char *name, int kind, const unsigned char *data, size_t length,
    unsigned long width, unsigned long height)
{
    unsigned long w;
    unsigned long h;
    unsigned long sw;
    unsigned long sh;
    unsigned long ew;
    unsigned long eh;
    unsigned long x;
    unsigned long y;
    unsigned long wrong;
    oc_image_result result;
    wrong = 0UL;
    result = oc_image_decode_preview(data, length, 160UL, 120UL, &env, preview, &w, &h, &sw, &sh);
    oc_image_preview_size(width, height, 160UL, 120UL, &ew, &eh);
    CHECK(result == OC_IMAGE_OK && w == ew && h == eh && sw == width && sh == height);
    if (result != OC_IMAGE_OK) {
        printf("  %s: result %d\n", name, (int)result);
        return;
    }
    for (y = 0UL; y < h; y++)
        for (x = 0UL; x < w; x++) {
            unsigned char want[3];
            expected(kind, x * width / w, y * height / h, want);
            if (memcmp(preview + (y * w + x) * 3UL, want, 3U) != 0) wrong++;
        }
    CHECK(wrong == 0UL);
    if (wrong != 0UL) printf("  %s: %lu pixels differ\n", name, wrong);
}

/* A JPEG against libjpeg's samples (every 4th preview pixel). */
static void test_jpeg(const char *name, const unsigned char *data, size_t length,
    const unsigned char *samples, unsigned long width, unsigned long height)
{
    unsigned long w;
    unsigned long h;
    unsigned long x;
    unsigned long y;
    unsigned long count;
    unsigned int worst;
    unsigned long total;
    oc_image_result result;
    const unsigned char *sample;
    result = oc_image_decode_preview(data, length, 160UL, 120UL, &env, preview, &w, &h, NULL, NULL);
    CHECK(result == OC_IMAGE_OK);
    if (result != OC_IMAGE_OK) {
        printf("  %s: result %d\n", name, (int)result);
        return;
    }
    {
        unsigned long ew;
        unsigned long eh;
        oc_image_preview_size(width, height, 160UL, 120UL, &ew, &eh);
        CHECK(w == ew && h == eh);
    }
    worst = 0U;
    total = 0UL;
    count = 0UL;
    sample = samples;
    for (y = 0UL; y < h; y += 4UL)
        for (x = 0UL; x < w; x += 4UL) {
            unsigned int i;
            for (i = 0U; i < 3U; i++) {
                int d;
                d = (int)preview[(y * w + x) * 3UL + i] - (int)sample[i];
                if (d < 0) d = -d;
                if ((unsigned int)d > worst) worst = (unsigned int)d;
                total += (unsigned long)d;
            }
            sample += 3;
            count++;
        }
    /* A point inverse DCT against libjpeg's integer one: rounding only. */
    CHECK(worst <= 6U && total <= count * 3UL);
    printf("  %s: %lux%lu, %lu samples, worst %u, mean %lu/1000\n", name, w, h, count, worst,
        total * 1000UL / (count * 3UL));
}

static int collect(void *user, const unsigned char *data, size_t length)
{
    size_t *total;
    total = (size_t *)user;
    (void)data;
    *total += length;
    return 1;
}

static void test_inflate(void)
{
    static unsigned char window[OC_INFLATE_WINDOW];
    static const unsigned char stored[] = {
        0x78, 0x01, 0x01, 0x03, 0x00, 0xFC, 0xFF, 'a', 'b', 'c', 0x02, 0x4D, 0x01, 0x27 };
    unsigned char broken[sizeof(stored)];
    size_t total;
    size_t consumed;
    total = 0U;
    CHECK(oc_inflate_zlib(stored, sizeof(stored), window, collect, &total, &consumed) == OC_INFLATE_OK &&
        total == 3U && consumed == sizeof(stored));
    memcpy(broken, stored, sizeof(stored));
    broken[sizeof(stored) - 1U] ^= 1U;
    total = 0U;
    CHECK(oc_inflate_zlib(broken, sizeof(broken), window, collect, &total, NULL) == OC_INFLATE_INVALID);
    CHECK(oc_inflate_zlib(stored, 9U, window, collect, &total, NULL) == OC_INFLATE_TRUNCATED);
    broken[0] = 0x79;
    CHECK(oc_inflate_zlib(broken, sizeof(broken), window, collect, &total, NULL) == OC_INFLATE_INVALID);
    /* A preset dictionary is refused. */
    broken[0] = 0x78;
    broken[1] = 0xBB;
    CHECK(oc_inflate_zlib(broken, sizeof(broken), window, collect, &total, NULL) == OC_INFLATE_INVALID);
}

static void test_refusals(void)
{
    unsigned char *copy;
    unsigned long w;
    unsigned long h;
    size_t i;
    CHECK(oc_image_sniff(png_rgb, sizeof(png_rgb)) == OC_IMAGE_PNG);
    CHECK(oc_image_sniff(jpeg_420, sizeof(jpeg_420)) == OC_IMAGE_JPEG);
    CHECK(oc_image_sniff((const unsigned char *)"RIFF....WEBP", 12U) == OC_IMAGE_NONE);
    CHECK(oc_image_decode_preview((const unsigned char *)"RIFF....WEBPVP8 ", 16U, 160UL, 120UL, &env,
        preview, &w, &h, NULL, NULL) == OC_IMAGE_UNSUPPORTED);
    CHECK(oc_image_decode_preview(png_interlaced, sizeof(png_interlaced), 160UL, 120UL, &env, preview,
        &w, &h, NULL, NULL) == OC_IMAGE_UNSUPPORTED);
    CHECK(oc_image_decode_preview(jpeg_progressive, sizeof(jpeg_progressive), 160UL, 120UL, &env,
        preview, &w, &h, NULL, NULL) == OC_IMAGE_UNSUPPORTED);
    CHECK(oc_image_decode_preview(jpeg_arithmetic, sizeof(jpeg_arithmetic), 160UL, 120UL, &env,
        preview, &w, &h, NULL, NULL) == OC_IMAGE_UNSUPPORTED);
    CHECK(oc_image_decode_preview(jpeg_truncated, sizeof(jpeg_truncated), 160UL, 120UL, &env,
        preview, &w, &h, NULL, NULL) == OC_IMAGE_INVALID);
    copy = (unsigned char *)malloc(sizeof(png_rgb));
    if (copy != NULL) {
        memcpy(copy, png_rgb, sizeof(png_rgb));
        copy[PNG_RGB_IDAT + 60U] ^= 0x55U;
        CHECK(oc_image_decode_preview(copy, sizeof(png_rgb), 160UL, 120UL, &env, preview, &w, &h,
            NULL, NULL) == OC_IMAGE_INVALID);
        /* Every cut of the file is refused, never read beyond. */
        for (i = 8U; i < sizeof(png_rgb); i += 997U)
            CHECK(oc_image_decode_preview(copy, i, 160UL, 120UL, &env, preview, &w, &h, NULL, NULL) !=
                OC_IMAGE_OK);
        /* Too large: 9000 pixels wide. */
        memcpy(copy, png_rgb, sizeof(png_rgb));
        copy[16] = 0;
        copy[17] = 0;
        copy[18] = 0x23;
        copy[19] = 0x28;
        CHECK(oc_image_decode_preview(copy, sizeof(png_rgb), 160UL, 120UL, &env, preview, &w, &h,
            NULL, NULL) == OC_IMAGE_TOO_LARGE);
        free(copy);
    }
    for (i = 0U; i < sizeof(jpeg_420); i += 211U)
        CHECK(oc_image_decode_preview(jpeg_420, i, 160UL, 120UL, &env, preview, &w, &h, NULL, NULL) !=
            OC_IMAGE_OK);
    /* No memory at any allocation: refused, nothing kept. */
    for (i = 0U; i < 6U; i++) {
        fail_at = (long)i;
        allocations = 0L;
        CHECK(oc_image_decode_preview(png_rgb, sizeof(png_rgb), 160UL, 120UL, &env, preview, &w, &h,
            NULL, NULL) == OC_IMAGE_NO_MEMORY || i >= 5U);
        allocations = 0L;
        CHECK(oc_image_decode_preview(jpeg_420, sizeof(jpeg_420), 160UL, 120UL, &env, preview, &w, &h,
            NULL, NULL) != OC_IMAGE_OK || i >= 4U);
    }
    fail_at = -1L;
    /* Cancellation is polled. */
    cancel_after = 1;
    cancel_polls = 0;
    CHECK(oc_image_decode_preview(jpeg_420, sizeof(jpeg_420), 160UL, 120UL, &env, preview, &w, &h,
        NULL, NULL) == OC_IMAGE_CANCELLED);
    cancel_polls = 0;
    CHECK(oc_image_decode_preview(png_rgb, sizeof(png_rgb), 160UL, 120UL, &env, preview, &w, &h,
        NULL, NULL) == OC_IMAGE_CANCELLED);
    cancel_after = -1;
    CHECK(live_blocks == 0L);
}

int main(void)
{
    test_inflate();
    test_png("png_rgb", 0, png_rgb, sizeof(png_rgb), 190UL, 130UL);
    test_png("png_pal2", 1, png_pal2, sizeof(png_pal2), 170UL, 61UL);
    test_png("png_rgba", 2, png_rgba, sizeof(png_rgba), 48UL, 30UL);
    test_png("png_g16", 3, png_g16, sizeof(png_g16), 40UL, 24UL);
    test_png("png_g1", 4, png_g1, sizeof(png_g1), 37UL, 23UL);
    test_jpeg("jpeg_420 (restart markers)", jpeg_420, sizeof(jpeg_420), jpeg_420_samples, JPEG_420_INFO);
    test_jpeg("jpeg_422", jpeg_422, sizeof(jpeg_422), jpeg_422_samples, JPEG_422_INFO);
    test_jpeg("jpeg_444", jpeg_444, sizeof(jpeg_444), jpeg_444_samples, JPEG_444_INFO);
    test_jpeg("jpeg_gray", jpeg_gray, sizeof(jpeg_gray), jpeg_gray_samples, JPEG_GRAY_INFO);
    test_refusals();
    CHECK(live_blocks == 0L);
    printf("  peak work memory %lu bytes\n", (unsigned long)peak);
    if (failures != 0U) {
        printf("image decode: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("image decode tests passed (%u checks)\n", checks);
    return 0;
}
