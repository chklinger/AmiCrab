#include <string.h>

#include "openclaw/oc_png.h"

#define OC_PNG_MIN_MATCH 3U
#define OC_PNG_MAX_MATCH 258U
/* A match needs MAX_MATCH bytes ahead plus the hash bytes of the next one. */
#define OC_PNG_LOOKAHEAD (OC_PNG_MAX_MATCH + OC_PNG_MIN_MATCH + 1U)
#define OC_PNG_MAX_DISTANCE (OC_PNG_WINDOW - OC_PNG_LOOKAHEAD)
#define OC_PNG_CHAIN 4U
#define OC_PNG_NICE 96U
/* Longer matches skip hashing their inner positions (zlib's max_insert). */
#define OC_PNG_MAX_INSERT 8U
#define OC_PNG_HASH_MASK ((1U << OC_PNG_HASH_BITS) - 1U)

static const unsigned short oc_png_length_base[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const unsigned char oc_png_length_extra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};
static const unsigned short oc_png_distance_base[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
};
static const unsigned char oc_png_distance_extra[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};

static unsigned long oc_png_crc_table[256];
static int oc_png_crc_ready = 0;

static void oc_png_codes_init(void);

static void oc_png_crc_init(void)
{
    unsigned long n;
    unsigned int k;
    if (oc_png_crc_ready) return;
    oc_png_codes_init();
    for (n = 0UL; n < 256UL; n++) {
        unsigned long c;
        c = n;
        for (k = 0U; k < 8U; k++) c = (c & 1UL) ? 0xedb88320UL ^ (c >> 1) : c >> 1;
        oc_png_crc_table[n] = c;
    }
    oc_png_crc_ready = 1;
}

static unsigned long oc_png_crc(unsigned long crc, const unsigned char *data, size_t length)
{
    size_t i;
    for (i = 0U; i < length; i++)
        crc = oc_png_crc_table[(crc ^ data[i]) & 255UL] ^ (crc >> 8);
    return crc;
}

static void oc_png_put32(unsigned char *out, unsigned long value)
{
    out[0] = (unsigned char)((value >> 24) & 255UL);
    out[1] = (unsigned char)((value >> 16) & 255UL);
    out[2] = (unsigned char)((value >> 8) & 255UL);
    out[3] = (unsigned char)(value & 255UL);
}

static int oc_png_chunk(oc_png_encoder *encoder, const char *type, const unsigned char *data, size_t length)
{
    unsigned char header[8];
    unsigned char trailer[4];
    unsigned long crc;
    if (encoder->failed) return 0;
    oc_png_put32(header, (unsigned long)length);
    memcpy(header + 4, type, 4U);
    crc = oc_png_crc(0xffffffffUL, header + 4, 4U);
    crc = oc_png_crc(crc, data, length) ^ 0xffffffffUL;
    oc_png_put32(trailer, crc);
    if (!encoder->sink(encoder->sink_user, header, 8U) ||
        (length != 0U && !encoder->sink(encoder->sink_user, data, length)) ||
        !encoder->sink(encoder->sink_user, trailer, 4U)) {
        encoder->failed = 1;
        return 0;
    }
    return 1;
}

static void oc_png_flush_idat(oc_png_encoder *encoder)
{
    if (encoder->out_length == 0U) return;
    encoder->compressed_bytes += (unsigned long)encoder->out_length;
    (void)oc_png_chunk(encoder, "IDAT", encoder->out, encoder->out_length);
    encoder->out_length = 0U;
}

static void oc_png_byte(oc_png_encoder *encoder, unsigned int value)
{
    encoder->out[encoder->out_length++] = (unsigned char)value;
    if (encoder->out_length == sizeof(encoder->out)) oc_png_flush_idat(encoder);
}

/* Deflate bit order: least significant bit first. */
static void oc_png_bits(oc_png_encoder *encoder, unsigned long value, unsigned int count)
{
    encoder->bit_buffer |= value << encoder->bit_count;
    encoder->bit_count += count;
    while (encoder->bit_count >= 8U) {
        oc_png_byte(encoder, (unsigned int)(encoder->bit_buffer & 255UL));
        encoder->bit_buffer >>= 8;
        encoder->bit_count -= 8U;
    }
}

static unsigned int oc_png_reverse(unsigned int code, unsigned int length)
{
    unsigned int reversed;
    unsigned int i;
    reversed = 0U;
    for (i = 0U; i < length; i++) {
        reversed = (reversed << 1) | (code & 1U);
        code >>= 1;
    }
    return reversed;
}

/* Fixed literal/length codes (RFC 1951 3.2.6), bit-reversed once because
 * Huffman codes are sent most significant bit first. */
static unsigned short oc_png_symbol_code[288];
static unsigned char oc_png_symbol_bits[288];
static unsigned char oc_png_distance_code[30];

static void oc_png_codes_init(void)
{
    unsigned int symbol;
    for (symbol = 0U; symbol < 288U; symbol++) {
        unsigned int code;
        unsigned int length;
        if (symbol <= 143U) { code = 0x30U + symbol; length = 8U; }
        else if (symbol <= 255U) { code = 0x190U + (symbol - 144U); length = 9U; }
        else if (symbol <= 279U) { code = symbol - 256U; length = 7U; }
        else { code = 0xc0U + (symbol - 280U); length = 8U; }
        oc_png_symbol_code[symbol] = (unsigned short)oc_png_reverse(code, length);
        oc_png_symbol_bits[symbol] = (unsigned char)length;
    }
    for (symbol = 0U; symbol < 30U; symbol++)
        oc_png_distance_code[symbol] = (unsigned char)oc_png_reverse(symbol, 5U);
}

static void oc_png_symbol(oc_png_encoder *encoder, unsigned int symbol)
{
    oc_png_bits(encoder, oc_png_symbol_code[symbol], oc_png_symbol_bits[symbol]);
}

static void oc_png_match(oc_png_encoder *encoder, unsigned int length, unsigned int distance)
{
    unsigned int code;
    code = 28U;
    while (oc_png_length_base[code] > length) code--;
    oc_png_symbol(encoder, 257U + code);
    if (oc_png_length_extra[code] != 0U)
        oc_png_bits(encoder, (unsigned long)(length - oc_png_length_base[code]), oc_png_length_extra[code]);
    code = 29U;
    while (oc_png_distance_base[code] > distance) code--;
    oc_png_bits(encoder, oc_png_distance_code[code], 5U);
    if (oc_png_distance_extra[code] != 0U)
        oc_png_bits(encoder, (unsigned long)(distance - oc_png_distance_base[code]), oc_png_distance_extra[code]);
}

static unsigned int oc_png_hash(const unsigned char *data)
{
    return ((unsigned int)data[0] << 8 ^ (unsigned int)data[1] << 4 ^ (unsigned int)data[2]) & OC_PNG_HASH_MASK;
}

static void oc_png_insert(oc_png_encoder *encoder, size_t position)
{
    unsigned int hash;
    hash = oc_png_hash(encoder->window + position);
    encoder->prev[position & (OC_PNG_WINDOW - 1U)] = encoder->head[hash];
    encoder->head[hash] = (unsigned short)position;
}

/* Moves the upper half of the window down; table entries follow. */
static void oc_png_slide(oc_png_encoder *encoder)
{
    unsigned int i;
    memmove(encoder->window, encoder->window + OC_PNG_WINDOW, OC_PNG_WINDOW);
    encoder->window_end -= OC_PNG_WINDOW;
    encoder->position -= OC_PNG_WINDOW;
    for (i = 0U; i < (1U << OC_PNG_HASH_BITS); i++)
        encoder->head[i] = (unsigned short)(encoder->head[i] >= OC_PNG_WINDOW ? encoder->head[i] - OC_PNG_WINDOW : 0U);
    for (i = 0U; i < OC_PNG_WINDOW; i++)
        encoder->prev[i] = (unsigned short)(encoder->prev[i] >= OC_PNG_WINDOW ? encoder->prev[i] - OC_PNG_WINDOW : 0U);
}

/* Encodes window bytes until `keep` bytes remain unencoded. */
static void oc_png_compress(oc_png_encoder *encoder, size_t keep)
{
    unsigned char *window;
    window = encoder->window;
    while (encoder->window_end - encoder->position > keep) {
        size_t position;
        size_t available;
        unsigned int best_length;
        unsigned int best_distance;
        position = encoder->position;
        available = encoder->window_end - position;
        best_length = 0U;
        best_distance = 0U;
        /* Screen areas without hashing: a run of the previous byte
         * (distance 1) or bytes equal to the row above (distance of one
         * row plus its filter byte); the longer one wins. */
        if (available >= OC_PNG_MIN_MATCH) {
            unsigned int run;
            unsigned int above;
            size_t limit;
            size_t row;
            limit = available < OC_PNG_MAX_MATCH ? available : OC_PNG_MAX_MATCH;
            run = 0U;
            above = 0U;
            if (position > 0U)
                while (run < limit && window[position + run] == window[position - 1U]) run++;
            row = encoder->row_bytes + 1U;
            if (position >= row && row <= OC_PNG_MAX_DISTANCE)
                while (above < limit && window[position + above] == window[position - row + above]) above++;
            if (run >= OC_PNG_MIN_MATCH || above >= OC_PNG_MIN_MATCH) {
                unsigned int length;
                length = run >= above ? run : above;
                oc_png_match(encoder, length, run >= above ? 1U : (unsigned int)row);
                encoder->position = position + length;
                if (encoder->window_end - encoder->position >= OC_PNG_MIN_MATCH)
                    oc_png_insert(encoder, encoder->position - 1U);
                continue;
            }
        }
        if (available >= OC_PNG_MIN_MATCH) {
            unsigned int chain;
            size_t candidate;
            size_t limit;
            limit = available < OC_PNG_MAX_MATCH ? available : OC_PNG_MAX_MATCH;
            candidate = encoder->head[oc_png_hash(window + position)];
            for (chain = 0U; chain < OC_PNG_CHAIN; chain++) {
                size_t distance;
                if (candidate >= position) break;
                distance = position - candidate;
                if (distance > OC_PNG_MAX_DISTANCE) break;
                if (window[candidate + best_length] == window[position + best_length] &&
                    window[candidate] == window[position]) {
                    unsigned int length;
                    length = 0U;
                    while (length < limit && window[candidate + length] == window[position + length]) length++;
                    if (length > best_length) {
                        best_length = length;
                        best_distance = (unsigned int)distance;
                        if (length >= OC_PNG_NICE || length == limit) break;
                    }
                }
                {
                    size_t next;
                    next = encoder->prev[candidate & (OC_PNG_WINDOW - 1U)];
                    if (next >= candidate) break;
                    candidate = next;
                }
            }
            oc_png_insert(encoder, position);
        }
        if (best_length >= OC_PNG_MIN_MATCH) {
            size_t i;
            oc_png_match(encoder, best_length, best_distance);
            if (best_length <= OC_PNG_MAX_INSERT) {
                for (i = 1U; i < best_length; i++)
                    if (encoder->window_end - (position + i) >= OC_PNG_MIN_MATCH) oc_png_insert(encoder, position + i);
            }
            encoder->position = position + best_length;
        } else {
            oc_png_symbol(encoder, window[position]);
            encoder->position = position + 1U;
        }
    }
}

/* Copies bytes into the window (sliding when full) and updates Adler-32. */
static void oc_png_store(oc_png_encoder *encoder, const unsigned char *data, size_t length, int compress);

static void oc_png_feed(oc_png_encoder *encoder, const unsigned char *data, size_t length)
{
    oc_png_store(encoder, data, length, 1);
    oc_png_compress(encoder, OC_PNG_LOOKAHEAD);
}

static void oc_png_store(oc_png_encoder *encoder, const unsigned char *data, size_t length, int compress)
{
    size_t i;
    size_t done;
    /* Two divisions per 5552 bytes instead of per byte (zlib's NMAX): the
     * sums cannot overflow 32 bits within one block. */
    done = 0U;
    while (done < length) {
        size_t block;
        unsigned long a;
        unsigned long b;
        block = length - done < 5552U ? length - done : 5552U;
        a = encoder->adler_a;
        b = encoder->adler_b;
        for (i = 0U; i < block; i++) {
            a += data[done + i];
            b += a;
        }
        encoder->adler_a = a % 65521UL;
        encoder->adler_b = b % 65521UL;
        done += block;
    }
    encoder->raw_bytes += (unsigned long)length;
    while (length > 0U) {
        size_t room;
        size_t take;
        if (encoder->window_end == sizeof(encoder->window)) {
            /* Bytes stored without compressing are already encoded by the
             * caller; the slide keeps the newest half either way. */
            if (compress) oc_png_compress(encoder, OC_PNG_LOOKAHEAD);
            oc_png_slide(encoder);
        }
        room = sizeof(encoder->window) - encoder->window_end;
        take = length < room ? length : room;
        memcpy(encoder->window + encoder->window_end, data, take);
        encoder->window_end += take;
        data += take;
        length -= take;
    }
}

size_t oc_png_row_bytes(unsigned long width, unsigned int bit_depth, unsigned int color_type)
{
    unsigned long bits;
    bits = width * (unsigned long)bit_depth * (color_type == 2U ? 3UL : 1UL);
    return (size_t)((bits + 7UL) / 8UL);
}

oc_png_result oc_png_begin(
    oc_png_encoder *encoder,
    unsigned long width,
    unsigned long height,
    unsigned int bit_depth,
    unsigned int color_type,
    const unsigned char *palette,
    unsigned int palette_entries,
    oc_png_sink sink,
    void *sink_user)
{
    static const unsigned char signature[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    unsigned char ihdr[13];
    if (encoder == NULL || sink == NULL || width == 0UL || height == 0UL ||
        width > 16384UL || height > 16384UL) return OC_PNG_INVALID;
    if (color_type == 3U) {
        if ((bit_depth != 1U && bit_depth != 2U && bit_depth != 4U && bit_depth != 8U) ||
            palette == NULL || palette_entries == 0U || palette_entries > 256U ||
            palette_entries > (1U << bit_depth)) return OC_PNG_INVALID;
    } else if (color_type != 2U || bit_depth != 8U) return OC_PNG_INVALID;
    oc_png_crc_init();
    memset(encoder->head, 0, sizeof(encoder->head));
    memset(encoder->prev, 0, sizeof(encoder->prev));
    encoder->sink = sink;
    encoder->sink_user = sink_user;
    encoder->width = width;
    encoder->height = height;
    encoder->rows_written = 0UL;
    encoder->row_bytes = oc_png_row_bytes(width, bit_depth, color_type);
    encoder->adler_a = 1UL;
    encoder->adler_b = 0UL;
    encoder->bit_buffer = 0UL;
    encoder->bit_count = 0U;
    encoder->out_length = 0U;
    encoder->window_end = 0U;
    encoder->position = 0U;
    encoder->raw_bytes = 0UL;
    encoder->compressed_bytes = 0UL;
    encoder->repeated_rows = 0UL;
    encoder->failed = 0;
    encoder->finished = 0;
    if (!sink(sink_user, signature, sizeof(signature))) return OC_PNG_SINK_FAILED;
    oc_png_put32(ihdr, width);
    oc_png_put32(ihdr + 4, height);
    ihdr[8] = (unsigned char)bit_depth;
    ihdr[9] = (unsigned char)color_type;
    ihdr[10] = 0U;
    ihdr[11] = 0U;
    ihdr[12] = 0U;
    if (!oc_png_chunk(encoder, "IHDR", ihdr, sizeof(ihdr))) return OC_PNG_SINK_FAILED;
    if (color_type == 3U && !oc_png_chunk(encoder, "PLTE", palette, (size_t)palette_entries * 3U))
        return OC_PNG_SINK_FAILED;
    /* zlib header (deflate, 32 KiB window, no dictionary), then one final
     * block with fixed Huffman codes. */
    oc_png_byte(encoder, 0x78U);
    oc_png_byte(encoder, 0x01U);
    oc_png_bits(encoder, 1UL, 1U);
    oc_png_bits(encoder, 1UL, 2U);
    return encoder->failed ? OC_PNG_SINK_FAILED : OC_PNG_OK;
}

oc_png_result oc_png_row(oc_png_encoder *encoder, const unsigned char *row)
{
    static const unsigned char filter_none = 0U;
    if (encoder == NULL || row == NULL) return OC_PNG_INVALID;
    if (encoder->finished || encoder->rows_written >= encoder->height) return OC_PNG_STATE;
    /* Screens repeat whole rows (backgrounds, window interiors). Filter
     * byte and row equal the previous ones: one match at distance
     * row_bytes + 1, without any search. */
    if (encoder->rows_written > 0UL && encoder->row_bytes >= 2U &&
        encoder->row_bytes + 1U <= OC_PNG_MAX_DISTANCE &&
        encoder->window_end >= encoder->row_bytes &&
        memcmp(row, encoder->window + encoder->window_end - encoder->row_bytes, encoder->row_bytes) == 0) {
        size_t remaining;
        unsigned int distance;
        oc_png_compress(encoder, 0U);
        distance = (unsigned int)encoder->row_bytes + 1U;
        remaining = encoder->row_bytes + 1U;
        while (remaining > 0U) {
            size_t length;
            length = remaining > OC_PNG_MAX_MATCH ? OC_PNG_MAX_MATCH : remaining;
            /* Never leave a tail shorter than a match. */
            if (remaining > OC_PNG_MAX_MATCH && remaining - length < OC_PNG_MIN_MATCH)
                length = remaining - OC_PNG_MIN_MATCH;
            oc_png_match(encoder, (unsigned int)length, distance);
            remaining -= length;
        }
        oc_png_store(encoder, &filter_none, 1U, 0);
        oc_png_store(encoder, row, encoder->row_bytes, 0);
        encoder->position = encoder->window_end;
        encoder->repeated_rows++;
    } else {
        oc_png_feed(encoder, &filter_none, 1U);
        oc_png_feed(encoder, row, encoder->row_bytes);
    }
    encoder->rows_written++;
    return encoder->failed ? OC_PNG_SINK_FAILED : OC_PNG_OK;
}

oc_png_result oc_png_end(oc_png_encoder *encoder)
{
    unsigned char adler[4];
    if (encoder == NULL) return OC_PNG_INVALID;
    if (encoder->finished || encoder->rows_written != encoder->height) return OC_PNG_STATE;
    oc_png_compress(encoder, 0U);
    oc_png_symbol(encoder, 256U);
    if (encoder->bit_count > 0U) oc_png_bits(encoder, 0UL, 8U - encoder->bit_count);
    oc_png_put32(adler, (encoder->adler_b << 16) | encoder->adler_a);
    oc_png_byte(encoder, adler[0]);
    oc_png_byte(encoder, adler[1]);
    oc_png_byte(encoder, adler[2]);
    oc_png_byte(encoder, adler[3]);
    oc_png_flush_idat(encoder);
    (void)oc_png_chunk(encoder, "IEND", NULL, 0U);
    encoder->finished = 1;
    return encoder->failed ? OC_PNG_SINK_FAILED : OC_PNG_OK;
}

void oc_png_pack_row(const unsigned char *pens, unsigned long width, unsigned int bit_depth,
    unsigned char *packed)
{
    unsigned long x;
    unsigned int accumulator;
    unsigned int filled;
    unsigned int mask;
    if (bit_depth >= 8U) {
        memcpy(packed, pens, (size_t)width);
        return;
    }
    /* Shifts only: a division per pixel costs more than the encoding on a
     * 68020. */
    mask = (1U << bit_depth) - 1U;
    accumulator = 0U;
    filled = 0U;
    for (x = 0UL; x < width; x++) {
        accumulator = (accumulator << bit_depth) | (pens[x] & mask);
        filled += bit_depth;
        if (filled == 8U) {
            *packed++ = (unsigned char)accumulator;
            accumulator = 0U;
            filled = 0U;
        }
    }
    if (filled != 0U) *packed = (unsigned char)(accumulator << (8U - filled));
}
