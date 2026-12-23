#include <string.h>

#include "openclaw/oc_base64.h"
#include "openclaw/oc_buffer.h"
#include "openclaw/oc_http.h"

#define OC_SHA1_BLOCK 64U

typedef struct oc_sha1 {
    unsigned long state[5];
    unsigned long bytes;
    unsigned char block[OC_SHA1_BLOCK];
    unsigned int used;
} oc_sha1;

static unsigned long oc_rotl(unsigned long value, unsigned int bits)
{
    value &= 0xffffffffUL;
    return ((value << bits) | (value >> (32U - bits))) & 0xffffffffUL;
}

static void oc_sha1_transform(oc_sha1 *sha, const unsigned char block[OC_SHA1_BLOCK])
{
    unsigned long words[80];
    unsigned long a;
    unsigned long b;
    unsigned long c;
    unsigned long d;
    unsigned long e;
    unsigned long f;
    unsigned long k;
    unsigned long temp;
    unsigned int i;
    for (i = 0U; i < 16U; i++) {
        unsigned int p;
        p = i * 4U;
        words[i] = ((unsigned long)block[p] << 24) | ((unsigned long)block[p + 1U] << 16) |
            ((unsigned long)block[p + 2U] << 8) | (unsigned long)block[p + 3U];
    }
    for (i = 16U; i < 80U; i++) words[i] = oc_rotl(words[i - 3U] ^ words[i - 8U] ^ words[i - 14U] ^ words[i - 16U], 1U);
    a = sha->state[0]; b = sha->state[1]; c = sha->state[2]; d = sha->state[3]; e = sha->state[4];
    for (i = 0U; i < 80U; i++) {
        if (i < 20U) { f = (b & c) | ((~b) & d); k = 0x5a827999UL; }
        else if (i < 40U) { f = b ^ c ^ d; k = 0x6ed9eba1UL; }
        else if (i < 60U) { f = (b & c) | (b & d) | (c & d); k = 0x8f1bbcdcUL; }
        else { f = b ^ c ^ d; k = 0xca62c1d6UL; }
        temp = (oc_rotl(a, 5U) + f + e + k + words[i]) & 0xffffffffUL;
        e = d; d = c; c = oc_rotl(b, 30U); b = a; a = temp;
    }
    sha->state[0] = (sha->state[0] + a) & 0xffffffffUL;
    sha->state[1] = (sha->state[1] + b) & 0xffffffffUL;
    sha->state[2] = (sha->state[2] + c) & 0xffffffffUL;
    sha->state[3] = (sha->state[3] + d) & 0xffffffffUL;
    sha->state[4] = (sha->state[4] + e) & 0xffffffffUL;
}

static void oc_sha1_init(oc_sha1 *sha)
{
    sha->state[0] = 0x67452301UL; sha->state[1] = 0xefcdab89UL; sha->state[2] = 0x98badcfeUL;
    sha->state[3] = 0x10325476UL; sha->state[4] = 0xc3d2e1f0UL;
    sha->bytes = 0UL; sha->used = 0U;
}

static void oc_sha1_update(oc_sha1 *sha, const unsigned char *data, size_t length)
{
    size_t i;
    for (i = 0U; i < length; i++) {
        sha->block[sha->used++] = data[i];
        sha->bytes++;
        if (sha->used == OC_SHA1_BLOCK) { oc_sha1_transform(sha, sha->block); sha->used = 0U; }
    }
}

static void oc_sha1_final(oc_sha1 *sha, unsigned char digest[20])
{
    unsigned long high;
    unsigned long low;
    unsigned int i;
    low = (sha->bytes << 3) & 0xffffffffUL;
    high = (sha->bytes >> 29) & 0xffffffffUL;
    sha->block[sha->used++] = 0x80U;
    if (sha->used > 56U) {
        while (sha->used < 64U) sha->block[sha->used++] = 0U;
        oc_sha1_transform(sha, sha->block);
        sha->used = 0U;
    }
    while (sha->used < 56U) sha->block[sha->used++] = 0U;
    for (i = 0U; i < 4U; i++) sha->block[56U + i] = (unsigned char)(high >> (24U - i * 8U));
    for (i = 0U; i < 4U; i++) sha->block[60U + i] = (unsigned char)(low >> (24U - i * 8U));
    oc_sha1_transform(sha, sha->block);
    for (i = 0U; i < 20U; i++) digest[i] = (unsigned char)(sha->state[i / 4U] >> (24U - (i & 3U) * 8U));
}

/* Padded standard Base64 via the shared encoder, keeping the HTTP result codes. */
static oc_http_result oc_base64(const unsigned char *data, size_t length, char *output, size_t capacity)
{
    switch (oc_base64_encode(data, length, output, capacity)) {
    case OC_BASE64_OK: return OC_HTTP_OK;
    case OC_BASE64_BUFFER_TOO_SMALL: return OC_HTTP_BUFFER_TOO_SMALL;
    default: return OC_HTTP_INVALID_ARGUMENT;
    }
}

oc_http_result oc_http_generate_websocket_key(
    const oc_random_source *source,
    char *output,
    size_t output_capacity)
{
    unsigned char nonce[OC_HTTP_WEBSOCKET_KEY_BYTES];
    oc_random_result filled;
    if (output == NULL) return OC_HTTP_INVALID_ARGUMENT;
    if (output_capacity < OC_HTTP_WEBSOCKET_KEY_CAPACITY) return OC_HTTP_BUFFER_TOO_SMALL;
    filled = oc_random_fill(source, nonce, sizeof(nonce));
    if (filled == OC_RANDOM_INVALID_ARGUMENT) return OC_HTTP_INVALID_ARGUMENT;
    if (filled != OC_RANDOM_OK) return OC_HTTP_RANDOM_FAILED;
    return oc_base64(nonce, sizeof(nonce), output, output_capacity);
}

static int oc_http_safe_field(const char *text)
{
    if (text == NULL || text[0] == '\0') return 0;
    while (*text != '\0') {
        unsigned char c;
        c = (unsigned char)*text;
        if (c <= 0x20U || c == 0x7fU) return 0;
        text++;
    }
    return 1;
}

oc_http_result oc_http_websocket_accept(const char *websocket_key, char *output, size_t output_capacity)
{
    static const char guid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    oc_sha1 sha;
    unsigned char digest[20];
    if (websocket_key == NULL || websocket_key[0] == '\0' || output == NULL) return OC_HTTP_INVALID_ARGUMENT;
    oc_sha1_init(&sha);
    oc_sha1_update(&sha, (const unsigned char *)websocket_key, strlen(websocket_key));
    oc_sha1_update(&sha, (const unsigned char *)guid, sizeof(guid) - 1U);
    oc_sha1_final(&sha, digest);
    return oc_base64(digest, sizeof(digest), output, output_capacity);
}

oc_http_result oc_http_build_websocket_upgrade(
    char *output,
    size_t output_capacity,
    const char *host,
    const char *path,
    const char *websocket_key)
{
    oc_buffer buffer;
    if (output == NULL || !oc_http_safe_field(host) || !oc_http_safe_field(path) || path[0] != '/' ||
        !oc_http_safe_field(websocket_key)) return OC_HTTP_INVALID_ARGUMENT;
    oc_buffer_init(&buffer, output, output_capacity);
    oc_buffer_append_text(&buffer, "GET "); oc_buffer_append_text(&buffer, path);
    oc_buffer_append_text(&buffer, " HTTP/1.1\r\nHost: "); oc_buffer_append_text(&buffer, host);
    oc_buffer_append_text(&buffer, "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: ");
    oc_buffer_append_text(&buffer, websocket_key);
    oc_buffer_append_text(&buffer, "\r\nSec-WebSocket-Version: 13\r\n\r\n");
    return oc_buffer_finish(&buffer) ? OC_HTTP_OK : OC_HTTP_BUFFER_TOO_SMALL;
}

static int oc_ascii_lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static int oc_equal_ci(const char *a, size_t a_length, const char *b)
{
    size_t i;
    if (strlen(b) != a_length) return 0;
    for (i = 0U; i < a_length; i++) if (oc_ascii_lower((unsigned char)a[i]) != oc_ascii_lower((unsigned char)b[i])) return 0;
    return 1;
}

static int oc_header_token(const char *value, size_t length, const char *wanted)
{
    size_t start;
    size_t end;
    start = 0U;
    while (start < length) {
        while (start < length && (value[start] == ' ' || value[start] == '\t' || value[start] == ',')) start++;
        end = start;
        while (end < length && value[end] != ',') end++;
        while (end > start && (value[end - 1U] == ' ' || value[end - 1U] == '\t')) end--;
        if (oc_equal_ci(value + start, end - start, wanted)) return 1;
        start = end + 1U;
    }
    return 0;
}

oc_http_result oc_http_validate_websocket_upgrade(
    const char *response,
    size_t response_length,
    const char *websocket_key,
    size_t *header_length)
{
    char expected[32];
    size_t end;
    size_t line_start;
    int has_upgrade;
    int has_connection;
    int has_accept;
    if (response == NULL || websocket_key == NULL || header_length == NULL) return OC_HTTP_INVALID_ARGUMENT;
    end = 0U;
    while (end + 3U < response_length && memcmp(response + end, "\r\n\r\n", 4U) != 0) end++;
    if (end + 3U >= response_length) return OC_HTTP_INCOMPLETE;
    *header_length = end + 4U;
    line_start = 0U;
    while (line_start + 1U < end && !(response[line_start] == '\r' && response[line_start + 1U] == '\n')) line_start++;
    if (line_start >= end || line_start < 12U || memcmp(response, "HTTP/1.1 101", 12U) != 0 ||
        (line_start > 12U && response[12] != ' ')) return OC_HTTP_BAD_STATUS;
    if (oc_http_websocket_accept(websocket_key, expected, sizeof(expected)) != OC_HTTP_OK) return OC_HTTP_INVALID_ARGUMENT;
    line_start += 2U;
    has_upgrade = 0; has_connection = 0; has_accept = 0;
    while (line_start < end) {
        size_t line_end;
        size_t colon;
        size_t value_start;
        size_t value_end;
        line_end = line_start;
        while (line_end < end && !(response[line_end] == '\r' && response[line_end + 1U] == '\n')) line_end++;
        colon = line_start;
        while (colon < line_end && response[colon] != ':') colon++;
        if (colon == line_end) return OC_HTTP_MISSING_HEADER;
        value_start = colon + 1U;
        while (value_start < line_end && (response[value_start] == ' ' || response[value_start] == '\t')) value_start++;
        value_end = line_end;
        while (value_end > value_start && (response[value_end - 1U] == ' ' || response[value_end - 1U] == '\t')) value_end--;
        if (oc_equal_ci(response + line_start, colon - line_start, "Upgrade"))
            has_upgrade = oc_header_token(response + value_start, value_end - value_start, "websocket");
        else if (oc_equal_ci(response + line_start, colon - line_start, "Connection"))
            has_connection = oc_header_token(response + value_start, value_end - value_start, "Upgrade");
        else if (oc_equal_ci(response + line_start, colon - line_start, "Sec-WebSocket-Accept")) {
            if ((value_end - value_start) != strlen(expected) || memcmp(response + value_start, expected, strlen(expected)) != 0)
                return OC_HTTP_BAD_ACCEPT;
            has_accept = 1;
        }
        line_start = line_end + 2U;
    }
    if (!has_upgrade || !has_connection || !has_accept) return OC_HTTP_MISSING_HEADER;
    return OC_HTTP_OK;
}
