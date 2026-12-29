#include <string.h>

#include "openclaw/oc_tls.h"
#include "openclaw/oc_token_file.h"

#define BIND_PREFIX "BIND "
#define BIND_PREFIX_LENGTH 5U
/* The transport record of an unreleased build (fed2579), now part of the
 * credential record: never a token, never counted, dropped on rewrite. */
#define RETIRED_PREFIX "PAIRED "
#define RETIRED_PREFIX_LENGTH 7U
#define TRANSPORT_WS "#ws"
#define TRANSPORT_WSS "#wss:"

typedef enum line_kind {
    LINE_EMPTY = 0,
    LINE_BOUND = 1,
    LINE_LEGACY = 2,
    /* "BIND ..." that does not parse: kept as it is, never used. */
    LINE_OTHER = 3,
    LINE_RETIRED = 4
} line_kind;

typedef struct token_line {
    const char *start;
    size_t length;
    line_kind kind;
    const char *gateway;
    size_t gateway_length;
    const char *token;
    size_t token_length;
} token_line;

static int printable(char c)
{
    unsigned char u;
    u = (unsigned char)c;
    return u > 0x20U && u != 0x7FU;
}

static int valid_span(const char *text, size_t length, size_t maximum)
{
    size_t i;
    if (length == 0U || length > maximum) return 0;
    for (i = 0U; i < length; i++)
        if (!printable(text[i])) return 0;
    return 1;
}

int oc_token_file_valid_token(const char *token)
{
    if (token == NULL) return 0;
    return valid_span(token, strlen(token), OC_CREDSTORE_TOKEN_MAX);
}

static int upper_hex(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F');
}

int oc_token_binding_valid(const char *id)
{
    const char *mark;
    const char *colon;
    const char *cursor;
    size_t length;
    size_t digits;
    size_t i;
    if (id == NULL) return 0;
    length = strlen(id);
    if (!valid_span(id, length, OC_TOKEN_BINDING_MAX)) return 0;
    mark = strrchr(id, '#');
    if (mark == NULL) return 0;
    if (strcmp(mark, TRANSPORT_WS) != 0) {
        if (strncmp(mark, TRANSPORT_WSS, 5U) != 0 ||
            strlen(mark + 5U) != OC_TLS_FINGERPRINT_HEX_LENGTH)
            return 0;
        for (i = 0U; i < OC_TLS_FINGERPRINT_HEX_LENGTH; i++)
            if (!upper_hex(mark[5U + i])) return 0;
    }
    /* "<host>:<port>" before the transport; the host has no '#'. */
    colon = NULL;
    for (cursor = id; cursor < mark; cursor++) {
        if (*cursor == '#') return 0;
        if (*cursor == ':') colon = cursor;
    }
    if (colon == NULL || colon == id) return 0;
    digits = (size_t)(mark - colon - 1);
    if (digits == 0U || digits > 5U) return 0;
    for (i = 0U; i < digits; i++)
        if (colon[1U + i] < '0' || colon[1U + i] > '9') return 0;
    return 1;
}

/* The form oc_credstore_transport_valid checks (kept here so the token
 * texts need no credential store; tests/test_credstore.c and
 * tests/test_token_file.c check both). */
int oc_token_transport_valid(const char *transport)
{
    size_t i;
    if (transport == NULL) return 0;
    if (strcmp(transport, "ws") == 0) return 1;
    if (strncmp(transport, "wss:", 4U) != 0 || strlen(transport) != OC_TOKEN_TRANSPORT_MAX)
        return 0;
    for (i = 4U; i < OC_TOKEN_TRANSPORT_MAX; i++)
        if (!upper_hex(transport[i])) return 0;
    return 1;
}

int oc_token_transport_of(int tls, const char *fingerprint, char *output, size_t capacity)
{
    char pin[OC_TLS_FINGERPRINT_HEX_LENGTH + 1U];
    if (output == NULL || capacity == 0U) return 0;
    output[0] = '\0';
    if (!tls) {
        if (capacity < 3U) return 0;
        strcpy(output, "ws");
        return 1;
    }
    if (fingerprint == NULL || !oc_tls_fingerprint_canonical(fingerprint, pin, sizeof(pin)) ||
        capacity < 5U + OC_TLS_FINGERPRINT_HEX_LENGTH)
        return 0;
    strcpy(output, "wss:");
    strcat(output, pin);
    return 1;
}

static int append(char *output, size_t capacity, size_t *used, const char *text)
{
    size_t length;
    length = strlen(text);
    if (length >= capacity - *used) return 0;
    memcpy(output + *used, text, length + 1U);
    *used += length;
    return 1;
}

int oc_token_binding_of(const char *host, unsigned int port, int tls, const char *fingerprint,
    char *output, size_t capacity)
{
    char number[8];
    char pin[OC_TLS_FINGERPRINT_HEX_LENGTH + 1U];
    unsigned int value;
    size_t digits;
    size_t used;
    if (output == NULL || capacity == 0U) return 0;
    output[0] = '\0';
    if (host == NULL || host[0] == '\0' || strchr(host, '#') != NULL ||
        !valid_span(host, strlen(host), OC_CREDSTORE_GATEWAY_ID_MAX) ||
        port == 0U || port > 65535U)
        return 0;
    if (tls && (fingerprint == NULL || !oc_tls_fingerprint_canonical(fingerprint, pin, sizeof(pin))))
        return 0;
    digits = 0U;
    for (value = port; value != 0U; value /= 10U) digits++;
    number[digits] = '\0';
    for (value = port; value != 0U; value /= 10U) number[--digits] = (char)('0' + value % 10U);
    used = 0U;
    if (!append(output, capacity, &used, host) || !append(output, capacity, &used, ":") ||
        !append(output, capacity, &used, number) ||
        !append(output, capacity, &used, tls ? TRANSPORT_WSS : TRANSPORT_WS) ||
        (tls && !append(output, capacity, &used, pin)) ||
        !oc_token_binding_valid(output)) {
        memset(output, 0, capacity);
        return 0;
    }
    return 1;
}

/* The next line from *position (one past its '\n'); 0 at the end. A NUL
 * ends the text: whatever follows it could never be written back (the
 * rewritten file is a C string). */
static int next_line(const char *text, size_t length, size_t *position, token_line *line)
{
    size_t start;
    size_t end;
    size_t blank;
    const char *nul;
    if (text == NULL) return 0;
    nul = (const char *)memchr(text, '\0', length);
    if (nul != NULL) length = (size_t)(nul - text);
    if (*position >= length) return 0;
    start = *position;
    end = start;
    while (end < length && text[end] != '\n') end++;
    *position = end < length ? end + 1U : end;
    while (end > start && text[end - 1U] == '\r') end--;
    memset(line, 0, sizeof(*line));
    line->start = text + start;
    line->length = end - start;
    if (line->length == 0U) {
        line->kind = LINE_EMPTY;
        return 1;
    }
    if (line->length >= RETIRED_PREFIX_LENGTH &&
        memcmp(line->start, RETIRED_PREFIX, RETIRED_PREFIX_LENGTH) == 0) {
        line->kind = LINE_RETIRED;
        return 1;
    }
    if (line->length <= BIND_PREFIX_LENGTH ||
        memcmp(line->start, BIND_PREFIX, BIND_PREFIX_LENGTH) != 0) {
        line->kind = LINE_LEGACY;
        line->token = line->start;
        line->token_length = line->length;
        return 1;
    }
    line->kind = LINE_OTHER;
    line->gateway = line->start + BIND_PREFIX_LENGTH;
    for (blank = 0U; BIND_PREFIX_LENGTH + blank < line->length && line->gateway[blank] != ' ';
         blank++) {
    }
    if (BIND_PREFIX_LENGTH + blank >= line->length) return 1;
    line->gateway_length = blank;
    line->token = line->gateway + blank + 1U;
    line->token_length = line->length - BIND_PREFIX_LENGTH - blank - 1U;
    if (valid_span(line->gateway, line->gateway_length, OC_TOKEN_BINDING_MAX) &&
        valid_span(line->token, line->token_length, OC_CREDSTORE_TOKEN_MAX))
        line->kind = LINE_BOUND;
    return 1;
}

static int bound_to(const token_line *line, const char *binding)
{
    size_t length;
    if (line->kind != LINE_BOUND || binding == NULL) return 0;
    length = strlen(binding);
    return length == line->gateway_length && memcmp(line->gateway, binding, length) == 0;
}

static int legacy_usable(const token_line *line)
{
    return line->kind == LINE_LEGACY &&
        valid_span(line->token, line->token_length, OC_CREDSTORE_TOKEN_MAX);
}

/* The line carries a token (bound to anything, or usable unbound). */
static int has_token(const token_line *line)
{
    return line->kind == LINE_BOUND || legacy_usable(line);
}

static int same_token(const token_line *line, const char *token, size_t length)
{
    return has_token(line) && line->token_length == length &&
        memcmp(line->token, token, length) == 0;
}

static int same_line(const token_line *a, const token_line *b)
{
    return a->length == b->length && memcmp(a->start, b->start, a->length) == 0;
}

/*
 * Whether candidate repeats a line of text: its token is already there
 * (for a line with a token) or the very same line is (for one without).
 * Only lines starting before before count (NULL: every line).
 */
static int seen_in(const char *text, size_t length, const token_line *candidate,
    const char *before)
{
    token_line line;
    size_t position;
    position = 0U;
    while (next_line(text, length, &position, &line)) {
        if (before != NULL && line.start >= before) break;
        if (line.kind == LINE_EMPTY) continue;
        if (has_token(candidate) ? same_token(&line, candidate->token, candidate->token_length)
                                 : same_line(&line, candidate))
            return 1;
    }
    return 0;
}

typedef struct text_out {
    char *data;
    size_t capacity;
    size_t used;
    unsigned int lines;
    int failed;
} text_out;

static void out_init(text_out *out, char *data, size_t capacity)
{
    out->data = data;
    out->capacity = capacity;
    out->used = 0U;
    out->lines = 0U;
    out->failed = data == NULL || capacity == 0U;
    if (!out->failed) data[0] = '\0';
}

static void out_put(text_out *out, const char *data, size_t length)
{
    if (out->failed) return;
    if (length >= out->capacity - out->used) {
        out->failed = 1;
        return;
    }
    memcpy(out->data + out->used, data, length);
    out->used += length;
    out->data[out->used] = '\0';
}

static void out_end_line(text_out *out)
{
    out_put(out, "\n", 1U);
    out->lines++;
}

static void out_line(text_out *out, const token_line *line)
{
    if (line->kind == LINE_RETIRED) return;
    out_put(out, line->start, line->length);
    out_end_line(out);
}

static void out_bound(text_out *out, const char *gateway, size_t gateway_length,
    const char *token, size_t token_length)
{
    out_put(out, BIND_PREFIX, BIND_PREFIX_LENGTH);
    out_put(out, gateway, gateway_length);
    out_put(out, " ", 1U);
    out_put(out, token, token_length);
    out_end_line(out);
}

/* A failed or oversized output is never half a file. */
static int out_finish(text_out *out)
{
    if (out->failed || out->lines > OC_TOKEN_FILE_ENTRIES_MAX) {
        if (out->data != NULL && out->capacity != 0U) {
            memset(out->data, 0, out->used < out->capacity ? out->used + 1U : out->capacity);
            out->data[0] = '\0';
        }
        return 0;
    }
    return 1;
}

oc_token_match oc_token_file_find(const char *text, size_t length, const char *binding,
    int allow_legacy, char *token, size_t capacity)
{
    token_line line;
    token_line chosen;
    size_t position;
    oc_token_match match;
    if (token == NULL || capacity == 0U) return OC_TOKEN_NONE;
    token[0] = '\0';
    if (!oc_token_binding_valid(binding)) return OC_TOKEN_NONE;
    position = 0U;
    match = OC_TOKEN_NONE;
    memset(&chosen, 0, sizeof(chosen));
    while (next_line(text, length, &position, &line)) {
        if (bound_to(&line, binding)) {
            chosen = line;
            match = OC_TOKEN_BOUND;
            break;
        }
        /* The first unbound line, used only when no entry is bound. */
        if (allow_legacy && match == OC_TOKEN_NONE && legacy_usable(&line)) {
            chosen = line;
            match = OC_TOKEN_LEGACY;
        }
    }
    if (match == OC_TOKEN_NONE || chosen.token_length >= capacity) return OC_TOKEN_NONE;
    memcpy(token, chosen.token, chosen.token_length);
    token[chosen.token_length] = '\0';
    return match;
}

int oc_token_file_put(const char *text, size_t length, const char *binding,
    const char *token, char *output, size_t capacity)
{
    token_line line;
    size_t position;
    int replaced;
    text_out out;
    out_init(&out, output, capacity);
    if (!oc_token_binding_valid(binding) || !oc_token_file_valid_token(token)) {
        (void)out_finish(&out);
        return 0;
    }
    position = 0U;
    replaced = 0;
    while (next_line(text, length, &position, &line)) {
        if (line.kind == LINE_EMPTY) continue;
        if (bound_to(&line, binding)) {
            /* One entry per binding: the first is replaced, duplicates go. */
            if (!replaced)
                out_bound(&out, binding, strlen(binding), token, strlen(token));
            replaced = 1;
            continue;
        }
        out_line(&out, &line);
    }
    if (!replaced) out_bound(&out, binding, strlen(binding), token, strlen(token));
    return out_finish(&out);
}

int oc_token_file_consume(const char *text, size_t length, const char *binding,
    const char *token, char *output, size_t capacity)
{
    token_line line;
    size_t position;
    size_t token_length;
    int dropped;
    text_out out;
    out_init(&out, output, capacity);
    if (!oc_token_binding_valid(binding) || !oc_token_file_valid_token(token)) {
        (void)out_finish(&out);
        return -1;
    }
    token_length = strlen(token);
    dropped = 0;
    position = 0U;
    while (next_line(text, length, &position, &line)) {
        if (line.kind == LINE_EMPTY) continue;
        if ((bound_to(&line, binding) || legacy_usable(&line)) &&
            same_token(&line, token, token_length)) {
            dropped = 1;
            continue;
        }
        out_line(&out, &line);
    }
    if (!out_finish(&out)) return -1;
    return dropped;
}

int oc_token_file_forget(const char *text, size_t length, const char *binding,
    char *output, size_t capacity)
{
    token_line line;
    size_t position;
    int dropped;
    text_out out;
    out_init(&out, output, capacity);
    if (!oc_token_binding_valid(binding)) {
        (void)out_finish(&out);
        return -1;
    }
    dropped = 0;
    position = 0U;
    while (next_line(text, length, &position, &line)) {
        if (line.kind == LINE_EMPTY) continue;
        if (bound_to(&line, binding) || legacy_usable(&line)) {
            dropped = 1;
            continue;
        }
        out_line(&out, &line);
    }
    if (!out_finish(&out)) return -1;
    return dropped;
}

int oc_token_file_bind_legacy(const char *text, size_t length, const char *owner,
    char *output, size_t capacity)
{
    token_line line;
    token_line other;
    size_t position;
    size_t scan;
    int changed;
    int owner_taken;
    int duplicate;
    text_out out;
    if (owner == NULL || owner[0] == '\0') owner = OC_TOKEN_FILE_ORPHAN;
    out_init(&out, output, capacity);
    if (strcmp(owner, OC_TOKEN_FILE_ORPHAN) != 0 && !oc_token_binding_valid(owner)) {
        (void)out_finish(&out);
        return -1;
    }
    /* A typed entry of the owner wins over any unbound token. */
    owner_taken = strcmp(owner, OC_TOKEN_FILE_ORPHAN) == 0;
    position = 0U;
    while (next_line(text, length, &position, &line))
        if (bound_to(&line, owner)) owner_taken = 1;
    changed = 0;
    position = 0U;
    while (next_line(text, length, &position, &line)) {
        if (line.kind == LINE_EMPTY) continue;
        if (!legacy_usable(&line)) {
            out_line(&out, &line);
            continue;
        }
        changed = 1;
        /* Its token already bound anywhere, or an earlier unbound copy. */
        duplicate = 0;
        scan = 0U;
        while (!duplicate && next_line(text, length, &scan, &other)) {
            if (other.start == line.start) continue;
            if (!same_token(&other, line.token, line.token_length)) continue;
            if (other.kind == LINE_BOUND || other.start < line.start) duplicate = 1;
        }
        if (duplicate) continue;
        if (!owner_taken) {
            out_bound(&out, owner, strlen(owner), line.token, line.token_length);
            owner_taken = 1;
        } else {
            out_bound(&out, OC_TOKEN_FILE_ORPHAN, 1U, line.token, line.token_length);
        }
    }
    if (!out_finish(&out)) return -1;
    return changed;
}

int oc_token_file_keep(const char *text, size_t length, const char *owner, int keep_legacy,
    char *output, size_t capacity)
{
    token_line line;
    size_t position;
    int changed;
    int have_owner;
    text_out out;
    have_owner = owner != NULL && owner[0] != '\0';
    out_init(&out, output, capacity);
    if (have_owner && !oc_token_binding_valid(owner)) {
        (void)out_finish(&out);
        return -1;
    }
    changed = 0;
    position = 0U;
    while (next_line(text, length, &position, &line)) {
        if (line.kind == LINE_EMPTY) {
            changed = 1;
            continue;
        }
        if ((have_owner && bound_to(&line, owner)) ||
            (keep_legacy && line.kind == LINE_LEGACY)) {
            out_line(&out, &line);
            continue;
        }
        changed = 1;
    }
    if (!out_finish(&out)) return -1;
    return changed;
}

int oc_token_file_merge(const char *text, size_t length, const char *legacy,
    size_t legacy_length, char *output, size_t capacity)
{
    token_line line;
    size_t position;
    int added;
    text_out out;
    out_init(&out, output, capacity);
    position = 0U;
    while (next_line(text, length, &position, &line))
        if (line.kind != LINE_EMPTY) out_line(&out, &line);
    added = 0;
    position = 0U;
    while (next_line(legacy, legacy_length, &position, &line)) {
        if (line.kind == LINE_EMPTY || line.kind == LINE_RETIRED) continue;
        if (seen_in(text, length, &line, NULL) ||
            seen_in(legacy, legacy_length, &line, line.start))
            continue;
        out_line(&out, &line);
        added++;
    }
    if (!out_finish(&out)) return -1;
    return added;
}
