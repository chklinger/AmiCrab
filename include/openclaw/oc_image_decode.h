#ifndef OPENCLAW_OC_IMAGE_DECODE_H
#define OPENCLAW_OC_IMAGE_DECODE_H

#include <stddef.h>

/*
 * Pictures loaded from the Gateway become the transcript's small preview
 * (0.9.31): a PNG or a baseline JPEG is decoded row by row and sampled
 * into at most max_width x max_height RGB pixels, the same nearest-sample
 * rule as the capture's preview (source row y * H / h, column x * W / w,
 * size by oc_shot_fit), so a screenshot loaded back looks exactly as the
 * preview it was sent with. Platform-free and host-tested
 * (tests/test_image_decode.c).
 *
 * Supported: PNG of every colour type and bit depth, not interlaced
 * (an Adam7 picture is refused); JPEG baseline (SOF0) and extended
 * sequential with 8-bit Huffman (SOF1), one or three components, any
 * sampling up to 2x2, restart markers. Refused: progressive and
 * arithmetic JPEG, CMYK, 12-bit, everything else. The decoded picture is
 * never held: PNG needs two rows, JPEG one row of blocks.
 *
 * Bounds: at most OC_IMAGE_MAX_SIDE pixels per side and OC_IMAGE_MAX_PIXELS
 * pixels; work memory comes from the caller's allocator and is returned
 * before the call ends.
 */

#define OC_IMAGE_MAX_SIDE 8192UL
#define OC_IMAGE_MAX_PIXELS (16UL * 1024UL * 1024UL)

typedef enum oc_image_result {
    OC_IMAGE_OK = 0,
    OC_IMAGE_UNSUPPORTED = 1,  /* another format or a variant named above */
    OC_IMAGE_INVALID = 2,      /* corrupt or truncated */
    OC_IMAGE_TOO_LARGE = 3,    /* above the bounds */
    OC_IMAGE_NO_MEMORY = 4,
    OC_IMAGE_CANCELLED = 5
} oc_image_result;

typedef enum oc_image_format {
    OC_IMAGE_NONE = 0,
    OC_IMAGE_PNG = 1,
    OC_IMAGE_JPEG = 2
} oc_image_format;

typedef void *(*oc_image_alloc)(void *user, size_t bytes);
typedef void (*oc_image_free)(void *user, void *block, size_t bytes);
/* Polled now and then; 1 stops the decoder. */
typedef int (*oc_image_cancel)(void *user);

typedef struct oc_image_env {
    oc_image_alloc alloc;
    oc_image_free release;
    oc_image_cancel cancelled;
    void *user;
} oc_image_env;

/* What the bytes are by their signature. */
oc_image_format oc_image_sniff(const unsigned char *data, size_t length);

/*
 * Decodes data into preview (max_width * max_height * 3 bytes, owned by
 * the caller); *width and *height get the preview's size, *source_width
 * and *source_height the picture's (each may be NULL).
 */
oc_image_result oc_image_decode_preview(const unsigned char *data, size_t length,
    unsigned long max_width, unsigned long max_height, const oc_image_env *env,
    unsigned char *preview, unsigned long *width, unsigned long *height,
    unsigned long *source_width, unsigned long *source_height);

/* The preview's size for a picture (oc_shot_fit's rule). */
void oc_image_preview_size(unsigned long width, unsigned long height,
    unsigned long max_width, unsigned long max_height,
    unsigned long *out_width, unsigned long *out_height);

#endif
