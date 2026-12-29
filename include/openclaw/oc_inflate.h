#ifndef OPENCLAW_OC_INFLATE_H
#define OPENCLAW_OC_INFLATE_H

#include <stddef.h>

/*
 * A zlib (RFC 1950/1951) decoder for pictures loaded from the Gateway
 * (0.9.31; oc_image_decode.h). The compressed bytes are one contiguous
 * buffer; the decoded bytes go to a callback in pieces, and back
 * references are served from a 32 KiB window the caller provides, so the
 * decoded stream is never held as a whole. Stored, fixed and dynamic
 * Huffman blocks; preset dictionaries are refused. The Adler-32 check is
 * verified. Platform-free and host-tested (tests/test_image_decode.c).
 */

#define OC_INFLATE_WINDOW 32768U

typedef enum oc_inflate_result {
    OC_INFLATE_OK = 0,
    OC_INFLATE_TRUNCATED = 1,   /* the input ended inside the stream */
    OC_INFLATE_INVALID = 2,     /* not a zlib stream or a corrupt block */
    OC_INFLATE_STOPPED = 3      /* the output callback asked to stop */
} oc_inflate_result;

/* Takes decoded bytes; 0 stops the decoder. */
typedef int (*oc_inflate_output)(void *user, const unsigned char *data, size_t length);

/* window holds OC_INFLATE_WINDOW bytes. *consumed (may be NULL) gets the
 * input bytes the stream used. */
oc_inflate_result oc_inflate_zlib(const unsigned char *input, size_t length,
    unsigned char *window, oc_inflate_output output, void *user, size_t *consumed);

#endif
