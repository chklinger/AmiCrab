#include "openclaw/oc_media_fetch.h"
#include "openclaw/oc_chat.h"

#include <stdlib.h>
#include <string.h>

static int unreserved(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '.' || c == '_' || c == '~';
}

int oc_media_fetch_encode(char *output, size_t capacity, const char *value)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t used;
    if (output == NULL || capacity == 0U || value == NULL) return 0;
    used = 0U;
    for (; *value != '\0'; value++) {
        unsigned char c;
        c = (unsigned char)*value;
        if (unreserved(c)) {
            if (used + 1U >= capacity) return 0;
            output[used++] = (char)c;
        } else {
            if (used + 3U >= capacity) return 0;
            output[used++] = '%';
            output[used++] = hex[c >> 4];
            output[used++] = hex[c & 15U];
        }
    }
    output[used] = '\0';
    return 1;
}

static int append(char *output, size_t capacity, size_t *used, const char *text)
{
    size_t length;
    length = strlen(text);
    if (*used + length >= capacity) return 0;
    memcpy(output + *used, text, length + 1U);
    *used += length;
    return 1;
}

/* A host name or address as the Host header takes it (no spaces, no CR/LF). */
static int host_valid(const char *host)
{
    size_t length;
    if (host == NULL) return 0;
    length = strlen(host);
    if (length == 0U || length > 253U) return 0;
    for (; *host != '\0'; host++) {
        char c;
        c = *host;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                c == '.' || c == '-' || c == ':' || c == '[' || c == ']'))
            return 0;
    }
    return 1;
}

static int session_valid(const char *key)
{
    size_t length;
    if (key == NULL) return 0;
    length = strlen(key);
    if (length == 0U || length > 190U) return 0;
    for (; *key != '\0'; key++)
        if ((unsigned char)*key < 0x21U || (unsigned char)*key > 0x7EU) return 0;
    return 1;
}

int oc_media_fetch_request(char *output, size_t capacity, const char *host, unsigned int port,
    int secure, const char *source, const char *session_key, const char *message_id,
    const char *user_agent)
{
    char encoded[3U * 192U + 1U];
    char number[8];
    size_t used;
    unsigned int value;
    int digits;
    if (output == NULL || capacity == 0U) return 0;
    output[0] = '\0';
    if (!host_valid(host) || port == 0U || port > 65535U || !oc_chat_media_source_valid(source) ||
        !session_valid(session_key) || !oc_chat_message_id_valid(message_id))
        return 0;
    used = 0U;
    if (!append(output, capacity, &used, "GET " OC_MEDIA_FETCH_ROUTE "?source=") ||
        !oc_media_fetch_encode(encoded, sizeof(encoded), source) ||
        !append(output, capacity, &used, encoded) ||
        !append(output, capacity, &used, "&sessionKey=") ||
        !oc_media_fetch_encode(encoded, sizeof(encoded), session_key) ||
        !append(output, capacity, &used, encoded) ||
        !append(output, capacity, &used, "&messageId=") ||
        !oc_media_fetch_encode(encoded, sizeof(encoded), message_id) ||
        !append(output, capacity, &used, encoded) ||
        !append(output, capacity, &used, " HTTP/1.1\r\nHost: ") ||
        !append(output, capacity, &used, host))
        goto failed;
    if (port != (secure ? 443U : 80U)) {
        value = port;
        digits = 0;
        number[7] = '\0';
        do {
            number[6 - digits++] = (char)('0' + (int)(value % 10U));
            value /= 10U;
        } while (value != 0U);
        number[6 - digits] = ':';
        if (!append(output, capacity, &used, number + 6 - digits)) goto failed;
    }
    if (!append(output, capacity, &used, "\r\nAccept: image/png, image/jpeg\r\n"
            "Accept-Encoding: identity\r\nConnection: close\r\nUser-Agent: ") ||
        !append(output, capacity, &used, user_agent != NULL && host_valid(user_agent) ? user_agent : "AmiCrab") ||
        !append(output, capacity, &used, "\r\n"))
        goto failed;
    return 1;
failed:
    output[0] = '\0';
    return 0;
}

int oc_media_fetch_auth_line(char *output, size_t capacity, const char *token)
{
    size_t used;
    const char *c;
    if (output == NULL || capacity == 0U) return 0;
    output[0] = '\0';
    if (token == NULL || token[0] == '\0') return 0;
    for (c = token; *c != '\0'; c++)
        if ((unsigned char)*c < 0x21U || (unsigned char)*c > 0x7EU) return 0;
    used = 0U;
    if (!append(output, capacity, &used, "Authorization: Bearer ") ||
        !append(output, capacity, &used, token) || !append(output, capacity, &used, "\r\n\r\n")) {
        memset(output, 0, capacity);
        return 0;
    }
    return 1;
}

void oc_media_fetch_response_init(oc_media_fetch_response *response, unsigned char *body,
    size_t capacity)
{
    memset(response, 0, sizeof(*response));
    response->body = body;
    response->capacity = capacity > OC_MEDIA_FETCH_BYTES_MAX ? OC_MEDIA_FETCH_BYTES_MAX : capacity;
    response->content_length = -1L;
}

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

/* line[0..length) starts with name (case-insensitive) and a colon: the
 * value, trimmed, in *value / *value_length. */
static int header(const char *line, size_t length, const char *name, const char **value,
    size_t *value_length)
{
    size_t n;
    size_t i;
    n = strlen(name);
    if (length <= n || line[n] != ':') return 0;
    for (i = 0U; i < n; i++)
        if (lower((unsigned char)line[i]) != lower((unsigned char)name[i])) return 0;
    i = n + 1U;
    while (i < length && (line[i] == ' ' || line[i] == '\t')) i++;
    while (length > i && (line[length - 1U] == ' ' || line[length - 1U] == '\t')) length--;
    *value = line + i;
    *value_length = length - i;
    return 1;
}

static int equals_nocase(const char *value, size_t length, const char *text)
{
    size_t i;
    if (strlen(text) != length) return 0;
    for (i = 0U; i < length; i++)
        if (lower((unsigned char)value[i]) != lower((unsigned char)text[i])) return 0;
    return 1;
}

/* The head is complete in response->head: status and the headers taken. */
static oc_media_fetch_status parse_head(oc_media_fetch_response *r)
{
    const char *line;
    const char *end;
    const char *stop;
    stop = r->head + r->head_length;
    line = r->head;
    end = strstr(line, "\r\n");
    if (end == NULL || end - line < 12 || strncmp(line, "HTTP/1.", 7U) != 0 || line[8] != ' ')
        return OC_MEDIA_FETCH_MALFORMED;
    if (line[9] < '1' || line[9] > '5' || line[10] < '0' || line[10] > '9' || line[11] < '0' ||
        line[11] > '9')
        return OC_MEDIA_FETCH_MALFORMED;
    r->status = (line[9] - '0') * 100 + (line[10] - '0') * 10 + (line[11] - '0');
    /* Only the picture itself: a redirect is never followed. */
    if (r->status != 200) return OC_MEDIA_FETCH_REFUSED;
    for (line = end + 2; line < stop; line = end + 2) {
        const char *value;
        size_t value_length;
        end = strstr(line, "\r\n");
        if (end == NULL || end == line) break;
        if (header(line, (size_t)(end - line), "Content-Type", &value, &value_length)) {
            size_t base;
            for (base = 0U; base < value_length && value[base] != ';'; base++)
                ;
            while (base > 0U && value[base - 1U] == ' ') base--;
            if (equals_nocase(value, base, "image/png")) r->type = OC_MEDIA_FETCH_TYPE_PNG;
            else if (equals_nocase(value, base, "image/jpeg") || equals_nocase(value, base, "image/jpg"))
                r->type = OC_MEDIA_FETCH_TYPE_JPEG;
            else return OC_MEDIA_FETCH_REFUSED;
        } else if (header(line, (size_t)(end - line), "Content-Length", &value, &value_length)) {
            unsigned long n;
            size_t i;
            if (value_length == 0U || value_length > 10U || r->content_length >= 0L)
                return OC_MEDIA_FETCH_MALFORMED;
            n = 0UL;
            for (i = 0U; i < value_length; i++) {
                if (value[i] < '0' || value[i] > '9') return OC_MEDIA_FETCH_MALFORMED;
                n = n * 10UL + (unsigned long)(value[i] - '0');
                if (n > OC_MEDIA_FETCH_BYTES_MAX) return OC_MEDIA_FETCH_REFUSED;
            }
            if (n > r->capacity) return OC_MEDIA_FETCH_REFUSED;
            r->content_length = (long)n;
        } else if (header(line, (size_t)(end - line), "Transfer-Encoding", &value, &value_length)) {
            if (!equals_nocase(value, value_length, "chunked")) return OC_MEDIA_FETCH_REFUSED;
            r->chunked = 1;
        } else if (header(line, (size_t)(end - line), "Content-Encoding", &value, &value_length)) {
            if (!equals_nocase(value, value_length, "identity")) return OC_MEDIA_FETCH_REFUSED;
        }
    }
    if (r->type == OC_MEDIA_FETCH_TYPE_NONE) return OC_MEDIA_FETCH_REFUSED;
    if (r->chunked && r->content_length >= 0L) return OC_MEDIA_FETCH_MALFORMED;
    r->head_done = 1;
    return OC_MEDIA_FETCH_MORE;
}

static oc_media_fetch_status body_bytes(oc_media_fetch_response *r, const unsigned char *data,
    size_t length)
{
    if (length > r->capacity - r->length) return OC_MEDIA_FETCH_REFUSED;
    memcpy(r->body + r->length, data, length);
    r->length += length;
    return OC_MEDIA_FETCH_MORE;
}

/* Chunked: 0 size line, 1 data, 2 CRLF after data, 3 trailer, 4 done. */
static oc_media_fetch_status chunk_feed(oc_media_fetch_response *r, const unsigned char *data,
    size_t length)
{
    while (length != 0U) {
        if (r->chunk_state == 1) {
            size_t piece;
            oc_media_fetch_status status;
            piece = length < r->chunk_left ? length : (size_t)r->chunk_left;
            status = body_bytes(r, data, piece);
            if (status != OC_MEDIA_FETCH_MORE) return status;
            data += piece;
            length -= piece;
            r->chunk_left -= piece;
            if (r->chunk_left == 0UL) r->chunk_state = 2;
            continue;
        }
        if (r->chunk_state == 4) return OC_MEDIA_FETCH_DONE;
        /* A line: size, the CRLF after data, or a trailer line. */
        if (*data == '\n') {
            size_t n;
            n = r->chunk_line_length;
            if (n != 0U && r->chunk_line[n - 1U] == '\r') n--;
            r->chunk_line[n] = '\0';
            r->chunk_line_length = 0U;
            data++;
            length--;
            if (r->chunk_state == 2) {
                if (n != 0U) return OC_MEDIA_FETCH_MALFORMED;
                r->chunk_state = 0;
            } else if (r->chunk_state == 3) {
                if (n == 0U) {
                    r->chunk_state = 4;
                    return OC_MEDIA_FETCH_DONE;
                }
            } else {
                unsigned long size;
                size_t i;
                size = 0UL;
                for (i = 0U; i < n && r->chunk_line[i] != ';'; i++) {
                    int c;
                    c = lower((unsigned char)r->chunk_line[i]);
                    if (c >= '0' && c <= '9') size = size * 16UL + (unsigned long)(c - '0');
                    else if (c >= 'a' && c <= 'f') size = size * 16UL + (unsigned long)(c - 'a' + 10);
                    else return OC_MEDIA_FETCH_MALFORMED;
                    if (size > OC_MEDIA_FETCH_BYTES_MAX) return OC_MEDIA_FETCH_REFUSED;
                }
                if (i == 0U) return OC_MEDIA_FETCH_MALFORMED;
                if (size == 0UL) r->chunk_state = 3;
                else {
                    r->chunk_left = size;
                    r->chunk_state = 1;
                }
            }
            continue;
        }
        if (r->chunk_line_length + 1U >= sizeof(r->chunk_line)) {
            /* Trailer lines may be long; only their end matters. */
            if (r->chunk_state != 3) return OC_MEDIA_FETCH_MALFORMED;
            r->chunk_line_length = 1U;
        }
        r->chunk_line[r->chunk_line_length++] = (char)*data;
        data++;
        length--;
    }
    return r->chunk_state == 4 ? OC_MEDIA_FETCH_DONE : OC_MEDIA_FETCH_MORE;
}

oc_media_fetch_status oc_media_fetch_feed(oc_media_fetch_response *response,
    const unsigned char *data, size_t length)
{
    oc_media_fetch_response *r;
    r = response;
    while (!r->head_done && length != 0U) {
        oc_media_fetch_status status;
        if (r->head_length + 1U >= sizeof(r->head)) return OC_MEDIA_FETCH_MALFORMED;
        r->head[r->head_length++] = (char)*data;
        r->head[r->head_length] = '\0';
        data++;
        length--;
        if (r->head_length >= 4U && memcmp(r->head + r->head_length - 4U, "\r\n\r\n", 4U) == 0) {
            status = parse_head(r);
            if (status != OC_MEDIA_FETCH_MORE) return status;
        }
    }
    if (!r->head_done) return OC_MEDIA_FETCH_MORE;
    if (r->chunked) return chunk_feed(r, data, length);
    if (r->content_length >= 0L && length > (size_t)r->content_length - r->length)
        length = (size_t)r->content_length - r->length;
    if (body_bytes(r, data, length) != OC_MEDIA_FETCH_MORE) return OC_MEDIA_FETCH_REFUSED;
    if (r->content_length >= 0L && r->length == (size_t)r->content_length) return OC_MEDIA_FETCH_DONE;
    return OC_MEDIA_FETCH_MORE;
}

oc_media_fetch_status oc_media_fetch_finish(oc_media_fetch_response *response)
{
    if (!response->head_done) return OC_MEDIA_FETCH_MALFORMED;
    if (response->chunked) return response->chunk_state == 4 ? OC_MEDIA_FETCH_DONE : OC_MEDIA_FETCH_MALFORMED;
    if (response->content_length >= 0L)
        return response->length == (size_t)response->content_length ? OC_MEDIA_FETCH_DONE
            : OC_MEDIA_FETCH_MALFORMED;
    return response->length != 0U ? OC_MEDIA_FETCH_DONE : OC_MEDIA_FETCH_MALFORMED;
}

int oc_media_fetch_deadline_passed(unsigned long now, unsigned long deadline)
{
    unsigned long ahead;
    ahead = (now - deadline) & 0xFFFFFFFFUL;
    return ahead != 0UL && ahead < 0x80000000UL;
}
