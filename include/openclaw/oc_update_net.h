#ifndef OPENCLAW_OC_UPDATE_NET_H
#define OPENCLAW_OC_UPDATE_NET_H

#include <stddef.h>

#include "openclaw/oc_update_manifest.h"
#include "openclaw/oc_update_prefs.h"

/*
 * Where the online update reads from, and the HTTP rules (0.9.38).
 * Platform-free and host-tested (tests/test_update_net.c); the update
 * worker (src/oc_update_online_amiga.c) does the I/O.
 *
 * Sources:
 *   GITHUB  https://github.com/chklinger/AmiCrab/releases/latest/download/AmiCrab-Update.txt
 *           and the archive from .../releases/download/<tag>/<archive>.
 *           GitHub answers both with redirects; only https redirects to
 *           github.com and GitHub's release download hosts are followed,
 *           at most OC_UPDATE_REDIRECTS_MAX, and the certificate of every
 *           host is verified against AmiSSL's CA store with its name.
 *   HTTP    a configured drawer URL (http:// or https://, e.g. a NAS or
 *           a PC in the LAN); AmiCrab-Update.txt and the archive are read
 *           from that drawer. No redirect is ever followed.
 *   DRAWER  an AmigaDOS drawer (a mounted NAS share, a CD, Work:...),
 *           read with dos.library.
 *
 * Every request is a plain GET with Host, User-Agent, Accept,
 * Accept-Encoding: identity and Connection: close. There is no
 * Authorization, Cookie or other credential header, a URL with user
 * information (user:password@host) is refused, and a Set-Cookie is
 * ignored. The trust is in the signed manifest (oc_update_manifest.h) and
 * the archive's SHA-256 in it, not in the transport.
 */

#define OC_UPDATE_GITHUB_REPO "chklinger/AmiCrab"
#define OC_UPDATE_MANIFEST_NAME "AmiCrab-Update.txt"
#define OC_UPDATE_HOST_MAX 128U
#define OC_UPDATE_LOCATION_MAX 2048U
#define OC_UPDATE_REDIRECTS_MAX 5U
#define OC_UPDATE_HEAD_MAX 8192U
#define OC_UPDATE_REQUEST_MAX (OC_UPDATE_LOCATION_MAX + 512U)

typedef struct oc_update_url {
    int secure;
    char host[OC_UPDATE_HOST_MAX];
    unsigned int port;
    char path[OC_UPDATE_LOCATION_MAX];   /* starts with '/', may hold a query */
} oc_update_url;

/* http[s]://host[:port][/path]; host is a DNS name or IPv4 address. */
int oc_update_url_parse(const char *text, oc_update_url *url);

/* An AmigaDOS drawer: "Volume:" or "Volume:Dir/Sub", printable, no
 * pattern characters, not ending in '/'. */
int oc_update_drawer_valid(const char *drawer);

typedef struct oc_update_location {
    int is_drawer;
    char path[OC_UPDATE_DRAWER_MAX + OC_UPDATE_LABEL_MAX + 2U];   /* DRAWER: the file */
    oc_update_url url;                                            /* GITHUB, HTTP */
} oc_update_location;

typedef enum oc_update_locate_result {
    OC_UPDATE_LOCATE_OK = 0,
    OC_UPDATE_LOCATE_NO_SOURCE = 1,    /* HTTP without URL, DRAWER without drawer */
    OC_UPDATE_LOCATE_BAD_SOURCE = 2,   /* URL or drawer not valid */
    OC_UPDATE_LOCATE_TOO_LONG = 3
} oc_update_locate_result;

/* The manifest (offer NULL) or the archive of offer, from prefs' source. */
oc_update_locate_result oc_update_locate(const oc_update_prefs *prefs, const oc_update_offer *offer,
    oc_update_location *location);

/* A redirect from `from` to `location` (the Location header), hop number
 * `hops` (1 for the first): 1 and *to when it may be followed. Only the
 * GITHUB source follows any, only https, only to the allowed hosts. */
int oc_update_redirect(oc_update_source_kind source, const oc_update_url *from, const char *location,
    unsigned int hops, oc_update_url *to);

/* 1 for github.com and GitHub's release download hosts. */
int oc_update_github_host(const char *host);

/*
 * Time budgets of one request before its answer (#53), in ticks (1/50 s)
 * on a clock that wraps modulo 2^32. Each phase gets its own: the
 * resolve and TCP connect, the TLS handshake, then sending the request.
 * The handshake's budget is the long one, because on a slow 68020/68030
 * checking the chain against the CA store and the key exchange take most
 * of it, and GitHub needs two handshakes per file (the redirect); a
 * silent peer still ends the handshake after the socket layer's own wait
 * limit (OC_SOCKET_TLS_WAIT_MS), long before this one.
 */
#define OC_UPDATE_CONNECT_TICKS (30UL * 50UL)
#define OC_UPDATE_TLS_TICKS (90UL * 50UL)
#define OC_UPDATE_SEND_TICKS (30UL * 50UL)

/* 1 when the tick clock `now` is past `deadline`, also across the wrap of
 * the 32-bit clock (both are taken modulo 2^32). */
int oc_update_deadline_passed(unsigned long now, unsigned long deadline);

/* The request (credential-free, see above); 0 when it does not fit. */
int oc_update_request(char *out, size_t capacity, const oc_update_url *url, const char *user_agent);
/* The same; keep_alive 1 asks for "Connection: keep-alive" instead of
 * "close" (#128, QA only: a redirect to the same host on the same,
 * already verified connection). */
int oc_update_request_ex(char *out, size_t capacity, const oc_update_url *url, const char *user_agent,
    int keep_alive);

typedef enum oc_update_http_status {
    OC_UPDATE_HTTP_MORE = 0,
    OC_UPDATE_HTTP_DONE = 1,
    OC_UPDATE_HTTP_REDIRECT = 2,     /* 301/302/303/307/308 with Location */
    OC_UPDATE_HTTP_REFUSED = 3,      /* another status, an encoding */
    OC_UPDATE_HTTP_TOO_LARGE = 4,    /* longer than the limit */
    OC_UPDATE_HTTP_MALFORMED = 5,
    OC_UPDATE_HTTP_SINK_FAILED = 6
} oc_update_http_status;

/* Receives body bytes; nonzero stops the transfer (SINK_FAILED). */
typedef int (*oc_update_sink)(void *user, const unsigned char *data, size_t length);

typedef struct oc_update_response {
    char head[OC_UPDATE_HEAD_MAX];
    size_t head_length;
    int head_done;
    int status;
    int chunked;
    long content_length;
    char location[OC_UPDATE_LOCATION_MAX];
    unsigned long limit;
    unsigned long received;
    oc_update_sink sink;
    void *sink_user;
    int chunk_state;
    unsigned long chunk_left;
    char chunk_line[24];
    size_t chunk_line_length;
    /* #128 keep-alive (QA only): the caller sets drain_redirect before
     * the first feed; a redirect's body (only with Content-Length or
     * chunked, at most OC_UPDATE_REDIRECT_BODY_MAX) is then read and
     * dropped (never given to the sink) before REDIRECT, so the
     * connection is at the start of the next answer. */
    int drain_redirect;
    int redirect_pending;
    int http11;            /* the status line said HTTP/1.1 */
    int connection_close;  /* a Connection header named "close" */
    int excess;            /* #128 1.0.25+4: bytes past the framed end of the answer came */
} oc_update_response;

#define OC_UPDATE_REDIRECT_BODY_MAX 65536UL

/* #128: 1 when the connection may carry the next request: HTTP/1.1, no
 * "Connection: close", the redirect's body read to its end. */
int oc_update_response_reusable(const oc_update_response *response);
/* #128 1.0.25+4: 1 when the connection may carry a later request after a
 * complete 200: HTTP/1.1, no "Connection: close", the body framed by
 * Content-Length or chunked and read exactly to its end, nothing past it
 * (an answer ended by the server closing the line never is). */
int oc_update_response_reusable_done(const oc_update_response *response);
/* #128: same scheme, host and port (the connection's verified peer). */
int oc_update_same_origin(const oc_update_url *a, const oc_update_url *b);

void oc_update_response_init(oc_update_response *response, unsigned long limit, oc_update_sink sink,
    void *sink_user);
oc_update_http_status oc_update_response_feed(oc_update_response *response, const unsigned char *data,
    size_t length);
/* The connection closed. */
oc_update_http_status oc_update_response_finish(oc_update_response *response);

#endif
