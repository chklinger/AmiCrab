#ifndef OPENCLAW_OC_PNG_H
#define OPENCLAW_OC_PNG_H

#include <stddef.h>

/*
 * Streaming PNG encoder for screen snapshots on a 68030.
 *
 * Rows are fed one at a time and compressed immediately (zlib stream with
 * LZ77 over a 32 KiB window and fixed Huffman codes), so the raw image is
 * never held in memory. Compressed bytes leave through the sink as complete
 * PNG chunks (signature, IHDR, PLTE, IDAT chunks of at most
 * OC_PNG_IDAT_MAX bytes, IEND). The encoder state is one fixed allocation of
 * sizeof(oc_png_encoder) bytes; nothing else is allocated.
 *
 * Supported: color type 3 (palette, bit depth 1/2/4/8) and color type 2
 * (RGB, 8 bits per channel). Rows use PNG filter 0 (None).
 */

#define OC_PNG_WINDOW 32768U
#define OC_PNG_HASH_BITS 12U
#define OC_PNG_IDAT_MAX 16384U

typedef enum oc_png_result {
    OC_PNG_OK = 0,
    OC_PNG_INVALID = 1,
    OC_PNG_SINK_FAILED = 2,
    OC_PNG_STATE = 3
} oc_png_result;

/* Returns 1 when all bytes were taken. */
typedef int (*oc_png_sink)(void *user, const unsigned char *data, size_t length);

typedef struct oc_png_encoder {
    oc_png_sink sink;
    void *sink_user;
    unsigned long width;
    unsigned long height;
    unsigned long rows_written;
    size_t row_bytes;
    unsigned long adler_a;
    unsigned long adler_b;
    unsigned long bit_buffer;
    unsigned int bit_count;
    size_t out_length;
    size_t window_end;   /* bytes held in window */
    size_t position;     /* next byte to encode */
    unsigned long raw_bytes;
    unsigned long compressed_bytes;
    unsigned long repeated_rows;   /* rows coded as one copy of the previous */
    int failed;
    int finished;
    unsigned short head[1U << OC_PNG_HASH_BITS];
    unsigned short prev[OC_PNG_WINDOW];
    unsigned char window[2U * OC_PNG_WINDOW];
    unsigned char out[OC_PNG_IDAT_MAX];
} oc_png_encoder;

/* Bytes of one packed row: ceil(width * channels * bit_depth / 8). */
size_t oc_png_row_bytes(unsigned long width, unsigned int bit_depth, unsigned int color_type);

/*
 * Writes signature, IHDR and (for color type 3) PLTE. `palette` holds
 * `palette_entries` R,G,B triples (1..256).
 */
oc_png_result oc_png_begin(
    oc_png_encoder *encoder,
    unsigned long width,
    unsigned long height,
    unsigned int bit_depth,
    unsigned int color_type,
    const unsigned char *palette,
    unsigned int palette_entries,
    oc_png_sink sink,
    void *sink_user);

/* Feeds one packed row of oc_png_row_bytes() bytes. */
oc_png_result oc_png_row(oc_png_encoder *encoder, const unsigned char *row);

/* Flushes the stream after the last row and writes IEND. */
oc_png_result oc_png_end(oc_png_encoder *encoder);

/* Packs 8-bit pen numbers into 1/2/4-bit pixels (MSB first); 8 copies. */
void oc_png_pack_row(const unsigned char *pens, unsigned long width, unsigned int bit_depth,
    unsigned char *packed);

#endif
