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

typedef struct oc_amiga_socket {
    long descriptor;
    int library_open;
    int amissl_open;
    void *tls_context;
    void *tls_session;
} oc_amiga_socket;

void oc_amiga_socket_init(oc_amiga_socket *socket_state);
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
