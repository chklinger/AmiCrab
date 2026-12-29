#include "openclaw/oc_image_decode.h"
#include "openclaw/oc_inflate.h"

#include <string.h>

/* --- the preview sampler ------------------------------------------------ */

typedef struct sampler {
    unsigned long width;    /* the picture's */
    unsigned long height;
    unsigned long out_width;
    unsigned long out_height;
    unsigned char *preview;
    unsigned long next;     /* the next preview row */
} sampler;

static unsigned long scale(unsigned long value, unsigned long numerator, unsigned long denominator)
{
    if (value > 65535UL) value = 65535UL;
    if (numerator > 65535UL) numerator = 65535UL;
    return value * numerator / denominator;
}

void oc_image_preview_size(unsigned long width, unsigned long height,
    unsigned long max_width, unsigned long max_height,
    unsigned long *out_width, unsigned long *out_height)
{
    unsigned long w;
    unsigned long h;
    w = width;
    h = height;
    if (max_width != 0UL && w > max_width) {
        h = scale(h, max_width, w);
        w = max_width;
    }
    if (max_height != 0UL && h > max_height) {
        w = scale(w, max_height, h);
        h = max_height;
    }
    if (w == 0UL) w = 1UL;
    if (h == 0UL) h = 1UL;
    *out_width = w;
    *out_height = h;
}

/* The source row a preview row comes from. */
static unsigned long source_row(const sampler *s, unsigned long row)
{
    return row * s->height / s->out_height;
}

static unsigned long source_column(const sampler *s, unsigned long column)
{
    return column * s->width / s->out_width;
}

/* Picture row y as RGB: every preview row sampled from it is filled. */
static void sample_row(sampler *s, unsigned long y, const unsigned char *rgb)
{
    while (s->next < s->out_height && source_row(s, s->next) == y) {
        unsigned char *out;
        unsigned long x;
        out = s->preview + s->next * s->out_width * 3UL;
        for (x = 0UL; x < s->out_width; x++) {
            const unsigned char *p;
            p = rgb + source_column(s, x) * 3UL;
            out[x * 3UL] = p[0];
            out[x * 3UL + 1UL] = p[1];
            out[x * 3UL + 2UL] = p[2];
        }
        s->next++;
    }
}

static int sampler_done(const sampler *s)
{
    return s->next >= s->out_height;
}

static oc_image_result sampler_start(sampler *s, unsigned long width, unsigned long height,
    unsigned long max_width, unsigned long max_height, unsigned char *preview)
{
    if (width == 0UL || height == 0UL) return OC_IMAGE_INVALID;
    if (width > OC_IMAGE_MAX_SIDE || height > OC_IMAGE_MAX_SIDE ||
        width * height > OC_IMAGE_MAX_PIXELS)
        return OC_IMAGE_TOO_LARGE;
    s->width = width;
    s->height = height;
    oc_image_preview_size(width, height, max_width, max_height, &s->out_width, &s->out_height);
    s->preview = preview;
    s->next = 0UL;
    return OC_IMAGE_OK;
}

static void *env_alloc(const oc_image_env *env, size_t bytes)
{
    return env->alloc(env->user, bytes);
}

static void env_free(const oc_image_env *env, void *block, size_t bytes)
{
    if (block != NULL) env->release(env->user, block, bytes);
}

static int env_cancelled(const oc_image_env *env)
{
    return env->cancelled != NULL && env->cancelled(env->user);
}

oc_image_format oc_image_sniff(const unsigned char *data, size_t length)
{
    static const unsigned char png[8] = { 0x89U, 'P', 'N', 'G', 0x0dU, 0x0aU, 0x1aU, 0x0aU };
    if (data == NULL) return OC_IMAGE_NONE;
    if (length >= 8U && memcmp(data, png, 8U) == 0) return OC_IMAGE_PNG;
    if (length >= 3U && data[0] == 0xFFU && data[1] == 0xD8U && data[2] == 0xFFU) return OC_IMAGE_JPEG;
    return OC_IMAGE_NONE;
}

/* --- PNG ------------------------------------------------------------------- */

static unsigned long be32(const unsigned char *p)
{
    return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) |
        ((unsigned long)p[2] << 8) | (unsigned long)p[3];
}

typedef struct png_job {
    sampler sample;
    const oc_image_env *env;
    unsigned int color_type;
    unsigned int depth;
    unsigned int channels;
    size_t row_bytes;       /* without the filter byte */
    unsigned int pixel_bytes; /* for the filters, at least 1 */
    unsigned char *current; /* filter byte + row */
    unsigned char *previous;
    unsigned char *rgb;
    size_t filled;
    unsigned long y;
    unsigned char palette[256 * 3];
    unsigned char alpha[256];
    unsigned int palette_size;
    int bad;
    int cancel;
} png_job;

static unsigned char paeth(unsigned char a, unsigned char b, unsigned char c)
{
    int p;
    int pa;
    int pb;
    int pc;
    p = (int)a + (int)b - (int)c;
    pa = p > (int)a ? p - (int)a : (int)a - p;
    pb = p > (int)b ? p - (int)b : (int)b - p;
    pc = p > (int)c ? p - (int)c : (int)c - p;
    if (pa <= pb && pa <= pc) return a;
    return pb <= pc ? b : c;
}

/* Over white: a transparent pixel shows like the paper it lies on. */
static unsigned char over_white(unsigned int value, unsigned int alpha)
{
    return (unsigned char)((value * alpha + 255U * (255U - alpha) + 127U) / 255U);
}

/* Sample x of a row of bit depth below 8. */
static unsigned int low_sample(const unsigned char *row, unsigned long x, unsigned int depth)
{
    unsigned int per;
    unsigned int shift;
    per = 8U / depth;
    shift = 8U - depth * (unsigned int)(x % per + 1UL);
    return ((unsigned int)row[x / per] >> shift) & ((1U << depth) - 1U);
}

static void png_to_rgb(png_job *job, const unsigned char *row)
{
    unsigned long x;
    unsigned long width;
    unsigned char *out;
    unsigned int step;
    width = job->sample.width;
    out = job->rgb;
    step = job->depth == 16U ? 2U : 1U;
    for (x = 0UL; x < width; x++) {
        unsigned int r;
        unsigned int g;
        unsigned int b;
        unsigned int a;
        a = 255U;
        if (job->color_type == 3U) {
            unsigned int index;
            index = job->depth < 8U ? low_sample(row, x, job->depth) : row[x];
            if (index >= job->palette_size) index = 0U;
            r = job->palette[index * 3U];
            g = job->palette[index * 3U + 1U];
            b = job->palette[index * 3U + 2U];
            a = job->alpha[index];
        } else if (job->color_type == 0U || job->color_type == 4U) {
            unsigned int v;
            if (job->depth < 8U)
                v = low_sample(row, x, job->depth) * 255U / ((1U << job->depth) - 1U);
            else
                v = row[x * job->channels * step];
            if (job->color_type == 4U) a = row[(x * 2UL + 1UL) * step];
            r = g = b = v;
        } else {
            const unsigned char *p;
            p = row + x * job->channels * step;
            r = p[0];
            g = p[step];
            b = p[2U * step];
            if (job->color_type == 6U) a = p[3U * step];
        }
        if (a != 255U) {
            r = over_white(r, a);
            g = over_white(g, a);
            b = over_white(b, a);
        }
        out[x * 3UL] = (unsigned char)r;
        out[x * 3UL + 1UL] = (unsigned char)g;
        out[x * 3UL + 2UL] = (unsigned char)b;
    }
}

/* One whole scanline (filter byte and row) is in job->current. */
static int png_row(png_job *job)
{
    unsigned char *row;
    const unsigned char *up;
    size_t i;
    size_t n;
    unsigned int bpp;
    unsigned char *swap;
    row = job->current + 1;
    up = job->previous + 1;
    n = job->row_bytes;
    bpp = job->pixel_bytes;
    switch (job->current[0]) {
    case 0:
        break;
    case 1:
        for (i = bpp; i < n; i++) row[i] = (unsigned char)(row[i] + row[i - bpp]);
        break;
    case 2:
        for (i = 0U; i < n; i++) row[i] = (unsigned char)(row[i] + up[i]);
        break;
    case 3:
        for (i = 0U; i < n; i++)
            row[i] = (unsigned char)(row[i] + (((i >= bpp ? row[i - bpp] : 0U) + up[i]) >> 1));
        break;
    case 4:
        for (i = 0U; i < n; i++)
            row[i] = (unsigned char)(row[i] + paeth(i >= bpp ? row[i - bpp] : 0U, up[i],
                i >= bpp ? up[i - bpp] : 0U));
        break;
    default:
        job->bad = 1;
        return 0;
    }
    if (!sampler_done(&job->sample) && source_row(&job->sample, job->sample.next) == job->y) {
        png_to_rgb(job, row);
        sample_row(&job->sample, job->y, job->rgb);
    }
    swap = job->previous;
    job->previous = job->current;
    job->current = swap;
    job->y++;
    if ((job->y & 15UL) == 0UL && env_cancelled(job->env)) {
        job->cancel = 1;
        return 0;
    }
    /* The rest is decoded too, so the stream's check is always made. */
    if (job->y > job->sample.height) {
        job->bad = 1;
        return 0;
    }
    return 1;
}

static int png_output(void *user, const unsigned char *data, size_t length)
{
    png_job *job;
    job = (png_job *)user;
    while (length != 0U) {
        size_t want;
        size_t piece;
        want = job->row_bytes + 1U - job->filled;
        piece = length < want ? length : want;
        memcpy(job->current + job->filled, data, piece);
        job->filled += piece;
        data += piece;
        length -= piece;
        if (job->filled == job->row_bytes + 1U) {
            job->filled = 0U;
            if (!png_row(job)) return 0;
        }
    }
    return 1;
}

static oc_image_result decode_png(const unsigned char *data, size_t length,
    unsigned long max_width, unsigned long max_height, const oc_image_env *env,
    unsigned char *preview, unsigned long *width, unsigned long *height,
    unsigned long *sw, unsigned long *sh)
{
    png_job job;
    size_t at;
    size_t idat;
    size_t row_bytes;
    unsigned char *compressed;
    unsigned char *window;
    unsigned long bits;
    unsigned int i;
    int have_header;
    oc_image_result result;
    oc_inflate_result inflated;
    memset(&job, 0, sizeof(job));
    job.env = env;
    for (i = 0U; i < 256U; i++) job.alpha[i] = 255U;
    have_header = 0;
    idat = 0U;
    /* First pass: header, palette, transparency, and the IDAT size. */
    for (at = 8U; at + 12U <= length;) {
        unsigned long size;
        const unsigned char *type;
        const unsigned char *body;
        size = be32(data + at);
        type = data + at + 4U;
        if (size > length - at - 12U) return OC_IMAGE_INVALID;
        body = data + at + 8U;
        if (memcmp(type, "IHDR", 4U) == 0) {
            if (size != 13UL || have_header) return OC_IMAGE_INVALID;
            *width = be32(body);
            *height = be32(body + 4U);
            job.depth = body[8];
            job.color_type = body[9];
            if (body[10] != 0U || body[11] != 0U) return OC_IMAGE_INVALID;
            if (body[12] != 0U) return OC_IMAGE_UNSUPPORTED;
            have_header = 1;
        } else if (memcmp(type, "PLTE", 4U) == 0) {
            if (size % 3UL != 0UL || size > 768UL) return OC_IMAGE_INVALID;
            memcpy(job.palette, body, (size_t)size);
            job.palette_size = (unsigned int)(size / 3UL);
        } else if (memcmp(type, "tRNS", 4U) == 0 && size <= 256UL) {
            memcpy(job.alpha, body, (size_t)size);
        } else if (memcmp(type, "IDAT", 4U) == 0) {
            idat += (size_t)size;
        } else if (memcmp(type, "IEND", 4U) == 0) {
            break;
        }
        at += 12U + (size_t)size;
    }
    if (!have_header || idat == 0U) return OC_IMAGE_INVALID;
    switch (job.color_type) {
    case 0: job.channels = 1U; break;
    case 2: job.channels = 3U; break;
    case 3: job.channels = 1U; break;
    case 4: job.channels = 2U; break;
    case 6: job.channels = 4U; break;
    default: return OC_IMAGE_INVALID;
    }
    if (!(job.depth == 1U || job.depth == 2U || job.depth == 4U || job.depth == 8U ||
            job.depth == 16U) ||
        (job.color_type == 3U && job.depth == 16U) ||
        ((job.color_type == 2U || job.color_type == 4U || job.color_type == 6U) && job.depth < 8U))
        return OC_IMAGE_INVALID;
    if (job.color_type == 3U && job.palette_size == 0U) return OC_IMAGE_INVALID;
    result = sampler_start(&job.sample, *width, *height, max_width, max_height, preview);
    if (result != OC_IMAGE_OK) return result;
    bits = *width * (unsigned long)job.channels * job.depth;
    row_bytes = (size_t)((bits + 7UL) / 8UL);
    job.row_bytes = row_bytes;
    job.pixel_bytes = (unsigned int)((job.channels * job.depth + 7U) / 8U);
    compressed = (unsigned char *)env_alloc(env, idat);
    window = (unsigned char *)env_alloc(env, OC_INFLATE_WINDOW);
    job.current = (unsigned char *)env_alloc(env, row_bytes + 1U);
    job.previous = (unsigned char *)env_alloc(env, row_bytes + 1U);
    job.rgb = (unsigned char *)env_alloc(env, (size_t)(*width * 3UL));
    result = OC_IMAGE_NO_MEMORY;
    if (compressed != NULL && window != NULL && job.current != NULL && job.previous != NULL &&
        job.rgb != NULL) {
        size_t used;
        memset(job.previous, 0, row_bytes + 1U);
        used = 0U;
        for (at = 8U; at + 12U <= length;) {
            unsigned long size;
            size = be32(data + at);
            if (memcmp(data + at + 4U, "IDAT", 4U) == 0) {
                memcpy(compressed + used, data + at + 8U, (size_t)size);
                used += (size_t)size;
            } else if (memcmp(data + at + 4U, "IEND", 4U) == 0) {
                break;
            }
            at += 12U + (size_t)size;
        }
        inflated = oc_inflate_zlib(compressed, idat, window, png_output, &job, NULL);
        if (job.cancel) result = OC_IMAGE_CANCELLED;
        else if (job.bad) result = OC_IMAGE_INVALID;
        else if (sampler_done(&job.sample) && inflated == OC_INFLATE_OK &&
                 job.y == job.sample.height && job.filled == 0U)
            result = OC_IMAGE_OK;
        else result = OC_IMAGE_INVALID;
    }
    env_free(env, job.rgb, job.rgb != NULL ? (size_t)(*width * 3UL) : 0U);
    env_free(env, job.previous, row_bytes + 1U);
    env_free(env, job.current, row_bytes + 1U);
    env_free(env, window, OC_INFLATE_WINDOW);
    env_free(env, compressed, idat);
    if (result == OC_IMAGE_OK) {
        *sw = job.sample.width;
        *sh = job.sample.height;
        *width = job.sample.out_width;
        *height = job.sample.out_height;
    }
    return result;
}



/* --- JPEG ---------------------------------------------------------------- */

typedef struct jpeg_huffman {
    unsigned char count[17];
    unsigned char symbol[256];
    int present;
} jpeg_huffman;

typedef struct jpeg_component {
    unsigned int id;
    unsigned int h;
    unsigned int v;
    unsigned int quant;
    unsigned int dc_table;
    unsigned int ac_table;
    int dc;
    short *blocks;          /* one MCU row of coefficient blocks */
    unsigned long blocks_across;
} jpeg_component;

typedef struct jpeg_job {
    const unsigned char *data;
    size_t length;
    size_t at;
    unsigned long bits;
    unsigned int bit_count;
    int marker_hit;
    const oc_image_env *env;
    unsigned short quant[4][64];
    jpeg_huffman dc[4];
    jpeg_huffman ac[4];
    jpeg_component components[3];
    unsigned int count;
    unsigned int hmax;
    unsigned int vmax;
    unsigned long width;
    unsigned long height;
    unsigned int restart;
    int transform;          /* Adobe: 0 RGB, 1 YCbCr, -1 unknown */
    sampler sample;
} jpeg_job;

static const unsigned char zigzag[64] = {
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63 };

/* cos((2x+1)u pi/16) * C(u) / 2, scaled by 4096 (C(0) = 1/sqrt 2). */
static const short idct_table[8][8] = {
    { 1448, 2009, 1892, 1703, 1448, 1138, 784, 400 },
    { 1448, 1703, 784, -400, -1448, -2009, -1892, -1138 },
    { 1448, 1138, -784, -2009, -1448, 400, 1892, 1703 },
    { 1448, 400, -1892, -1138, 1448, 1703, -784, -2009 },
    { 1448, -400, -1892, 1138, 1448, -1703, -784, 2009 },
    { 1448, -1138, -784, 2009, -1448, -400, 1892, -1703 },
    { 1448, -1703, 784, 400, -1448, 2009, -1892, 1138 },
    { 1448, -2009, 1892, -1703, 1448, -1138, 784, -400 } };

static unsigned int be16(const unsigned char *p)
{
    return ((unsigned int)p[0] << 8) | (unsigned int)p[1];
}

/* Entropy-coded bits; a marker ends them (it is left for the caller). */
static int jpeg_fill(jpeg_job *j)
{
    while (j->bit_count <= 24U) {
        unsigned int byte;
        if (j->marker_hit || j->at >= j->length) {
            byte = 0U;
            j->marker_hit = 1;
        } else {
            byte = j->data[j->at];
            if (byte == 0xFFU) {
                if (j->at + 1U < j->length && j->data[j->at + 1U] == 0x00U) {
                    j->at += 2U;
                } else {
                    j->marker_hit = 1;
                    byte = 0U;
                }
            } else {
                j->at++;
            }
        }
        j->bits |= (unsigned long)byte << (24U - j->bit_count);
        j->bit_count += 8U;
    }
    return 1;
}

static unsigned int jpeg_bits(jpeg_job *j, unsigned int count)
{
    unsigned int value;
    if (count == 0U) return 0U;
    (void)jpeg_fill(j);
    value = (unsigned int)(j->bits >> (32U - count));
    j->bits <<= count;
    j->bits &= 0xFFFFFFFFUL;
    j->bit_count -= count;
    return value;
}

static int jpeg_decode(jpeg_job *j, const jpeg_huffman *h)
{
    int code;
    int first;
    int index;
    unsigned int length;
    code = 0;
    first = 0;
    index = 0;
    for (length = 1U; length <= 16U; length++) {
        int count;
        code |= (int)jpeg_bits(j, 1U);
        count = h->count[length];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static int extend(unsigned int value, unsigned int bits)
{
    if (bits == 0U) return 0;
    if (value < (1U << (bits - 1U))) return (int)value - (int)(1U << bits) + 1;
    return (int)value;
}

static int jpeg_block(jpeg_job *j, jpeg_component *c, short *block)
{
    int symbol;
    unsigned int k;
    const unsigned short *q;
    q = j->quant[c->quant];
    memset(block, 0, 64U * sizeof(short));
    symbol = jpeg_decode(j, &j->dc[c->dc_table]);
    if (symbol < 0 || symbol > 11) return 0;
    c->dc += extend(jpeg_bits(j, (unsigned int)symbol), (unsigned int)symbol);
    {
        long value;
        value = (long)c->dc * (long)q[0];
        block[0] = (short)(value > 32767L ? 32767L : value < -32768L ? -32768L : value);
    }
    for (k = 1U; k < 64U;) {
        unsigned int run;
        unsigned int size;
        symbol = jpeg_decode(j, &j->ac[c->ac_table]);
        if (symbol < 0) return 0;
        run = (unsigned int)symbol >> 4;
        size = (unsigned int)symbol & 15U;
        if (size == 0U) {
            if (run == 15U) {
                k += 16U;
                continue;
            }
            break;
        }
        k += run;
        if (k > 63U || size > 10U) return 0;
        {
            long value;
            value = (long)extend(jpeg_bits(j, size), size) * (long)q[zigzag[k]];
            block[zigzag[k]] = (short)(value > 32767L ? 32767L : value < -32768L ? -32768L : value);
        }
        k++;
    }
    return 1;
}

/* One pixel (x, y) of a dequantized block: the 2D inverse DCT at a point. */
static int idct_point(const short *block, unsigned int x, unsigned int y)
{
    long sum;
    unsigned int v;
    sum = 0L;
    for (v = 0U; v < 8U; v++) {
        long row;
        unsigned int u;
        const short *f;
        f = block + v * 8U;
        row = 0L;
        for (u = 0U; u < 8U; u++)
            if (f[u] != 0) row += (long)f[u] * idct_table[x][u];
        sum += (row >> 6) * idct_table[y][v];
    }
    /* Both factors scaled by 4096: 2^24 in all, 2^6 taken above. */
    sum = (sum + (1L << 17)) >> 18;
    sum += 128L;
    return sum < 0L ? 0 : sum > 255L ? 255 : (int)sum;
}

/* Component c's sample at picture pixel (x, y) of the MCU row starting
 * at picture row row0. */
static int jpeg_sample(const jpeg_job *j, const jpeg_component *c, unsigned long x,
    unsigned long y, unsigned long row0)
{
    unsigned long cx;
    unsigned long cy;
    const short *block;
    cx = x * c->h / j->hmax;
    cy = (y - row0) * c->v / j->vmax;
    block = c->blocks + ((cy / 8UL) * c->blocks_across + cx / 8UL) * 64UL;
    return idct_point(block, (unsigned int)(cx & 7UL), (unsigned int)(cy & 7UL));
}

static unsigned char clamp255(long value)
{
    return (unsigned char)(value < 0L ? 0L : value > 255L ? 255L : value);
}

/* The preview rows that lie in the decoded MCU row. */
static void jpeg_emit(jpeg_job *j, unsigned long row0, unsigned long rows)
{
    sampler *s;
    s = &j->sample;
    while (s->next < s->out_height) {
        unsigned long y;
        unsigned long tx;
        unsigned char *out;
        y = source_row(s, s->next);
        if (y >= row0 + rows) break;
        out = s->preview + s->next * s->out_width * 3UL;
        for (tx = 0UL; tx < s->out_width; tx++) {
            unsigned long x;
            x = source_column(s, tx);
            if (j->count == 1U) {
                unsigned char value;
                value = (unsigned char)jpeg_sample(j, &j->components[0], x, y, row0);
                out[tx * 3UL] = out[tx * 3UL + 1UL] = out[tx * 3UL + 2UL] = value;
            } else {
                long c0;
                long c1;
                long c2;
                c0 = jpeg_sample(j, &j->components[0], x, y, row0);
                c1 = jpeg_sample(j, &j->components[1], x, y, row0);
                c2 = jpeg_sample(j, &j->components[2], x, y, row0);
                if (j->transform == 0) {
                    out[tx * 3UL] = (unsigned char)c0;
                    out[tx * 3UL + 1UL] = (unsigned char)c1;
                    out[tx * 3UL + 2UL] = (unsigned char)c2;
                } else {
                    /* JFIF YCbCr, 16.16 fixed point. */
                    c1 -= 128L;
                    c2 -= 128L;
                    out[tx * 3UL] = clamp255(c0 + ((91881L * c2 + 32768L) >> 16));
                    out[tx * 3UL + 1UL] = clamp255(c0 - ((22554L * c1 + 46802L * c2 - 32768L) >> 16));
                    out[tx * 3UL + 2UL] = clamp255(c0 + ((116130L * c1 + 32768L) >> 16));
                }
            }
        }
        s->next++;
    }
}

/* Skips to the next marker after a restart interval; 0 when it is not RSTn. */
static int jpeg_restart(jpeg_job *j)
{
    unsigned int i;
    j->bits = 0UL;
    j->bit_count = 0U;
    j->marker_hit = 0;
    while (j->at + 1U < j->length && !(j->data[j->at] == 0xFFU && j->data[j->at + 1U] != 0x00U &&
            j->data[j->at + 1U] != 0xFFU))
        j->at++;
    if (j->at + 1U >= j->length || j->data[j->at + 1U] < 0xD0U || j->data[j->at + 1U] > 0xD7U)
        return 0;
    j->at += 2U;
    for (i = 0U; i < j->count; i++) j->components[i].dc = 0;
    return 1;
}

static oc_image_result jpeg_scan(jpeg_job *j)
{
    unsigned long mcus_across;
    unsigned long mcus_down;
    unsigned long my;
    unsigned long done;
    unsigned int i;
    mcus_across = (j->width + 8UL * j->hmax - 1UL) / (8UL * j->hmax);
    mcus_down = (j->height + 8UL * j->vmax - 1UL) / (8UL * j->vmax);
    done = 0UL;
    for (my = 0UL; my < mcus_down && !sampler_done(&j->sample); my++) {
        unsigned long mx;
        for (mx = 0UL; mx < mcus_across; mx++) {
            if (j->restart != 0U && done != 0UL && done % j->restart == 0UL && !jpeg_restart(j))
                return OC_IMAGE_INVALID;
            for (i = 0U; i < j->count; i++) {
                jpeg_component *c;
                unsigned int by;
                unsigned int bx;
                c = &j->components[i];
                for (by = 0U; by < c->v; by++)
                    for (bx = 0U; bx < c->h; bx++) {
                        short *block;
                        block = c->blocks + ((unsigned long)by * c->blocks_across +
                            mx * c->h + bx) * 64UL;
                        if (!jpeg_block(j, c, block)) return OC_IMAGE_INVALID;
                    }
            }
            done++;
            if (j->marker_hit && j->at >= j->length) return OC_IMAGE_INVALID;
        }
        jpeg_emit(j, my * 8UL * j->vmax, 8UL * j->vmax);
        if (env_cancelled(j->env)) return OC_IMAGE_CANCELLED;
    }
    return sampler_done(&j->sample) ? OC_IMAGE_OK : OC_IMAGE_INVALID;
}

static int jpeg_tables(jpeg_job *j, unsigned int marker, const unsigned char *p, size_t size)
{
    size_t at;
    at = 0U;
    if (marker == 0xDBU) {
        while (at < size) {
            unsigned int precision;
            unsigned int id;
            unsigned int k;
            precision = p[at] >> 4;
            id = p[at] & 15U;
            at++;
            if (id > 3U || precision > 1U || at + (precision ? 128U : 64U) > size) return 0;
            for (k = 0U; k < 64U; k++) {
                j->quant[id][zigzag[k]] = (unsigned short)(precision ? be16(p + at + k * 2U) : p[at + k]);
            }
            at += precision ? 128U : 64U;
        }
        return 1;
    }
    while (at < size) {
        unsigned int cls;
        unsigned int id;
        unsigned int total;
        unsigned int k;
        jpeg_huffman *h;
        cls = p[at] >> 4;
        id = p[at] & 15U;
        if (cls > 1U || id > 3U || at + 17U > size) return 0;
        h = cls == 0U ? &j->dc[id] : &j->ac[id];
        total = 0U;
        h->count[0] = 0U;
        for (k = 1U; k <= 16U; k++) {
            h->count[k] = p[at + k];
            total += p[at + k];
        }
        at += 17U;
        if (total > 256U || at + total > size) return 0;
        memcpy(h->symbol, p + at, total);
        h->present = 1;
        at += total;
    }
    return 1;
}

static oc_image_result decode_jpeg(const unsigned char *data, size_t length,
    unsigned long max_width, unsigned long max_height, const oc_image_env *env,
    unsigned char *preview, unsigned long *width, unsigned long *height,
    unsigned long *sw, unsigned long *sh)
{
    jpeg_job *j;
    oc_image_result result;
    unsigned int i;
    int have_frame;
    j = (jpeg_job *)env_alloc(env, sizeof(*j));
    if (j == NULL) return OC_IMAGE_NO_MEMORY;
    memset(j, 0, sizeof(*j));
    j->data = data;
    j->length = length;
    j->at = 2U;
    j->env = env;
    j->transform = -1;
    have_frame = 0;
    result = OC_IMAGE_INVALID;
    for (;;) {
        unsigned int marker;
        unsigned int size;
        const unsigned char *body;
        while (j->at < length && data[j->at] == 0xFFU) j->at++;
        if (j->at >= length) break;
        marker = data[j->at++];
        if (marker == 0xD9U) break;
        if (marker >= 0xD0U && marker <= 0xD7U) continue;
        if (j->at + 2U > length) break;
        size = be16(data + j->at);
        if (size < 2U || j->at + size > length) break;
        body = data + j->at + 2U;
        j->at += size;
        size -= 2U;
        if (marker == 0xC0U || marker == 0xC1U) {
            if (size < 6U || body[0] != 8U || have_frame) break;
            j->height = be16(body + 1);
            j->width = be16(body + 3);
            j->count = body[5];
            if ((j->count != 1U && j->count != 3U) || size < 6U + j->count * 3U) {
                result = OC_IMAGE_UNSUPPORTED;
                break;
            }
            j->hmax = 1U;
            j->vmax = 1U;
            for (i = 0U; i < j->count; i++) {
                jpeg_component *c;
                c = &j->components[i];
                c->id = body[6U + i * 3U];
                c->h = body[7U + i * 3U] >> 4;
                c->v = body[7U + i * 3U] & 15U;
                c->quant = body[8U + i * 3U] & 3U;
                if (c->h < 1U || c->h > 2U || c->v < 1U || c->v > 2U) {
                    result = OC_IMAGE_UNSUPPORTED;
                    break;
                }
                if (c->h > j->hmax) j->hmax = c->h;
                if (c->v > j->vmax) j->vmax = c->v;
            }
            if (i < j->count) break;
            /* One component: every MCU is one block, whatever it names. */
            if (j->count == 1U) {
                j->components[0].h = j->components[0].v = 1U;
                j->hmax = j->vmax = 1U;
            }
            *width = j->width;
            *height = j->height;
            result = sampler_start(&j->sample, j->width, j->height, max_width, max_height, preview);
            if (result != OC_IMAGE_OK) break;
            result = OC_IMAGE_INVALID;
            have_frame = 1;
        } else if (marker >= 0xC2U && marker <= 0xCFU && marker != 0xC4U && marker != 0xC8U &&
                   marker != 0xCCU) {
            /* Progressive, lossless, hierarchical or arithmetic. */
            result = OC_IMAGE_UNSUPPORTED;
            break;
        } else if (marker == 0xDBU || marker == 0xC4U) {
            if (!jpeg_tables(j, marker, body, size)) break;
        } else if (marker == 0xDDU) {
            if (size < 2U) break;
            j->restart = be16(body);
        } else if (marker == 0xEEU) {
            if (size >= 12U && memcmp(body, "Adobe", 5U) == 0) j->transform = body[11];
        } else if (marker == 0xDAU) {
            unsigned int n;
            if (!have_frame || size < 1U) break;
            n = body[0];
            if (n != j->count || size < 1U + n * 2U + 3U) {
                result = OC_IMAGE_UNSUPPORTED;
                break;
            }
            for (i = 0U; i < n; i++) {
                unsigned int k;
                for (k = 0U; k < j->count && j->components[k].id != body[1U + i * 2U]; k++)
                    ;
                if (k == j->count) break;
                j->components[k].dc_table = body[2U + i * 2U] >> 4;
                j->components[k].ac_table = body[2U + i * 2U] & 15U;
                if (j->components[k].dc_table > 3U || j->components[k].ac_table > 3U ||
                    !j->dc[j->components[k].dc_table].present ||
                    !j->ac[j->components[k].ac_table].present)
                    break;
            }
            if (i < n) break;
            if (j->count == 3U && j->transform < 0) j->transform = 1;
            result = OC_IMAGE_NO_MEMORY;
            for (i = 0U; i < j->count; i++) {
                jpeg_component *c;
                unsigned long mcus;
                c = &j->components[i];
                mcus = (j->width + 8UL * j->hmax - 1UL) / (8UL * j->hmax);
                c->blocks_across = mcus * c->h;
                c->blocks = (short *)env_alloc(env,
                    (size_t)(c->blocks_across * c->v * 64UL * sizeof(short)));
                if (c->blocks == NULL) break;
            }
            if (i == j->count) result = jpeg_scan(j);
            break;
        }
    }
    for (i = 0U; i < 3U; i++)
        if (j->components[i].blocks != NULL)
            env_free(env, j->components[i].blocks,
                (size_t)(j->components[i].blocks_across * j->components[i].v * 64UL * sizeof(short)));
    if (result == OC_IMAGE_OK) {
        *sw = j->width;
        *sh = j->height;
        *width = j->sample.out_width;
        *height = j->sample.out_height;
    }
    env_free(env, j, sizeof(*j));
    return result;
}

oc_image_result oc_image_decode_preview(const unsigned char *data, size_t length,
    unsigned long max_width, unsigned long max_height, const oc_image_env *env,
    unsigned char *preview, unsigned long *width, unsigned long *height,
    unsigned long *source_width, unsigned long *source_height)
{
    unsigned long w;
    unsigned long h;
    unsigned long sw;
    unsigned long sh;
    oc_image_result result;
    if (data == NULL || env == NULL || env->alloc == NULL || env->release == NULL ||
        preview == NULL || max_width == 0UL || max_height == 0UL)
        return OC_IMAGE_INVALID;
    w = 0UL;
    h = 0UL;
    sw = 0UL;
    sh = 0UL;
    switch (oc_image_sniff(data, length)) {
    case OC_IMAGE_PNG:
        result = decode_png(data, length, max_width, max_height, env, preview, &w, &h, &sw, &sh);
        break;
    case OC_IMAGE_JPEG:
        result = decode_jpeg(data, length, max_width, max_height, env, preview, &w, &h, &sw, &sh);
        break;
    default:
        return OC_IMAGE_UNSUPPORTED;
    }
    if (result != OC_IMAGE_OK) return result;
    if (width != NULL) *width = w;
    if (height != NULL) *height = h;
    if (source_width != NULL) *source_width = sw;
    if (source_height != NULL) *source_height = sh;
    return OC_IMAGE_OK;
}
