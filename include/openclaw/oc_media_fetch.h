#ifndef OPENCLAW_OC_MEDIA_FETCH_H
#define OPENCLAW_OC_MEDIA_FETCH_H

#include <stddef.h>

/*
 * Loading a history picture from the Gateway (0.9.31). Platform-free and
 * host-tested (tests/test_media_fetch.c); oc_media_amiga.c carries it out
 * on its own connection.
 *
 * The only request AmiCrab makes is the Gateway's own authenticated
 * media route on the configured Gateway (same host, port and TLS pin as
 * the chat):
 *
 *   GET /__openclaw__/assistant-media?source=<media://inbound/ID>
 *       &sessionKey=<the open chat>&messageId=<__openclaw.id> HTTP/1.1
 *   Authorization: Bearer <AmiCrab's paired device token>
 *
 * The Gateway authorizes it like chat.message.get: the picture must belong
 * to that message of that chat. The token travels only in the header,
 * never in the URL or a log; the source and the message id are validated
 * before (oc_chat_media_source_valid, oc_chat_message_id_valid) and every
 * byte outside the unreserved set is percent-encoded. The original is
 * asked for (the route's thumbnail variant answers WebP, which an Amiga
 * cannot decode in reasonable time); only image/png and image/jpeg of at
 * most OC_MEDIA_FETCH_BYTES_MAX are taken. Any status but 200 (a redirect
 * included: it is never followed), another type, a content encoding, or a
 * body above the bound fails, and the message keeps its plain mark.
 */

#define OC_MEDIA_FETCH_ROUTE "/__openclaw__/assistant-media"
/* The largest picture taken (a screenshot is far below; a photo may not be). */
#define OC_MEDIA_FETCH_BYTES_MAX (1024UL * 1024UL)
/* Request line and headers, without the token. */
#define OC_MEDIA_FETCH_REQUEST_CAPACITY 2048U
/* A response head is refused above this. */
#define OC_MEDIA_FETCH_HEAD_MAX 8192U

typedef enum oc_media_fetch_status {
    OC_MEDIA_FETCH_MORE = 0,        /* feed more bytes */
    OC_MEDIA_FETCH_DONE = 1,        /* the whole body is in the buffer */
    OC_MEDIA_FETCH_REFUSED = 2,     /* status, type, encoding or size refused */
    OC_MEDIA_FETCH_MALFORMED = 3    /* not HTTP/1.x as expected */
} oc_media_fetch_status;

typedef enum oc_media_fetch_type {
    OC_MEDIA_FETCH_TYPE_NONE = 0,
    OC_MEDIA_FETCH_TYPE_PNG = 1,
    OC_MEDIA_FETCH_TYPE_JPEG = 2
} oc_media_fetch_type;

/*
 * The request without the Authorization header line, which the caller
 * writes between it and the final blank line (oc_media_fetch_auth_line),
 * so the token never has to be in this buffer. 0 when a value is invalid
 * or the request does not fit.
 */
int oc_media_fetch_request(char *output, size_t capacity, const char *host, unsigned int port,
    int secure, const char *source, const char *session_key, const char *message_id,
    const char *user_agent);

/* "Authorization: Bearer <token>\r\n\r\n" into output; 0 when the token is
 * empty, not printable ASCII, or does not fit. */
int oc_media_fetch_auth_line(char *output, size_t capacity, const char *token);

typedef struct oc_media_fetch_response {
    /* Head parsing. */
    char head[OC_MEDIA_FETCH_HEAD_MAX];
    size_t head_length;
    int head_done;
    int status;
    oc_media_fetch_type type;
    int chunked;
    long content_length;    /* -1 when absent */
    /* Body, into the caller's buffer. */
    unsigned char *body;
    size_t capacity;
    size_t length;
    /* Chunked decoding. */
    int chunk_state;
    unsigned long chunk_left;
    char chunk_line[24];
    size_t chunk_line_length;
} oc_media_fetch_response;

/* body holds capacity (at most OC_MEDIA_FETCH_BYTES_MAX) bytes. */
void oc_media_fetch_response_init(oc_media_fetch_response *response, unsigned char *body,
    size_t capacity);

/* Feeds received bytes. */
oc_media_fetch_status oc_media_fetch_feed(oc_media_fetch_response *response,
    const unsigned char *data, size_t length);

/* The connection ended: DONE when the body is complete (a body without a
 * length ends with the connection), else MALFORMED. */
oc_media_fetch_status oc_media_fetch_finish(oc_media_fetch_response *response);

/* Percent-encodes value (every byte but A-Z a-z 0-9 - . _ ~); 0 when it
 * does not fit. */
int oc_media_fetch_encode(char *output, size_t capacity, const char *value);

/* (#113) 1 when `now` is past `deadline`, both 1/50 s DateStamp counts in
 * 32 bits (days * 4320000 + ...). Compared by their distance modulo 2^32,
 * so a deadline set shortly before the count jumps (about every 994 days,
 * next on 2026-12-30 16:43:46) neither ends at once nor is missed. A
 * deadline more than 2^31 ticks (about 497 days) away is outside its use. */
int oc_media_fetch_deadline_passed(unsigned long now, unsigned long deadline);

#endif
