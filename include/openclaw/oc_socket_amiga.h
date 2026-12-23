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
    OC_SOCKET_TLS_FINGERPRINT_MISMATCH = 14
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

#endif
