#include <limits.h>
#include <errno.h>
#include <string.h>

#include <dos/dos.h>
#include <exec/libraries.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/socket.h>
#include <proto/amissl.h>
#include <proto/amisslmaster.h>
#include <libraries/amissl.h>
#include <libraries/amisslmaster.h>
#include <amissl/amissl.h>
#include <openssl/evp.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <sys/socket.h>
#include <sys/errno.h>
#include <sys/filio.h>
#include <netinet/in.h>
#include <netdb.h>

#include "openclaw/oc_socket_amiga.h"
#include "openclaw/oc_tls.h"

struct Library *SocketBase = NULL;
struct Library *AmiSSLMasterBase = NULL;
struct Library *AmiSSLBase = NULL;
struct Library *AmiSSLExtBase = NULL;

/*
 * AmiSSL's errno (AmiSSL_ErrNoPtr), one per copy of this layer (#61): the
 * four copies run in four tasks, and the C library's `errno` is a single
 * program-wide variable, so one task's socket error could otherwise be read
 * (or overwritten) by another's handshake. Static, so each translation unit
 * that includes this file has its own.
 */
static int oc_socket_amissl_errno = 0;

/*
 * How long a TLS handshake may wait for the peer in total (#61): measured
 * around each wait, so a round whose data is already there costs what it
 * takes instead of a full slice. The CPU time of SSL_connect itself (the
 * certificate and key exchange work, many seconds on a 68030) is not
 * charged here; the caller's predicate bounds the handshake as a whole.
 */
#ifndef OC_SOCKET_TLS_WAIT_MS
#define OC_SOCKET_TLS_WAIT_MS 15000U
#endif
/* Backstop against a socket that keeps reporting readiness while the
 * handshake never moves on; far above the rounds of any real handshake. */
#ifndef OC_SOCKET_TLS_ROUNDS_MAX
#define OC_SOCKET_TLS_ROUNDS_MAX 4000U
#endif
#define OC_SOCKET_TLS_SLICE_MS 100U

void oc_amiga_socket_init(oc_amiga_socket *socket_state)
{
    if (socket_state == NULL) return;
    socket_state->descriptor = -1L;
    socket_state->library_open = 0;
    socket_state->amissl_open = 0;
    socket_state->tls_context = NULL;
    socket_state->tls_session = NULL;
    socket_state->tls_times = NULL;
    socket_state->tls_keep = NULL;
}

#ifdef OC_SOCKET_TLS_KEEP
void oc_amiga_tls_keep_init(oc_amiga_tls_keep *keep)
{
    if (keep == NULL) return;
    memset(keep, 0, sizeof(*keep));
}

void oc_amiga_tls_keep_close(oc_amiga_tls_keep *keep)
{
    if (keep == NULL) return;
    if (keep->tls_context != NULL) {
        SSL_CTX_free((SSL_CTX *)keep->tls_context);
        keep->tls_context = NULL;
    }
    if (keep->amissl_open) {
        CloseAmiSSL();
        keep->amissl_open = 0;
        AmiSSLBase = NULL;
        AmiSSLExtBase = NULL;
    }
    if (keep->master_open) {
        if (AmiSSLMasterBase != NULL) CloseLibrary(AmiSSLMasterBase);
        AmiSSLMasterBase = NULL;
        keep->master_open = 0;
    }
    if (keep->library_open) {
        if (SocketBase != NULL) CloseLibrary(SocketBase);
        SocketBase = NULL;
        keep->library_open = 0;
    }
}
#endif

/* #128: end - start, modulo 2^32; a clock set back counts as 0. */
static unsigned long tls_spent(unsigned long start, unsigned long end)
{
    unsigned long spent;
    spent = (end - start) & 0xFFFFFFFFUL;
    return spent >= 0x80000000UL ? 0UL : spent;
}

/* #128: objects in the context's CA store, -1 when there is none. */
static long tls_store_count(SSL_CTX *context)
{
    X509_STORE *store;
    STACK_OF(X509_OBJECT) *objects;
    store = SSL_CTX_get_cert_store(context);
    if (store == NULL) return -1L;
    objects = X509_STORE_get0_objects(store);
    if (objects == NULL) return -1L;
    return (long)OPENSSL_sk_num((const OPENSSL_STACK *)objects);
}

static void tls_name(char *out, size_t capacity, const char *name)
{
    size_t i;
    if (name == NULL) name = "-";
    for (i = 0U; name[i] != '\0' && i + 1U < capacity; i++)
        out[i] = (name[i] > ' ' && name[i] < 0x7f) ? name[i] : '?';
    out[i] = '\0';
}

/* #128: after the handshake, when measured: what was negotiated. */
static void tls_note_result(oc_amiga_socket *socket_state, SSL_CTX *context, SSL *session)
{
    oc_socket_tls_times *times;
    const SSL_CIPHER *cipher;
    times = socket_state->tls_times;
    if (times == NULL) return;
    times->store_end = tls_store_count(context);
    times->reused = SSL_session_reused(session) ? 1 : 0;
    tls_name(times->version, sizeof(times->version), SSL_get_version(session));
    cipher = SSL_get_current_cipher(session);
    tls_name(times->cipher, sizeof(times->cipher), cipher != NULL ? SSL_CIPHER_get_name(cipher) : NULL);
}

int oc_amiga_socket_take_break(void)
{
    return (SetSignal(0UL, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C) != 0UL;
}

static oc_socket_result set_nonblocking(oc_amiga_socket *socket_state, long enabled)
{
    return IoctlSocket(socket_state->descriptor, FIONBIO, (APTR)&enabled) < 0L
        ? OC_SOCKET_IO_FAILED : OC_SOCKET_OK;
}

static oc_socket_result wait_socket(
    oc_amiga_socket *socket_state,
    int want_write,
    unsigned int timeout_ms,
    oc_socket_cancel_fn cancelled,
    void *cancel_context)
{
    unsigned int waited_ms;
    waited_ms = 0U;
    while (waited_ms < timeout_ms) {
        fd_set read_set;
        fd_set write_set;
        struct timeval timeout;
        unsigned int slice_ms;
        long selected;
        if (cancelled != NULL && cancelled(cancel_context)) return OC_SOCKET_CANCELLED;
        slice_ms = timeout_ms - waited_ms;
        if (slice_ms > 100U) slice_ms = 100U;
        FD_ZERO(&read_set);
        FD_ZERO(&write_set);
        if (want_write) FD_SET(socket_state->descriptor, &write_set);
        else FD_SET(socket_state->descriptor, &read_set);
        timeout.tv_secs = 0L;
        timeout.tv_micro = (long)slice_ms * 1000L;
        selected = WaitSelect(socket_state->descriptor + 1L,
            want_write ? NULL : &read_set, want_write ? &write_set : NULL,
            NULL, &timeout, NULL);
        if (selected < 0L) return OC_SOCKET_IO_FAILED;
        if (selected > 0L) return OC_SOCKET_OK;
        waited_ms += slice_ms;
    }
    return OC_SOCKET_TIMEOUT;
}

oc_socket_result oc_amiga_socket_open(oc_amiga_socket *socket_state)
{
#ifdef OC_SOCKET_TLS_KEEP
    /* #128: the library belongs to the keep; only the socket is this one's. */
    if (socket_state != NULL && socket_state->tls_keep != NULL) {
        oc_amiga_tls_keep *keep;
        keep = socket_state->tls_keep;
        if (socket_state->library_open || socket_state->descriptor >= 0L ||
            (keep->library_open ? SocketBase == NULL : SocketBase != NULL))
            return OC_SOCKET_INVALID_ARGUMENT;
        if (!keep->library_open) {
            SocketBase = OpenLibrary("bsdsocket.library", 4UL);
            if (SocketBase == NULL) return OC_SOCKET_LIBRARY_UNAVAILABLE;
            keep->library_open = 1;
        }
        socket_state->descriptor = socket(AF_INET, SOCK_STREAM, 0);
        return socket_state->descriptor < 0L ? OC_SOCKET_CREATE_FAILED : OC_SOCKET_OK;
    }
#endif
    if (socket_state == NULL || socket_state->library_open || socket_state->descriptor >= 0L || SocketBase != NULL)
        return OC_SOCKET_INVALID_ARGUMENT;
    SocketBase = OpenLibrary("bsdsocket.library", 4UL);
    if (SocketBase == NULL) return OC_SOCKET_LIBRARY_UNAVAILABLE;
    socket_state->library_open = 1;
    socket_state->descriptor = socket(AF_INET, SOCK_STREAM, 0);
    if (socket_state->descriptor < 0L) {
        CloseLibrary(SocketBase);
        SocketBase = NULL;
        socket_state->library_open = 0;
        return OC_SOCKET_CREATE_FAILED;
    }
    return OC_SOCKET_OK;
}

oc_socket_result oc_amiga_socket_connect_cancellable(
    oc_amiga_socket *socket_state,
    const char *host,
    unsigned int port,
    oc_socket_cancel_fn cancelled,
    void *cancel_context)
{
    struct sockaddr_in address;
    struct hostent *resolved;
    fd_set write_set;
    struct timeval timeout;
    unsigned int waited_ms;
    long nonblocking;
    long connect_result;
    long socket_error;
    socklen_t error_length;
    if (socket_state == NULL || socket_state->descriptor < 0L || host == NULL || host[0] == '\0' ||
        port == 0U || port > 65535U) return OC_SOCKET_INVALID_ARGUMENT;
    if (cancelled != NULL && cancelled(cancel_context)) return OC_SOCKET_CANCELLED;
    memset(&address, 0, sizeof(address));
    address.sin_len = (unsigned char)sizeof(address);
    address.sin_family = AF_INET;
    address.sin_port = htons((unsigned short)port);
    address.sin_addr.s_addr = inet_addr((char *)host);
    if (address.sin_addr.s_addr == INADDR_NONE) {
        resolved = gethostbyname((char *)host);
        /* gethostbyname cannot be cancelled from here (#61); bsdsocket.library
         * ends it early only on its break mask, by default CTRL-C, which is
         * the worker cancel signal. A cancel made meanwhile wins over the
         * answer, also over a failed one. */
        if (cancelled != NULL && cancelled(cancel_context)) return OC_SOCKET_CANCELLED;
        if (resolved == NULL || resolved->h_addr_list == NULL || resolved->h_addr_list[0] == NULL ||
            resolved->h_length != (long)sizeof(address.sin_addr)) return OC_SOCKET_RESOLVE_FAILED;
        memcpy(&address.sin_addr, resolved->h_addr_list[0], sizeof(address.sin_addr));
    }
    nonblocking = 1L;
    if (IoctlSocket(socket_state->descriptor, FIONBIO, (APTR)&nonblocking) < 0L) return OC_SOCKET_CONNECT_FAILED;
    connect_result = connect(socket_state->descriptor, (struct sockaddr *)&address, (long)sizeof(address));
    if (connect_result < 0L) {
        long socket_errno;
        socket_errno = Errno();
        if (socket_errno != EINPROGRESS && socket_errno != EWOULDBLOCK) {
            nonblocking = 0L;
            IoctlSocket(socket_state->descriptor, FIONBIO, (APTR)&nonblocking);
            return OC_SOCKET_CONNECT_FAILED;
        }
        FD_ZERO(&write_set);
        FD_SET(socket_state->descriptor, &write_set);
        waited_ms = 0U;
        while (waited_ms < 10000U) {
            long selected;
            if (cancelled != NULL && cancelled(cancel_context)) {
                nonblocking = 0L;
                IoctlSocket(socket_state->descriptor, FIONBIO, (APTR)&nonblocking);
                return OC_SOCKET_CANCELLED;
            }
            FD_ZERO(&write_set);
            FD_SET(socket_state->descriptor, &write_set);
            timeout.tv_secs = 0L;
            timeout.tv_micro = 100000L;
            selected = WaitSelect(socket_state->descriptor + 1L, NULL, &write_set, NULL, &timeout, NULL);
            if (selected < 0L) {
                nonblocking = 0L;
                IoctlSocket(socket_state->descriptor, FIONBIO, (APTR)&nonblocking);
                return OC_SOCKET_CONNECT_FAILED;
            }
            if (selected > 0L && FD_ISSET(socket_state->descriptor, &write_set)) break;
            waited_ms += 100U;
        }
        if (waited_ms >= 10000U) {
            nonblocking = 0L;
            IoctlSocket(socket_state->descriptor, FIONBIO, (APTR)&nonblocking);
            return OC_SOCKET_TIMEOUT;
        }
        socket_error = 0L;
        error_length = (socklen_t)sizeof(socket_error);
        if (getsockopt(socket_state->descriptor, SOL_SOCKET, SO_ERROR, &socket_error, &error_length) < 0L || socket_error != 0L) {
            nonblocking = 0L;
            IoctlSocket(socket_state->descriptor, FIONBIO, (APTR)&nonblocking);
            return OC_SOCKET_CONNECT_FAILED;
        }
    }
    nonblocking = 0L;
    if (IoctlSocket(socket_state->descriptor, FIONBIO, (APTR)&nonblocking) < 0L) return OC_SOCKET_CONNECT_FAILED;
    return OC_SOCKET_OK;
}

oc_socket_result oc_amiga_socket_connect(oc_amiga_socket *socket_state, const char *host, unsigned int port)
{
    return oc_amiga_socket_connect_cancellable(socket_state, host, port, NULL, NULL);
}

#ifdef OC_SOCKET_TLS_KEEP
/*
 * #128: the keep's context, made once per scope like the fresh path's
 * CA-verifying one (SSL_VERIFY_PEER, AmiSSL's CA store, TLS 1.2 at least)
 * and without a session cache. AmiSSL is opened with the keep's SocketBase.
 */
static oc_socket_result tls_keep_context(
    oc_amiga_socket *socket_state,
    oc_socket_tls_times *times,
    unsigned long mark,
    SSL_CTX **out)
{
    oc_amiga_tls_keep *keep;
    SSL_CTX *context;
    int loaded;
    keep = socket_state->tls_keep;
    if (socket_state->tls_session != NULL || socket_state->tls_context != NULL || socket_state->amissl_open)
        return OC_SOCKET_INVALID_ARGUMENT;
    if (keep->tls_context != NULL) {
        if (times != NULL) times->kept = 1;
        *out = (SSL_CTX *)keep->tls_context;
        return OC_SOCKET_OK;
    }
    if (!keep->library_open || SocketBase == NULL) return OC_SOCKET_INVALID_ARGUMENT;
    if (!keep->amissl_open) {
        if (!keep->master_open) {
            if (AmiSSLMasterBase != NULL) return OC_SOCKET_INVALID_ARGUMENT;
            AmiSSLMasterBase = OpenLibrary("amisslmaster.library", AMISSLMASTER_MIN_VERSION);
            if (AmiSSLMasterBase == NULL) return OC_SOCKET_TLS_UNAVAILABLE;
            keep->master_open = 1;
        }
        if (OpenAmiSSLTags(AMISSL_CURRENT_VERSION,
                AmiSSL_UsesOpenSSLStructs, FALSE,
                AmiSSL_GetAmiSSLBase, &AmiSSLBase,
                AmiSSL_GetAmiSSLExtBase, &AmiSSLExtBase,
                AmiSSL_SocketBase, SocketBase,
                AmiSSL_ErrNoPtr, &oc_socket_amissl_errno,
                TAG_DONE) != 0) {
            CloseLibrary(AmiSSLMasterBase);
            AmiSSLMasterBase = NULL;
            keep->master_open = 0;
            AmiSSLBase = NULL;
            AmiSSLExtBase = NULL;
            return OC_SOCKET_TLS_UNAVAILABLE;
        }
        keep->amissl_open = 1;
    }
    if (times != NULL) {
        times->open_ms = tls_spent(mark, oc_amiga_socket_clock_ms());
        mark = oc_amiga_socket_clock_ms();
    }
    context = SSL_CTX_new(TLS_client_method());
    if (context == NULL) return OC_SOCKET_TLS_HANDSHAKE_FAILED;
    SSL_CTX_set_verify(context, SSL_VERIFY_PEER, NULL);
    /* Nothing of one connection's session is offered to the next. */
    (void)SSL_CTX_set_session_cache_mode(context, SSL_SESS_CACHE_OFF);
    if (times != NULL) {
        times->ctx_ms = tls_spent(mark, oc_amiga_socket_clock_ms());
        mark = oc_amiga_socket_clock_ms();
    }
    loaded = SSL_CTX_set_default_verify_paths(context);
    if (times != NULL) {
        times->ca_ms = tls_spent(mark, oc_amiga_socket_clock_ms());
        times->store_ca = tls_store_count(context);
    }
    if (loaded != 1) {
        SSL_CTX_free(context);
        return OC_SOCKET_TLS_CERTIFICATE_UNTRUSTED;
    }
    if (SSL_CTX_set_min_proto_version(context, TLS1_2_VERSION) != 1) {
        SSL_CTX_free(context);
        return OC_SOCKET_TLS_HANDSHAKE_FAILED;
    }
    keep->tls_context = context;
    keep->contexts++;
    *out = context;
    return OC_SOCKET_OK;
}
#endif

/*
 * The TLS handshake on a connected socket. verify_peer 0: no CA check (the
 * caller compares the exact certificate pin afterwards); 1 (0.9.38, the
 * online update's GitHub source): the chain must verify against AmiSSL's
 * CA store and the certificate must name `host`.
 */
static oc_socket_result tls_handshake(
    oc_amiga_socket *socket_state,
    const char *host,
    int verify_peer,
    oc_socket_cancel_fn cancelled,
    void *cancel_context)
{
    SSL_CTX *context;
    SSL *session;
    unsigned int waited_ms;
    unsigned int rounds;
    long blocking;
    int connected;
    oc_socket_tls_times *times;
    unsigned long mark;
    times = socket_state->tls_times;
    if (times != NULL) {
        memset(times, 0, sizeof(*times));
        times->store_ca = -1L;
        times->store_end = -1L;
    }
    mark = oc_amiga_socket_clock_ms();
#ifdef OC_SOCKET_TLS_KEEP
    if (socket_state->tls_keep != NULL) {
        oc_socket_result kept;
        /* Kept only for the CA-verified path; a pinned one stays as it is. */
        if (!verify_peer) return OC_SOCKET_INVALID_ARGUMENT;
        kept = tls_keep_context(socket_state, times, mark, &context);
        if (kept != OC_SOCKET_OK) return kept;
    } else
#endif
    {
    AmiSSLMasterBase = OpenLibrary("amisslmaster.library", AMISSLMASTER_MIN_VERSION);
    if (AmiSSLMasterBase == NULL) return OC_SOCKET_TLS_UNAVAILABLE;
    if (OpenAmiSSLTags(AMISSL_CURRENT_VERSION,
            AmiSSL_UsesOpenSSLStructs, FALSE,
            AmiSSL_GetAmiSSLBase, &AmiSSLBase,
            AmiSSL_GetAmiSSLExtBase, &AmiSSLExtBase,
            AmiSSL_SocketBase, SocketBase,
            AmiSSL_ErrNoPtr, &oc_socket_amissl_errno,
            TAG_DONE) != 0) {
        CloseLibrary(AmiSSLMasterBase);
        AmiSSLMasterBase = NULL;
        AmiSSLBase = NULL;
        AmiSSLExtBase = NULL;
        return OC_SOCKET_TLS_UNAVAILABLE;
    }
    socket_state->amissl_open = 1;
    if (times != NULL) {
        times->open_ms = tls_spent(mark, oc_amiga_socket_clock_ms());
        mark = oc_amiga_socket_clock_ms();
    }
    context = SSL_CTX_new(TLS_client_method());
    if (context == NULL) return OC_SOCKET_TLS_HANDSHAKE_FAILED;
    socket_state->tls_context = context;
    if (verify_peer) {
        int loaded;
        /* AmiSSL's own CA store (AmiSSL:Certs); an empty store fails. */
        SSL_CTX_set_verify(context, SSL_VERIFY_PEER, NULL);
        if (times != NULL) {
            times->ctx_ms = tls_spent(mark, oc_amiga_socket_clock_ms());
            mark = oc_amiga_socket_clock_ms();
        }
        loaded = SSL_CTX_set_default_verify_paths(context);
        if (times != NULL) {
            times->ca_ms = tls_spent(mark, oc_amiga_socket_clock_ms());
            times->store_ca = tls_store_count(context);
        }
        if (loaded != 1) return OC_SOCKET_TLS_CERTIFICATE_UNTRUSTED;
    } else {
        /* Trust comes from the exact certificate pin, not from a CA store; the
         * handshake still proves possession of the pinned certificate's key. */
        SSL_CTX_set_verify(context, SSL_VERIFY_NONE, NULL);
    }
    if (SSL_CTX_set_min_proto_version(context, TLS1_2_VERSION) != 1)
        return OC_SOCKET_TLS_HANDSHAKE_FAILED;
    }
    mark = oc_amiga_socket_clock_ms();
    session = SSL_new(context);
    if (session == NULL) return OC_SOCKET_TLS_HANDSHAKE_FAILED;
    socket_state->tls_session = session;
    if (SSL_set_fd(session, (int)socket_state->descriptor) != 1 ||
        SSL_set_tlsext_host_name(session, host) != 1)
        return OC_SOCKET_TLS_HANDSHAKE_FAILED;
    if (verify_peer && SSL_set1_host(session, host) != 1) return OC_SOCKET_TLS_HANDSHAKE_FAILED;
    if (set_nonblocking(socket_state, 1L) != OC_SOCKET_OK)
        return OC_SOCKET_TLS_HANDSHAKE_FAILED;
    connected = 0;
    waited_ms = 0U;
    rounds = 0U;
    if (times != NULL) {
        times->setup_ms = tls_spent(mark, oc_amiga_socket_clock_ms());
        mark = oc_amiga_socket_clock_ms();
    }
    while (waited_ms < OC_SOCKET_TLS_WAIT_MS && rounds < OC_SOCKET_TLS_ROUNDS_MAX) {
        int result;
        int ssl_error;
        oc_socket_result waited;
        unsigned long before;
        unsigned long spent;
        rounds++;
        if (cancelled != NULL && cancelled(cancel_context)) {
            (void)set_nonblocking(socket_state, 0L);
            return OC_SOCKET_CANCELLED;
        }
        before = oc_amiga_socket_clock_ms();
        result = SSL_connect(session);
        if (times != NULL) {
            times->hs_cpu_ms += tls_spent(before, oc_amiga_socket_clock_ms());
            times->rounds++;
        }
        if (result == 1) { connected = 1; break; }
        ssl_error = SSL_get_error(session, result);
        if (ssl_error != SSL_ERROR_WANT_READ && ssl_error != SSL_ERROR_WANT_WRITE) break;
        before = oc_amiga_socket_clock_ms();
        waited = wait_socket(socket_state, ssl_error == SSL_ERROR_WANT_WRITE,
            OC_SOCKET_TLS_SLICE_MS, cancelled, cancel_context);
        if (waited == OC_SOCKET_CANCELLED) {
            (void)set_nonblocking(socket_state, 0L);
            return waited;
        }
        if (waited != OC_SOCKET_OK && waited != OC_SOCKET_TIMEOUT) break;
        spent = oc_amiga_socket_clock_ms() - before;
        /* A slice that ran out waited all of it; a clock set meanwhile (a
         * step back reads as a huge difference) counts as one slice. */
        if (times != NULL) times->hs_wait_ms += tls_spent(before, oc_amiga_socket_clock_ms());
        if (waited == OC_SOCKET_TIMEOUT || spent > (unsigned long)OC_SOCKET_TLS_SLICE_MS)
            spent = (unsigned long)OC_SOCKET_TLS_SLICE_MS;
        waited_ms += (unsigned int)spent;
    }
    if (times != NULL) {
        times->hs_ms = tls_spent(mark, oc_amiga_socket_clock_ms());
        tls_note_result(socket_state, context, session);
    }
    blocking = 0L;
    if (set_nonblocking(socket_state, blocking) != OC_SOCKET_OK) return OC_SOCKET_IO_FAILED;
    if (!connected) {
        if (verify_peer && SSL_get_verify_result(session) != X509_V_OK) return OC_SOCKET_TLS_CERTIFICATE_UNTRUSTED;
        return OC_SOCKET_TLS_HANDSHAKE_FAILED;
    }
#ifdef OC_SOCKET_TLS_KEEP
    /* A kept context never resumes: every connection's chain is checked. */
    if (socket_state->tls_keep != NULL && SSL_session_reused(session)) return OC_SOCKET_TLS_HANDSHAKE_FAILED;
#endif
    if (verify_peer && SSL_get_verify_result(session) != X509_V_OK) return OC_SOCKET_TLS_CERTIFICATE_UNTRUSTED;
    return OC_SOCKET_OK;
}

oc_socket_result oc_amiga_socket_enable_tls(
    oc_amiga_socket *socket_state,
    const char *host,
    const char *fingerprint,
    oc_socket_cancel_fn cancelled,
    void *cancel_context)
{
    unsigned char expected[OC_TLS_SHA256_BYTES];
    unsigned char actual[EVP_MAX_MD_SIZE];
    unsigned int actual_length;
    X509 *certificate;
    oc_socket_result result;
    int ok;
    if (socket_state == NULL || socket_state->descriptor < 0L || host == NULL ||
        host[0] == '\0' || socket_state->amissl_open ||
        !oc_tls_fingerprint_parse(fingerprint, expected))
        return OC_SOCKET_TLS_FINGERPRINT_INVALID;
    result = tls_handshake(socket_state, host, 0, cancelled, cancel_context);
    if (result != OC_SOCKET_OK) return result;
    certificate = SSL_get1_peer_certificate((SSL *)socket_state->tls_session);
    if (certificate == NULL) return OC_SOCKET_TLS_CERTIFICATE_MISSING;
    actual_length = 0U;
    ok = X509_digest(certificate, EVP_sha256(), actual, &actual_length) == 1;
    X509_free(certificate);
    if (!ok || actual_length != OC_TLS_SHA256_BYTES)
        return OC_SOCKET_TLS_CERTIFICATE_MISSING;
    if (memcmp(actual, expected, OC_TLS_SHA256_BYTES) != 0)
        return OC_SOCKET_TLS_FINGERPRINT_MISMATCH;
    return OC_SOCKET_OK;
}

oc_socket_result oc_amiga_socket_enable_tls_verified(
    oc_amiga_socket *socket_state,
    const char *host,
    oc_socket_cancel_fn cancelled,
    void *cancel_context)
{
    if (socket_state == NULL || socket_state->descriptor < 0L || host == NULL || host[0] == '\0' ||
        socket_state->amissl_open)
        return OC_SOCKET_INVALID_ARGUMENT;
    return tls_handshake(socket_state, host, 1, cancelled, cancel_context);
}

static oc_socket_result tls_send_all(
    oc_amiga_socket *socket_state,
    const unsigned char *bytes,
    size_t length,
    oc_socket_cancel_fn cancelled,
    void *cancel_context)
{
    SSL *session;
    size_t sent;
    int cancellable;
    session = (SSL *)socket_state->tls_session;
    sent = 0U;
    cancellable = cancelled != NULL;
    if (cancellable && set_nonblocking(socket_state, 1L) != OC_SOCKET_OK)
        return OC_SOCKET_IO_FAILED;
    while (sent < length) {
        size_t piece;
        int result;
        int ssl_error;
        piece = length - sent;
        if (piece > 16384U) piece = 16384U;
        if (cancelled != NULL && cancelled(cancel_context)) {
            (void)set_nonblocking(socket_state, 0L);
            return OC_SOCKET_CANCELLED;
        }
        result = SSL_write(session, bytes + sent, (int)piece);
        if (result > 0) { sent += (size_t)result; continue; }
        ssl_error = SSL_get_error(session, result);
        if (cancellable && (ssl_error == SSL_ERROR_WANT_READ ||
                ssl_error == SSL_ERROR_WANT_WRITE)) {
            oc_socket_result waited;
            waited = wait_socket(socket_state, ssl_error == SSL_ERROR_WANT_WRITE,
                100U, cancelled, cancel_context);
            if (waited == OC_SOCKET_OK || waited == OC_SOCKET_TIMEOUT) continue;
            (void)set_nonblocking(socket_state, 0L);
            return waited;
        }
        if (cancellable) (void)set_nonblocking(socket_state, 0L);
        return ssl_error == SSL_ERROR_ZERO_RETURN ? OC_SOCKET_CLOSED : OC_SOCKET_IO_FAILED;
    }
    if (cancellable && set_nonblocking(socket_state, 0L) != OC_SOCKET_OK)
        return OC_SOCKET_IO_FAILED;
    return OC_SOCKET_OK;
}

oc_socket_result oc_amiga_socket_send_all(oc_amiga_socket *socket_state, const void *data, size_t length)
{
    const unsigned char *bytes;
    size_t sent;
    if (socket_state == NULL || socket_state->descriptor < 0L || (data == NULL && length != 0U))
        return OC_SOCKET_INVALID_ARGUMENT;
    bytes = (const unsigned char *)data;
    if (socket_state->tls_session != NULL)
        return tls_send_all(socket_state, bytes, length, NULL, NULL);
    sent = 0U;
    while (sent < length) {
        size_t remaining;
        long result;
        remaining = length - sent;
        if (remaining > (size_t)LONG_MAX) remaining = (size_t)LONG_MAX;
        result = send(socket_state->descriptor, (void *)(bytes + sent), (long)remaining, 0L);
        if (result <= 0L) return result == 0L ? OC_SOCKET_CLOSED : OC_SOCKET_IO_FAILED;
        sent += (size_t)result;
    }
    return OC_SOCKET_OK;
}

oc_socket_result oc_amiga_socket_send_all_cancellable(
    oc_amiga_socket *socket_state,
    const void *data,
    size_t length,
    oc_socket_cancel_fn cancelled,
    void *cancel_context)
{
    const unsigned char *bytes;
    size_t sent;
    long nonblocking;
    if (socket_state == NULL || socket_state->descriptor < 0L || (data == NULL && length != 0U))
        return OC_SOCKET_INVALID_ARGUMENT;
    bytes = (const unsigned char *)data;
    if (socket_state->tls_session != NULL)
        return tls_send_all(socket_state, bytes, length, cancelled, cancel_context);
    sent = 0U;
    nonblocking = 1L;
    if (IoctlSocket(socket_state->descriptor, FIONBIO, (APTR)&nonblocking) < 0L) return OC_SOCKET_IO_FAILED;
    while (sent < length) {
        fd_set write_set;
        struct timeval timeout;
        size_t remaining;
        long result;
        if (cancelled != NULL && cancelled(cancel_context)) {
            nonblocking = 0L;
            IoctlSocket(socket_state->descriptor, FIONBIO, (APTR)&nonblocking);
            return OC_SOCKET_CANCELLED;
        }
        FD_ZERO(&write_set);
        FD_SET(socket_state->descriptor, &write_set);
        timeout.tv_secs = 0L;
        timeout.tv_micro = 100000L;
        result = WaitSelect(socket_state->descriptor + 1L, NULL, &write_set, NULL, &timeout, NULL);
        if (result < 0L) {
            nonblocking = 0L;
            IoctlSocket(socket_state->descriptor, FIONBIO, (APTR)&nonblocking);
            return OC_SOCKET_IO_FAILED;
        }
        if (result == 0L) continue;
        remaining = length - sent;
        if (remaining > 4096U) remaining = 4096U;
        result = send(socket_state->descriptor, (void *)(bytes + sent), (long)remaining, 0L);
        if (result < 0L) {
            long socket_errno;
            socket_errno = Errno();
            if (socket_errno == EWOULDBLOCK) continue;
            nonblocking = 0L;
            IoctlSocket(socket_state->descriptor, FIONBIO, (APTR)&nonblocking);
            return OC_SOCKET_IO_FAILED;
        }
        if (result == 0L) {
            nonblocking = 0L;
            IoctlSocket(socket_state->descriptor, FIONBIO, (APTR)&nonblocking);
            return OC_SOCKET_CLOSED;
        }
        sent += (size_t)result;
    }
    nonblocking = 0L;
    if (IoctlSocket(socket_state->descriptor, FIONBIO, (APTR)&nonblocking) < 0L) return OC_SOCKET_IO_FAILED;
    return OC_SOCKET_OK;
}

oc_socket_result oc_amiga_socket_receive(
    oc_amiga_socket *socket_state,
    void *data,
    size_t capacity,
    size_t *received)
{
    long result;
    if (socket_state == NULL || socket_state->descriptor < 0L || data == NULL || capacity == 0U ||
        received == NULL) return OC_SOCKET_INVALID_ARGUMENT;
    if (capacity > (size_t)LONG_MAX) capacity = (size_t)LONG_MAX;
    if (socket_state->tls_session != NULL) {
        int ssl_result;
        int ssl_error;
        if (capacity > 32767U) capacity = 32767U;
        ssl_result = SSL_read((SSL *)socket_state->tls_session, data, (int)capacity);
        if (ssl_result > 0) { *received = (size_t)ssl_result; return OC_SOCKET_OK; }
        ssl_error = SSL_get_error((SSL *)socket_state->tls_session, ssl_result);
        *received = 0U;
        return ssl_error == SSL_ERROR_ZERO_RETURN ? OC_SOCKET_CLOSED : OC_SOCKET_IO_FAILED;
    }
    result = recv(socket_state->descriptor, data, (long)capacity, 0L);
    if (result < 0L) return OC_SOCKET_IO_FAILED;
    if (result == 0L) { *received = 0U; return OC_SOCKET_CLOSED; }
    *received = (size_t)result;
    return OC_SOCKET_OK;
}

oc_socket_result oc_amiga_socket_receive_wait(
    oc_amiga_socket *socket_state,
    void *data,
    size_t capacity,
    size_t *received,
    unsigned int timeout_ms,
    oc_socket_cancel_fn cancelled,
    void *cancel_context)
{
    unsigned int waited_ms;
    if (socket_state == NULL || socket_state->descriptor < 0L || data == NULL || capacity == 0U ||
        received == NULL || timeout_ms == 0U) return OC_SOCKET_INVALID_ARGUMENT;
    if (socket_state->tls_session != NULL) {
        SSL *session;
        unsigned int waited;
        int want_write;
        session = (SSL *)socket_state->tls_session;
        waited = 0U;
        want_write = 0;
        if (set_nonblocking(socket_state, 1L) != OC_SOCKET_OK) return OC_SOCKET_IO_FAILED;
        while (waited < timeout_ms) {
            oc_socket_result ready;
            int result;
            int ssl_error;
            unsigned int slice;
            if (cancelled != NULL && cancelled(cancel_context)) {
                (void)set_nonblocking(socket_state, 0L);
                return OC_SOCKET_CANCELLED;
            }
            if (SSL_pending(session) == 0) {
                slice = timeout_ms - waited;
                if (slice > 100U) slice = 100U;
                ready = wait_socket(socket_state, want_write, slice,
                    cancelled, cancel_context);
                if (ready == OC_SOCKET_CANCELLED || ready == OC_SOCKET_IO_FAILED) {
                    (void)set_nonblocking(socket_state, 0L);
                    return ready;
                }
                if (ready == OC_SOCKET_TIMEOUT) { waited += slice; continue; }
            }
            if (capacity > 32767U) capacity = 32767U;
            result = SSL_read(session, data, (int)capacity);
            if (result > 0) {
                *received = (size_t)result;
                if (set_nonblocking(socket_state, 0L) != OC_SOCKET_OK)
                    return OC_SOCKET_IO_FAILED;
                return OC_SOCKET_OK;
            }
            ssl_error = SSL_get_error(session, result);
            if (ssl_error == SSL_ERROR_ZERO_RETURN) {
                *received = 0U;
                (void)set_nonblocking(socket_state, 0L);
                return OC_SOCKET_CLOSED;
            }
            if (ssl_error != SSL_ERROR_WANT_READ && ssl_error != SSL_ERROR_WANT_WRITE) {
                (void)set_nonblocking(socket_state, 0L);
                return OC_SOCKET_IO_FAILED;
            }
            want_write = ssl_error == SSL_ERROR_WANT_WRITE;
        }
        (void)set_nonblocking(socket_state, 0L);
        return OC_SOCKET_TIMEOUT;
    }
    waited_ms = 0U;
    while (waited_ms < timeout_ms) {
        fd_set read_set;
        struct timeval timeout;
        unsigned int slice_ms;
        long selected;
        if (cancelled != NULL && cancelled(cancel_context)) return OC_SOCKET_CANCELLED;
        slice_ms = timeout_ms - waited_ms;
        if (slice_ms > 100U) slice_ms = 100U;
        FD_ZERO(&read_set);
        FD_SET(socket_state->descriptor, &read_set);
        timeout.tv_secs = 0L;
        timeout.tv_micro = (long)slice_ms * 1000L;
        selected = WaitSelect(socket_state->descriptor + 1L, &read_set, NULL, NULL, &timeout, NULL);
        if (selected < 0L) return OC_SOCKET_IO_FAILED;
        if (selected > 0L && FD_ISSET(socket_state->descriptor, &read_set))
            return oc_amiga_socket_receive(socket_state, data, capacity, received);
        waited_ms += slice_ms;
    }
    return OC_SOCKET_TIMEOUT;
}

void oc_amiga_socket_close(oc_amiga_socket *socket_state)
{
    if (socket_state == NULL) return;
    if (socket_state->tls_session != NULL) {
        /* A peer may omit close_notify.  Never let teardown hold the Amiga. */
        (void)set_nonblocking(socket_state, 1L);
        (void)SSL_shutdown((SSL *)socket_state->tls_session);
        SSL_free((SSL *)socket_state->tls_session);
        socket_state->tls_session = NULL;
    }
#ifdef OC_SOCKET_TLS_KEEP
    /* #128: library, AmiSSL and context stay with the keep. */
    if (socket_state->tls_keep != NULL) {
        if (socket_state->descriptor >= 0L && SocketBase != NULL) CloseSocket(socket_state->descriptor);
        socket_state->descriptor = -1L;
        return;
    }
#endif
    if (socket_state->tls_context != NULL) {
        SSL_CTX_free((SSL_CTX *)socket_state->tls_context);
        socket_state->tls_context = NULL;
    }
    if (socket_state->amissl_open) {
        CloseAmiSSL();
        socket_state->amissl_open = 0;
        AmiSSLBase = NULL;
        AmiSSLExtBase = NULL;
    }
    if (AmiSSLMasterBase != NULL) {
        CloseLibrary(AmiSSLMasterBase);
        AmiSSLMasterBase = NULL;
    }
    if (socket_state->descriptor >= 0L && SocketBase != NULL) CloseSocket(socket_state->descriptor);
    socket_state->descriptor = -1L;
    if (socket_state->library_open && SocketBase != NULL) CloseLibrary(SocketBase);
    SocketBase = NULL;
    socket_state->library_open = 0;
}

unsigned long oc_amiga_socket_clock_ms(void)
{
    struct DateStamp stamp;
    unsigned long ms;
    DateStamp(&stamp);
    /* Wraps modulo 2^32 consistently, so differences stay right. */
    ms = (unsigned long)stamp.ds_Days * 86400000UL;
    ms += (unsigned long)stamp.ds_Minute * 60000UL;
    ms += (unsigned long)stamp.ds_Tick * (1000UL / TICKS_PER_SECOND);
    return ms;
}
