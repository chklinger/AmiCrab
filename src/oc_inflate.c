#include "openclaw/oc_inflate.h"

#include <string.h>

/*
 * Canonical Huffman decoding with a count per code length and the symbols
 * in code order (RFC 1951, 3.2.2): a code is read bit by bit and compared
 * with the first code of its length. Small and exact; fast enough for the
 * bounded pictures it is used for.
 */

#define MAX_BITS 15
#define MAX_LITERALS 288
#define MAX_DISTANCES 32

typedef struct huffman {
    short count[MAX_BITS + 1];
    short symbol[MAX_LITERALS];
} huffman;

typedef struct state {
    const unsigned char *input;
    size_t length;
    size_t position;
    unsigned long bits;
    unsigned int bit_count;
    int truncated;
    unsigned char *window;
    unsigned long out;      /* bytes decoded so far */
    unsigned long flushed;  /* bytes given to the callback */
    oc_inflate_output output;
    void *user;
    int stopped;
    unsigned long adler_a;
    unsigned long adler_b;
} state;

static int need(state *s, unsigned int count)
{
    while (s->bit_count < count) {
        if (s->position >= s->length) {
            s->truncated = 1;
            return 0;
        }
        s->bits |= (unsigned long)s->input[s->position++] << s->bit_count;
        s->bit_count += 8U;
    }
    return 1;
}

/* count (at most 16) bits, least significant first; -1 at the end of input. */
static long take(state *s, unsigned int count)
{
    unsigned long value;
    if (count == 0U) return 0L;
    if (!need(s, count)) return -1L;
    value = s->bits & ((1UL << count) - 1UL);
    s->bits >>= count;
    s->bit_count -= count;
    return (long)value;
}

/* Gives the bytes decoded since the last flush to the callback. */
static int flush(state *s)
{
    while (s->flushed < s->out && !s->stopped) {
        size_t start;
        size_t piece;
        start = (size_t)(s->flushed % OC_INFLATE_WINDOW);
        piece = (size_t)(s->out - s->flushed);
        if (piece > OC_INFLATE_WINDOW - start) piece = OC_INFLATE_WINDOW - start;
        {
            size_t i;
            for (i = 0U; i < piece; i++) {
                s->adler_a = (s->adler_a + s->window[start + i]) % 65521UL;
                s->adler_b = (s->adler_b + s->adler_a) % 65521UL;
            }
        }
        if (!s->output(s->user, s->window + start, piece)) s->stopped = 1;
        s->flushed += piece;
    }
    return !s->stopped;
}

static int put(state *s, unsigned char byte)
{
    s->window[s->out % OC_INFLATE_WINDOW] = byte;
    s->out++;
    /* The window must not overwrite bytes the callback has not seen. */
    if (s->out - s->flushed >= OC_INFLATE_WINDOW / 2U) return flush(s);
    return 1;
}

static int decode(state *s, const huffman *h)
{
    int code;
    int first;
    int index;
    unsigned int length;
    code = 0;
    first = 0;
    index = 0;
    for (length = 1U; length <= MAX_BITS; length++) {
        long bit;
        int count;
        bit = take(s, 1U);
        if (bit < 0L) return -1;
        code |= (int)bit;
        count = h->count[length];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -2;
}

/* Builds the decoder for n code lengths; 0 when they do not form a code
 * (an incomplete code is allowed, as for a single distance code). */
static int build(huffman *h, const short *lengths, int n)
{
    short offsets[MAX_BITS + 1];
    int symbol;
    int length;
    int left;
    for (length = 0; length <= MAX_BITS; length++) h->count[length] = 0;
    for (symbol = 0; symbol < n; symbol++) h->count[lengths[symbol]]++;
    if (h->count[0] == n) return 1;
    left = 1;
    for (length = 1; length <= MAX_BITS; length++) {
        left <<= 1;
        left -= h->count[length];
        if (left < 0) return 0;
    }
    offsets[1] = 0;
    for (length = 1; length < MAX_BITS; length++)
        offsets[length + 1] = (short)(offsets[length] + h->count[length]);
    for (symbol = 0; symbol < n; symbol++)
        if (lengths[symbol] != 0) h->symbol[offsets[lengths[symbol]]++] = (short)symbol;
    return 1;
}

static const short length_base[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const short length_extra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const unsigned short distance_base[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const short distance_extra[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

static oc_inflate_result codes(state *s, const huffman *literals, const huffman *distances)
{
    for (;;) {
        int symbol;
        symbol = decode(s, literals);
        if (symbol < 0) return s->truncated ? OC_INFLATE_TRUNCATED : OC_INFLATE_INVALID;
        if (symbol < 256) {
            if (!put(s, (unsigned char)symbol)) return OC_INFLATE_STOPPED;
        } else if (symbol == 256) {
            return OC_INFLATE_OK;
        } else {
            long extra;
            unsigned long length;
            unsigned long distance;
            symbol -= 257;
            if (symbol >= 29) return OC_INFLATE_INVALID;
            extra = take(s, (unsigned int)length_extra[symbol]);
            if (extra < 0L) return OC_INFLATE_TRUNCATED;
            length = (unsigned long)length_base[symbol] + (unsigned long)extra;
            symbol = decode(s, distances);
            if (symbol < 0) return s->truncated ? OC_INFLATE_TRUNCATED : OC_INFLATE_INVALID;
            if (symbol >= 30) return OC_INFLATE_INVALID;
            extra = take(s, (unsigned int)distance_extra[symbol]);
            if (extra < 0L) return OC_INFLATE_TRUNCATED;
            distance = (unsigned long)distance_base[symbol] + (unsigned long)extra;
            if (distance > s->out || distance > OC_INFLATE_WINDOW) return OC_INFLATE_INVALID;
            while (length-- != 0UL) {
                if (!put(s, s->window[(s->out - distance) % OC_INFLATE_WINDOW]))
                    return OC_INFLATE_STOPPED;
            }
        }
    }
}

static oc_inflate_result stored(state *s)
{
    unsigned int length;
    unsigned int complement;
    s->bits = 0UL;
    s->bit_count = 0U;
    if (s->position + 4U > s->length) return OC_INFLATE_TRUNCATED;
    length = (unsigned int)s->input[s->position] | ((unsigned int)s->input[s->position + 1U] << 8);
    complement = (unsigned int)s->input[s->position + 2U] |
        ((unsigned int)s->input[s->position + 3U] << 8);
    s->position += 4U;
    if (length != (~complement & 0xFFFFU)) return OC_INFLATE_INVALID;
    if (s->position + length > s->length) return OC_INFLATE_TRUNCATED;
    while (length-- != 0U)
        if (!put(s, s->input[s->position++])) return OC_INFLATE_STOPPED;
    return OC_INFLATE_OK;
}

static oc_inflate_result fixed(state *s)
{
    static huffman literals;
    static huffman distances;
    static int built;
    if (!built) {
        short lengths[MAX_LITERALS];
        int symbol;
        for (symbol = 0; symbol < 144; symbol++) lengths[symbol] = 8;
        for (; symbol < 256; symbol++) lengths[symbol] = 9;
        for (; symbol < 280; symbol++) lengths[symbol] = 7;
        for (; symbol < MAX_LITERALS; symbol++) lengths[symbol] = 8;
        (void)build(&literals, lengths, MAX_LITERALS);
        for (symbol = 0; symbol < 30; symbol++) lengths[symbol] = 5;
        (void)build(&distances, lengths, 30);
        built = 1;
    }
    return codes(s, &literals, &distances);
}

static oc_inflate_result dynamic(state *s)
{
    static const short order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    short lengths[MAX_LITERALS + MAX_DISTANCES];
    huffman literals;
    huffman distances;
    long nlen;
    long ndist;
    long ncode;
    int index;
    nlen = take(s, 5U);
    ndist = take(s, 5U);
    ncode = take(s, 4U);
    if (nlen < 0L || ndist < 0L || ncode < 0L) return OC_INFLATE_TRUNCATED;
    nlen += 257L;
    ndist += 1L;
    ncode += 4L;
    if (nlen > 286L || ndist > 30L) return OC_INFLATE_INVALID;
    for (index = 0; index < 19; index++) lengths[index] = 0;
    for (index = 0; index < (int)ncode; index++) {
        long value;
        value = take(s, 3U);
        if (value < 0L) return OC_INFLATE_TRUNCATED;
        lengths[order[index]] = (short)value;
    }
    if (!build(&literals, lengths, 19)) return OC_INFLATE_INVALID;
    index = 0;
    while (index < (int)(nlen + ndist)) {
        int symbol;
        long repeat;
        short value;
        symbol = decode(s, &literals);
        if (symbol < 0) return s->truncated ? OC_INFLATE_TRUNCATED : OC_INFLATE_INVALID;
        if (symbol < 16) {
            lengths[index++] = (short)symbol;
            continue;
        }
        value = 0;
        if (symbol == 16) {
            if (index == 0) return OC_INFLATE_INVALID;
            value = lengths[index - 1];
            repeat = take(s, 2U);
            if (repeat < 0L) return OC_INFLATE_TRUNCATED;
            repeat += 3L;
        } else if (symbol == 17) {
            repeat = take(s, 3U);
            if (repeat < 0L) return OC_INFLATE_TRUNCATED;
            repeat += 3L;
        } else {
            repeat = take(s, 7U);
            if (repeat < 0L) return OC_INFLATE_TRUNCATED;
            repeat += 11L;
        }
        if (index + repeat > nlen + ndist) return OC_INFLATE_INVALID;
        while (repeat-- != 0L) lengths[index++] = value;
    }
    if (lengths[256] == 0) return OC_INFLATE_INVALID;
    if (!build(&literals, lengths, (int)nlen) ||
        !build(&distances, lengths + nlen, (int)ndist))
        return OC_INFLATE_INVALID;
    return codes(s, &literals, &distances);
}

oc_inflate_result oc_inflate_zlib(const unsigned char *input, size_t length,
    unsigned char *window, oc_inflate_output output, void *user, size_t *consumed)
{
    state s;
    long last;
    oc_inflate_result result;
    if (consumed != NULL) *consumed = 0U;
    if (input == NULL || window == NULL || output == NULL) return OC_INFLATE_INVALID;
    if (length < 2U) return OC_INFLATE_TRUNCATED;
    /* CMF/FLG: deflate, a window up to 32 KiB, the check, no dictionary. */
    if ((input[0] & 0x0FU) != 8U || (input[0] >> 4) > 7U ||
        (((unsigned int)input[0] << 8) | input[1]) % 31U != 0U || (input[1] & 0x20U) != 0U)
        return OC_INFLATE_INVALID;
    memset(&s, 0, sizeof(s));
    s.input = input;
    s.length = length;
    s.position = 2U;
    s.window = window;
    s.output = output;
    s.user = user;
    s.adler_a = 1UL;
    do {
        long type;
        last = take(&s, 1U);
        type = take(&s, 2U);
        if (last < 0L || type < 0L) return OC_INFLATE_TRUNCATED;
        if (type == 0L) result = stored(&s);
        else if (type == 1L) result = fixed(&s);
        else if (type == 2L) result = dynamic(&s);
        else result = OC_INFLATE_INVALID;
        if (result != OC_INFLATE_OK) return result;
    } while (last == 0L);
    if (!flush(&s)) return OC_INFLATE_STOPPED;
    /* The Adler-32 of the decoded bytes, big-endian after the last block. */
    s.bits = 0UL;
    s.bit_count = 0U;
    if (s.position + 4U > s.length) return OC_INFLATE_TRUNCATED;
    if ((((unsigned long)input[s.position] << 24) | ((unsigned long)input[s.position + 1U] << 16) |
            ((unsigned long)input[s.position + 2U] << 8) | (unsigned long)input[s.position + 3U]) !=
        ((s.adler_b << 16) | s.adler_a))
        return OC_INFLATE_INVALID;
    if (consumed != NULL) *consumed = s.position + 4U;
    return OC_INFLATE_OK;
}
