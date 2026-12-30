#ifndef OPENCLAW_OC_SOCKET_AMIGA_H
#define OPENCLAW_OC_SOCKET_AMIGA_H

#include <stddef.h>

typedef enum oc_socket_result {
    OC_SOCKET_OK = 0,
    OC_SOCKET_INVALID_ARGUMENT = 1,
    OC_SOCKET_LIBRARY_UNAVAILABLE = 2,
    OC_SOCKET_CREATE_FAILED = 3,
    OC_SOCKET_RESOLVE_FAILED = 4,
    OC_SOCKET_CONNECT_FAILED = 5,
    OC_SOCKET_IO_FAILED = 6,
    OC_SOCKET_CLOSED = 7,
    OC_SOCKET_CANCELLED = 8,
    OC_SOCKET_TIMEOUT = 9,
    OC_SOCKET_TLS_UNAVAILABLE = 10,
    OC_SOCKET_TLS_HANDSHAKE_FAILED = 11,
    OC_SOCKET_TLS_CERTIFICATE_MISSING = 12,
    OC_SOCKET_TLS_FINGERPRINT_INVALID = 13,
    OC_SOCKET_TLS_FINGERPRINT_MISMATCH = 14,
    /* 0.9.38: the chain does not verify against AmiSSL's CA store or the
     * certificate does not name the host. */
    OC_SOCKET_TLS_CERTIFICATE_UNTRUSTED = 15
} oc_socket_result;

typedef int (*oc_socket_cancel_fn)(void *context);

/*
 * Where a TLS setup's time went (#128), filled only when the caller points
 * oc_amiga_socket.tls_times at one (the online update; every other client
 * leaves it NULL and nothing is measured). Numbers and the negotiated
 * protocol and cipher names only: no host, no certificate, no key.
 * Milliseconds at the AmigaDOS clock's 1/50 s resolution.
 */
typedef struct oc_socket_tls_times {
    unsigned long open_ms;     /* amisslmaster.library and OpenAmiSSLTags */
    unsigned long ctx_ms;      /* SSL_CTX_new and its settings */
    unsigned long ca_ms;       /* SSL_CTX_set_default_verify_paths (CA store) */
    unsigned long setup_ms;    /* SSL_new, SNI, host name, non-blocking */
    unsigned long hs_ms;       /* the handshake loop, all of it */
    unsigned long hs_cpu_ms;   /* of that: inside SSL_connect */
    unsigned long hs_wait_ms;  /* of that: waiting for the peer */
    unsigned long rounds;      /* SSL_connect calls */
    long store_ca;             /* objects in the CA store after loading it, -1 unknown */
    long store_end;            /* after the handshake (lookups load more) */
    int reused;                /* the session was resumed */
    int kept;                  /* #128: AmiSSL and SSL_CTX of an earlier connection (oc_amiga_tls_keep) */
    char version[12];
    char cipher[44];
} oc_socket_tls_times;

/*
 * #128 (only in the online update's copy, built with OC_SOCKET_TLS_KEEP):
 * bsdsocket.library, AmiSSL and one CA-verifying SSL_CTX kept for the
 * connections of one scope the caller owns, on its own stack, in its own
 * task (the update worker's one fetch and its redirects). Never global,
 * never across tasks, jobs or fetches. Only for
 * oc_amiga_socket_enable_tls_verified: every connection still has its own
 * socket, its own SSL, SNI, host name check and a full handshake with the
 * chain checked against the CA store; the context caches no session
 * (SSL_SESS_CACHE_OFF) and a resumed session is refused. Every other
 * client leaves oc_amiga_socket.tls_keep NULL: nothing is kept.
 * Close every socket of the scope before oc_amiga_tls_keep_close.
 */
typedef struct oc_amiga_tls_keep {
    int library_open;   /* bsdsocket.library, held for the scope */
    int master_open;    /* amisslmaster.library */
    int amissl_open;    /* OpenAmiSSLTags with that SocketBase */
    void *tls_context;  /* SSL_CTX: SSL_VERIFY_PEER, CA store, TLS 1.2 minimum */
    unsigned long contexts;  /* contexts made (proof: 1 for a whole scope) */
} oc_amiga_tls_keep;

typedef struct oc_amiga_socket {
    long descriptor;
    int library_open;
    int amissl_open;
    void *tls_context;
    void *tls_session;
    oc_socket_tls_times *tls_times;  /* #128, NULL: not measured */
    oc_amiga_tls_keep *tls_keep;     /* #128, NULL: nothing kept (every client but the update) */
} oc_amiga_socket;

void oc_amiga_socket_init(oc_amiga_socket *socket_state);
#ifdef OC_SOCKET_TLS_KEEP
void oc_amiga_tls_keep_init(oc_amiga_tls_keep *keep);
/* Frees the context, closes AmiSSL, amisslmaster and bsdsocket.library. */
void oc_amiga_tls_keep_close(oc_amiga_tls_keep *keep);
#endif
/*
 * Clears a break signal (SIGBREAKF_CTRL_C, bsdsocket.library's default
 * SBTC_BREAKMASK) pending on the calling task; returns 1 when one was set.
 *
 * bsdsocket.library posts the break signal again after it interrupted a
 * call with EINTR, so the signal stays set when the call returns, and
 * Roadshow's NetShutdown sends it to every task that has the library open.
 * A long-lived worker that never Wait()s for it keeps it forever: every
 * later WaitSelect() of that task, also on a freshly opened library after
 * NetStartup, fails at once with EINTR. Only for worker tasks whose own
 * cancellation is a flag, not the signal (oc_worker_amiga.h).
 */
int oc_amiga_socket_take_break(void);
oc_socket_result oc_amiga_socket_open(oc_amiga_socket *socket_state);
oc_socket_result oc_amiga_socket_connect(oc_amiga_socket *socket_state, const char *host, unsigned int port);
oc_socket_result oc_amiga_socket_connect_cancellable(
    oc_amiga_socket *socket_state,
    const char *host,
    unsigned int port,
    oc_socket_cancel_fn cancelled,
    void *cancel_context);
/* Starts TLS on an already connected socket and verifies the exact SHA-256 pin. */
oc_socket_result oc_amiga_socket_enable_tls(
    oc_amiga_socket *socket_state,
    const char *host,
    const char *fingerprint,
    oc_socket_cancel_fn cancelled,
    void *cancel_context);
/* 0.9.38 (online update, GitHub): TLS with the CA store and host name
 * check instead of a pin; never a fallback to plain text. */
oc_socket_result oc_amiga_socket_enable_tls_verified(
    oc_amiga_socket *socket_state,
    const char *host,
    oc_socket_cancel_fn cancelled,
    void *cancel_context);
oc_socket_result oc_amiga_socket_send_all(oc_amiga_socket *socket_state, const void *data, size_t length);
oc_socket_result oc_amiga_socket_send_all_cancellable(
    oc_amiga_socket *socket_state,
    const void *data,
    size_t length,
    oc_socket_cancel_fn cancelled,
    void *cancel_context);
oc_socket_result oc_amiga_socket_receive(
    oc_amiga_socket *socket_state,
    void *data,
    size_t capacity,
    size_t *received);
oc_socket_result oc_amiga_socket_receive_wait(
    oc_amiga_socket *socket_state,
    void *data,
    size_t capacity,
    size_t *received,
    unsigned int timeout_ms,
    oc_socket_cancel_fn cancelled,
    void *cancel_context);
void oc_amiga_socket_close(oc_amiga_socket *socket_state);

/*
 * Milliseconds of dos.library's DateStamp (a resolution of 20 ms), for
 * deadlines of the calling process: only differences of two values mean
 * anything (they wrap). A change of the system clock (SNTP at start-up)
 * may end a deadline early, never late beyond one wrap (about 49 days).
 */
unsigned long oc_amiga_socket_clock_ms(void);

#endif
