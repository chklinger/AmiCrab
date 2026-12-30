#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "amiga_host.h"
#include "openclaw/oc_ws_amiga.h"

/*
 * The real socket and WebSocket code (src/oc_socket_amiga.c,
 * src/oc_ws_amiga.c) over a real stalled peer (F-H3): a local socket pair
 * whose far end never reads, its send buffer filled up first. The
 * bsdsocket.library calls are thin host stand-ins (tests/amiga_host/
 * amiga_host.h); the loops, the non-blocking mode switches and the
 * deadlines are the Amiga code's own. Checked: CLOSE, PONG and PING give up
 * after their time on the clock (plain and over the "TLS" path, which asks
 * its predicate more often), the caller's cancel ends a PING at once, the
 * socket is blocking again afterwards, and a failed switch back latches the
 * connection as failed so nothing is written on a socket left non-blocking.
 */

static int failures = 0;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        printf("FAIL: %s\n", name);
        failures++;
    }
}

/* --- Host stand-ins for exec, dos and bsdsocket.library ------------------- */

static struct Library host_library;

/* Only the TLS handshake tests open a library (amisslmaster); the others
 * set their socket up by hand. */
/* #128: what was opened and closed, for the kept TLS state. */
static struct {
    unsigned long socket_opens;
    unsigned long master_opens;
    unsigned long closes;
    unsigned long amissl_opens;
    unsigned long amissl_closes;
    unsigned long ctx_new;
    unsigned long ctx_free;
    unsigned long ca_loads;
    unsigned long ssl_new;
    unsigned long ssl_free;
    unsigned long sni;
    unsigned long host_checks;
    int verify_mode;
    long cache_mode;
    unsigned long cache_mode_calls;
    char last_sni[64];
    char last_host[64];
    int reused;          /* SSL_session_reused answers this */
    long verify_result;  /* SSL_get_verify_result answers this */
    int ca_fails;        /* SSL_CTX_set_default_verify_paths fails */
} lib;

struct Library *OpenLibrary(const char *name, unsigned long version)
{
    (void)version;
    if (strcmp(name, "bsdsocket.library") == 0) lib.socket_opens++;
    else lib.master_opens++;
    return &host_library;
}

void CloseLibrary(struct Library *library) { (void)library; lib.closes++; }

ULONG SetSignal(ULONG new_signals, ULONG mask)
{
    (void)new_signals; (void)mask;
    return 0UL;
}

static unsigned long host_ms(void)
{
    struct timeval now;
    gettimeofday(&now, NULL);
    return (unsigned long)now.tv_sec * 1000UL + (unsigned long)now.tv_usec / 1000UL;
}

/* dos.library's DateStamp from the host clock, at its 1/50 s resolution. */
void DateStamp(struct DateStamp *stamp)
{
    struct timeval now;
    unsigned long seconds;
    gettimeofday(&now, NULL);
    seconds = (unsigned long)now.tv_sec;
    stamp->ds_Days = (LONG)(seconds / 86400UL);
    stamp->ds_Minute = (LONG)((seconds % 86400UL) / 60UL);
    stamp->ds_Tick = (LONG)((seconds % 60UL) * TICKS_PER_SECOND +
        (unsigned long)now.tv_usec / (1000000UL / TICKS_PER_SECOND));
}

static struct {
    unsigned long nonblocking_on;
    unsigned long nonblocking_off;
    /* The next switch back to blocking fails (once). */
    int fail_next_off;
    /* Predicate calls of the current control frame. */
    unsigned long predicate_calls;
} host;

long IoctlSocket(long descriptor, unsigned long request, APTR argument)
{
    int flags;
    long enabled;
    if (request != (unsigned long)FIONBIO) return -1L;
    enabled = *(long *)argument;
    if (enabled) host.nonblocking_on++;
    else {
        host.nonblocking_off++;
        if (host.fail_next_off) {
            host.fail_next_off = 0;
            errno = EIO;
            return -1L;
        }
    }
    flags = fcntl((int)descriptor, F_GETFL, 0);
    if (flags < 0) return -1L;
    flags = enabled ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);
    return fcntl((int)descriptor, F_SETFL, flags) < 0 ? -1L : 0L;
}

long WaitSelect(long count, fd_set *read_set, fd_set *write_set, fd_set *except_set,
    struct timeval *timeout, ULONG *signals)
{
    (void)signals;
    return (long)select((int)count, read_set, write_set, except_set, timeout);
}

long Errno(void)
{
    return errno == EAGAIN ? (long)EWOULDBLOCK : (long)errno;
}

long CloseSocket(long descriptor)
{
    return (long)close((int)descriptor);
}

/* The errno pointer each OpenAmiSSLTags was given (#61). */
static int *host_amissl_errno_ptr;

long OpenAmiSSLTags(long version, ...)
{
    va_list tags;
    unsigned long tag;
    (void)version;
    host_amissl_errno_ptr = NULL;
    va_start(tags, version);
    /* Tags and values each take one 64-bit slot on the host ABIs used
     * here; a tag (an int or TAG_DONE) is its low 32 bits. */
    for (;;) {
        tag = (unsigned long)va_arg(tags, long) & 0xFFFFFFFFUL;
        if (tag == TAG_DONE) break;
        if (tag == (unsigned long)AmiSSL_ErrNoPtr) host_amissl_errno_ptr = va_arg(tags, int *);
        else (void)va_arg(tags, long);
    }
    va_end(tags);
    lib.amissl_opens++;
    return 0L;
}

void CloseAmiSSL(void) { lib.amissl_closes++; }

/* --- A "TLS session" that writes plainly, non-blocking like AmiSSL ------- */

struct host_ssl {
    int descriptor;
    int last_error;
    unsigned long writes;
    /* The handshake: SSL_connect reads one byte per call and is done after
     * handshake_bytes of them; it burns cpu_ms first (a 68030's certificate
     * check), or never takes a byte at all (stuck). */
    unsigned long handshake_bytes;
    unsigned long handshake_got;
    unsigned long connect_calls;
    unsigned int cpu_ms;
    int stuck;
};

static SSL host_session;
static int host_context;
/* #128: the CA store holds host_store_objects once loaded, which takes host_ca_ms. */
static int host_store_objects = 0;
static unsigned int host_ca_ms = 0U;

const SSL_METHOD *TLS_client_method(void) { return NULL; }
SSL_CTX *SSL_CTX_new(const SSL_METHOD *method)
{
    (void)method;
    lib.ctx_new++;
    return (SSL_CTX *)(void *)&host_context;
}
void SSL_CTX_free(SSL_CTX *context) { (void)context; lib.ctx_free++; }
void SSL_CTX_set_verify(SSL_CTX *context, int mode, void *callback)
{
    (void)context; (void)callback;
    lib.verify_mode = mode;
}
long SSL_CTX_set_session_cache_mode(SSL_CTX *context, long mode)
{
    (void)context;
    lib.cache_mode = mode;
    lib.cache_mode_calls++;
    return SSL_SESS_CACHE_CLIENT;
}
int SSL_CTX_set_default_verify_paths(SSL_CTX *context)
{
    (void)context;
    lib.ca_loads++;
    if (lib.ca_fails) return 0;
    if (host_ca_ms != 0U) usleep((useconds_t)host_ca_ms * 1000U);
    host_store_objects = 140;
    return 1;
}
int SSL_CTX_set_min_proto_version(SSL_CTX *context, int version)
{
    (void)context; (void)version;
    return 1;
}
/* #128: a CA store and the names of a TLS 1.3 session. */
static int host_store;
static int host_cipher;
X509_STORE *SSL_CTX_get_cert_store(const SSL_CTX *context) { (void)context; return (X509_STORE *)(void *)&host_store; }
STACK_OF(X509_OBJECT) *X509_STORE_get0_objects(X509_STORE *store)
{
    return (STACK_OF(X509_OBJECT) *)(void *)store;
}
int OPENSSL_sk_num(const OPENSSL_STACK *stack) { (void)stack; return host_store_objects; }
int SSL_session_reused(const SSL *session) { (void)session; return lib.reused; }
const char *SSL_get_version(const SSL *session) { (void)session; return "TLSv1.3"; }
const SSL_CIPHER *SSL_get_current_cipher(const SSL *session)
{
    (void)session;
    return (const SSL_CIPHER *)(const void *)&host_cipher;
}
const char *SSL_CIPHER_get_name(const SSL_CIPHER *cipher) { (void)cipher; return "TLS_AES_128_GCM_SHA256"; }
SSL *SSL_new(SSL_CTX *context) { (void)context; lib.ssl_new++; return &host_session; }
void SSL_free(SSL *session) { (void)session; lib.ssl_free++; }
int SSL_set_fd(SSL *session, int descriptor)
{
    session->descriptor = descriptor;
    return 1;
}
int SSL_set_tlsext_host_name(SSL *session, const char *host_name)
{
    (void)session;
    lib.sni++;
    snprintf(lib.last_sni, sizeof(lib.last_sni), "%s", host_name);
    return 1;
}
int SSL_set1_host(SSL *session, const char *host_name)
{
    (void)session;
    lib.host_checks++;
    snprintf(lib.last_host, sizeof(lib.last_host), "%s", host_name);
    return 1;
}
int SSL_connect(SSL *session)
{
    unsigned char byte;
    ssize_t got;
    session->connect_calls++;
    if (session->cpu_ms != 0U) (void)usleep((useconds_t)session->cpu_ms * 1000U);
    if (!session->stuck) {
        got = recv(session->descriptor, &byte, 1U, 0);
        if (got == 1) session->handshake_got++;
        else if (got == 0) { session->last_error = SSL_ERROR_SYSCALL; return -1; }
    }
    if (session->handshake_bytes != 0UL && session->handshake_got >= session->handshake_bytes) {
        session->last_error = SSL_ERROR_NONE;
        return 1;
    }
    session->last_error = SSL_ERROR_WANT_READ;
    return -1;
}

int SSL_write(SSL *session, const void *data, int length)
{
    ssize_t written;
    session->writes++;
    written = send(session->descriptor, data, (size_t)length, 0);
    if (written > 0) {
        session->last_error = SSL_ERROR_NONE;
        return (int)written;
    }
    session->last_error = written < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)
        ? SSL_ERROR_WANT_WRITE : SSL_ERROR_SYSCALL;
    return -1;
}

int SSL_read(SSL *session, void *data, int length)
{
    ssize_t got;
    got = recv(session->descriptor, data, (size_t)length, 0);
    if (got > 0) {
        session->last_error = SSL_ERROR_NONE;
        return (int)got;
    }
    if (got == 0) session->last_error = SSL_ERROR_ZERO_RETURN;
    else session->last_error = errno == EAGAIN || errno == EWOULDBLOCK
        ? SSL_ERROR_WANT_READ : SSL_ERROR_SYSCALL;
    return -1;
}

int SSL_pending(const SSL *session) { (void)session; return 0; }
int SSL_get_error(const SSL *session, int result)
{
    (void)result;
    return session->last_error;
}
int SSL_shutdown(SSL *session) { (void)session; return 0; }
long SSL_get_verify_result(const SSL *session) { (void)session; return lib.verify_result; }
X509 *SSL_get1_peer_certificate(const SSL *session) { (void)session; return NULL; }
void X509_free(X509 *certificate) { (void)certificate; }
const EVP_MD *EVP_sha256(void) { return NULL; }
int X509_digest(const X509 *certificate, const EVP_MD *type, unsigned char *digest,
    unsigned int *length)
{
    (void)certificate; (void)type; (void)digest; (void)length;
    return 0;
}

/* --- Fixture: a socket pair whose far end never reads --------------------- */

extern struct Library *SocketBase;
extern struct Library *AmiSSLMasterBase;
extern struct Library *AmiSSLBase;

static int pair[2] = { -1, -1 };
static unsigned char stream_storage[512];
static unsigned char message_storage[512];
static unsigned char wire[256];
static oc_random_source random_source;

static int fill_counter(void *context, unsigned char *output, size_t length)
{
    size_t i;
    (void)context;
    for (i = 0U; i < length; i++) output[i] = (unsigned char)(0x5AU + i);
    return 0;
}

static int is_nonblocking(int descriptor)
{
    int flags;
    flags = fcntl(descriptor, F_GETFL, 0);
    return flags >= 0 && (flags & O_NONBLOCK) != 0;
}

static void pair_close(void)
{
    if (pair[0] >= 0) (void)close(pair[0]);
    if (pair[1] >= 0) (void)close(pair[1]);
    pair[0] = -1;
    pair[1] = -1;
}

/* A connected pair; with `stalled` our send buffer is full and the peer
 * never reads, so no further byte goes out. */
static void pair_open(int stalled)
{
    int size;
    static unsigned char filler[1024];
    pair_close();
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair) != 0) {
        perror("socketpair");
        exit(2);
    }
    size = 4096;
    (void)setsockopt(pair[0], SOL_SOCKET, SO_SNDBUF, &size, (socklen_t)sizeof(size));
    (void)setsockopt(pair[1], SOL_SOCKET, SO_RCVBUF, &size, (socklen_t)sizeof(size));
    if (!stalled) return;
    (void)fcntl(pair[0], F_SETFL, fcntl(pair[0], F_GETFL, 0) | O_NONBLOCK);
    while (send(pair[0], filler, sizeof(filler), 0) > 0) {}
    (void)fcntl(pair[0], F_SETFL, fcntl(pair[0], F_GETFL, 0) & ~O_NONBLOCK);
}

static void connected(oc_amiga_ws *ws, int stalled, int tls)
{
    pair_open(stalled);
    memset(&host, 0, sizeof(host));
    oc_random_source_init(&random_source, fill_counter, NULL);
    oc_amiga_ws_init(ws, stream_storage, sizeof(stream_storage), message_storage,
        sizeof(message_storage), wire, sizeof(wire), &random_source);
    ws->socket.descriptor = pair[0];
    /* oc_amiga_socket_close closes the descriptor only with a library base. */
    SocketBase = &host_library;
    if (tls) {
        memset(&host_session, 0, sizeof(host_session));
        (void)SSL_set_fd(&host_session, pair[0]);
        ws->socket.tls_session = &host_session;
    }
}

/* The socket was closed by oc_amiga_ws_close: forget our copy of it. */
static void closed_by_code(void)
{
    expect_true(fcntl(pair[0], F_GETFL, 0) < 0, "socket descriptor closed");
    pair[0] = -1;
}

static unsigned long cancel_at_ms;
static int cancel_by_time(void *context)
{
    (void)context;
    host.predicate_calls++;
    return host_ms() >= cancel_at_ms;
}

static int within(unsigned long elapsed, unsigned long low, unsigned long high)
{
    return elapsed >= low && elapsed <= high;
}

/* --- Tests ---------------------------------------------------------------- */

static void test_close_default_time(int tls)
{
    oc_amiga_ws ws;
    unsigned long start;
    connected(&ws, 1, tls);
    start = host_ms();
    oc_amiga_ws_close(&ws, 1000U);
    expect_true(within(host_ms() - start, 1900UL, 2700UL),
        tls ? "tls close: about 2 s with a stalled peer" : "close: about 2 s with a stalled peer");
    expect_true(ws.send_failed && ws.socket.descriptor < 0L, "close: given up, socket gone");
    expect_true(host.nonblocking_on >= 1UL && host.nonblocking_off >= 1UL,
        "close: written non-blocking, then switched back");
    closed_by_code();
}

static void test_pong_bounded_and_restored(int tls)
{
    oc_amiga_ws ws;
    static const unsigned char peer_ping[] = { 0x89U, 0x00U };
    unsigned long start;
    connected(&ws, 1, tls);
    ws.control_send_ms = 600UL;
    expect_true(write(pair[1], peer_ping, sizeof(peer_ping)) == (ssize_t)sizeof(peer_ping),
        "peer sends a PING");
    start = host_ms();
    expect_true(oc_amiga_ws_next(&ws, 200U, NULL, NULL) == OC_AMIGA_WS_FAILED,
        "stalled pong fails the connection");
    /* A deadline on the clock: the TLS path asks its predicate per
     * SSL_write and per wait, which must not shorten (or stretch) it. */
    expect_true(within(host_ms() - start, 550UL, 1000UL), "stalled pong: its time on the clock");
    expect_true(ws.send_failed, "stalled pong latches send_failed");
    expect_true(!is_nonblocking(pair[0]), "stalled pong: socket blocking again");
    if (tls) expect_true(host_session.writes >= 2UL, "tls pong: SSL_write retried");
    oc_amiga_ws_close(&ws, 1000U);
    closed_by_code();
}

static void test_ping_cancel_and_deadline(int tls)
{
    oc_amiga_ws ws;
    unsigned long start;
    connected(&ws, 1, tls);
    ws.control_send_ms = 600UL;
    start = host_ms();
    expect_true(!oc_amiga_ws_ping(&ws, (const unsigned char *)"term", 4U, NULL, NULL),
        "stalled ping fails");
    expect_true(within(host_ms() - start, 550UL, 1000UL), "stalled ping: its time on the clock");
    expect_true(!is_nonblocking(pair[0]), "stalled ping: socket blocking again");
    oc_amiga_ws_close(&ws, 1000U);
    closed_by_code();

    connected(&ws, 1, tls);
    start = host_ms();
    cancel_at_ms = start + 150UL;
    expect_true(!oc_amiga_ws_ping(&ws, (const unsigned char *)"term", 4U, cancel_by_time, NULL),
        "cancelled ping fails");
    expect_true(within(host_ms() - start, 100UL, 450UL), "a cancel ends the stalled ping at once");
    expect_true(ws.last_socket_result == OC_SOCKET_CANCELLED, "cancelled ping: result kept");
    expect_true(host.predicate_calls > 0UL, "the caller's predicate was asked");
    expect_true(!is_nonblocking(pair[0]), "cancelled ping: socket blocking again");
    /* Nothing more goes out after the failed write, not even CLOSE. */
    start = host_ms();
    oc_amiga_ws_close(&ws, 1000U);
    expect_true(host_ms() - start < 300UL, "close after a failed ping: no handshake");
    closed_by_code();
}

static void test_ping_to_reading_peer(int tls)
{
    oc_amiga_ws ws;
    unsigned char got[16];
    connected(&ws, 0, tls);
    expect_true(oc_amiga_ws_ping(&ws, (const unsigned char *)"term", 4U, NULL, NULL),
        "ping to a reading peer");
    expect_true(read(pair[1], got, sizeof(got)) == 10 && got[0] == 0x89U && got[1] == 0x84U,
        "the peer gets one masked PING of 4 bytes");
    expect_true(!is_nonblocking(pair[0]) && !ws.send_failed, "ping: socket blocking again");
    oc_amiga_ws_close(&ws, 1000U);
    closed_by_code();
}

/* The switch back to blocking fails: the socket may stay non-blocking, so
 * the connection takes no further frame (no write on it would wait as the
 * code expects). */
static void test_restore_failure_latches(int tls)
{
    oc_amiga_ws ws;
    static const unsigned char text[] = "{}";
    connected(&ws, 0, tls);
    host.fail_next_off = 1;
    expect_true(!oc_amiga_ws_ping(&ws, (const unsigned char *)"term", 4U, NULL, NULL),
        "ping fails when the socket cannot be made blocking again");
    expect_true(ws.send_failed && ws.last_socket_result == OC_SOCKET_IO_FAILED,
        "failed restore latches send_failed");
    expect_true(!oc_amiga_ws_send(&ws, OC_WS_OPCODE_TEXT, text, 2U, NULL, NULL),
        "no frame after a failed restore");
    oc_amiga_ws_close(&ws, 1000U);
    closed_by_code();

    /* The same after a cancel: the restore failure is not hidden. */
    connected(&ws, 1, tls);
    host.fail_next_off = 1;
    cancel_at_ms = host_ms() + 100UL;
    expect_true(!oc_amiga_ws_ping(&ws, (const unsigned char *)"term", 4U, cancel_by_time, NULL),
        "cancelled ping with failed restore fails");
    expect_true(ws.send_failed, "cancel with failed restore latches send_failed");
    oc_amiga_ws_close(&ws, 1000U);
    closed_by_code();
}

static void test_plain_cancellable_send_restores(void)
{
    oc_amiga_socket socket_state;
    static const unsigned char bytes[64];
    unsigned long start;
    pair_open(1);
    memset(&host, 0, sizeof(host));
    oc_amiga_socket_init(&socket_state);
    socket_state.descriptor = pair[0];
    start = host_ms();
    cancel_at_ms = start + 300UL;
    expect_true(oc_amiga_socket_send_all_cancellable(&socket_state, bytes, sizeof(bytes),
        cancel_by_time, NULL) == OC_SOCKET_CANCELLED, "socket: stalled send cancelled");
    expect_true(within(host_ms() - start, 250UL, 600UL), "socket: cancel within one wait");
    expect_true(!is_nonblocking(pair[0]), "socket: blocking again after the cancel");
    pair_close();
}

/* --- TLS handshake (#61) -------------------------------------------------- */

/* A connected socket and a fresh scripted session; the peer has written
 * `ready` bytes. The library bases are taken by oc_amiga_socket_close. */
static void handshake_fixture(oc_amiga_socket *socket_state, unsigned long ready)
{
    static unsigned char bytes[1024];
    pair_open(0);
    memset(&host, 0, sizeof(host));
    memset(&host_session, 0, sizeof(host_session));
    oc_amiga_socket_init(socket_state);
    socket_state->descriptor = pair[0];
    SocketBase = &host_library;
    memset(bytes, 0x16, sizeof(bytes));
    if (ready > sizeof(bytes)) ready = sizeof(bytes);
    if (ready != 0UL)
        expect_true(write(pair[1], bytes, (size_t)ready) == (ssize_t)ready, "peer sends handshake bytes");
}

static void handshake_done(oc_amiga_socket *socket_state)
{
    oc_amiga_socket_close(socket_state);
    pair[0] = -1;
    pair_close();
}

/* Many quick rounds (data already there each time) are not a timeout: the
 * old code charged 100 ms per round and gave up after 150 of them. */
static void test_handshake_quick_rounds(void)
{
    oc_amiga_socket socket_state;
    unsigned long start;
    handshake_fixture(&socket_state, 400UL);
    host_session.handshake_bytes = 400UL;
    start = host_ms();
    expect_true(oc_amiga_socket_enable_tls_verified(&socket_state, "example.org", NULL, NULL) == OC_SOCKET_OK,
        "handshake: 400 quick rounds succeed");
    expect_true(host_session.connect_calls >= 400UL, "handshake: every round reached SSL_connect");
    expect_true(host_ms() - start < 3000UL, "handshake: quick rounds take no slice each");
    expect_true(!is_nonblocking(pair[0]), "handshake: socket blocking again");
    /* #61: AmiSSL's errno is this copy's own, not the C library's. */
    expect_true(host_amissl_errno_ptr != NULL && host_amissl_errno_ptr != &errno,
        "AmiSSL gets a per-copy errno, not the program-wide one");
    handshake_done(&socket_state);
}

/* SSL_connect's own CPU time is not charged to the wait limit (compiled
 * here as OC_SOCKET_TLS_WAIT_MS): a slow CPU must not fail the handshake. */
static void test_handshake_slow_cpu(void)
{
    oc_amiga_socket socket_state;
    unsigned long start;
    handshake_fixture(&socket_state, 6UL);
    host_session.handshake_bytes = 6UL;
    host_session.cpu_ms = 300U;
    start = host_ms();
    expect_true(oc_amiga_socket_enable_tls_verified(&socket_state, "example.org", NULL, NULL) == OC_SOCKET_OK,
        "handshake: slow CPU, peer prompt: succeeds");
    expect_true(host_ms() - start >= (unsigned long)OC_SOCKET_TLS_WAIT_MS,
        "handshake: it really took longer than the wait limit");
    handshake_done(&socket_state);
}

/* #128: the handshake's phases when measured, nothing when not. */
static void test_handshake_times(void)
{
    oc_amiga_socket socket_state;
    oc_socket_tls_times times;
    handshake_fixture(&socket_state, 6UL);
    host_session.handshake_bytes = 6UL;
    host_session.cpu_ms = 100U;
    host_ca_ms = 200U;
    memset(&times, 0x55, sizeof(times));
    socket_state.tls_times = &times;
    expect_true(oc_amiga_socket_enable_tls_verified(&socket_state, "example.org", NULL, NULL) == OC_SOCKET_OK,
        "times: handshake succeeds");
    expect_true(times.ca_ms >= 180UL && times.ca_ms < 1000UL, "times: the CA store's load measured");
    expect_true(times.hs_cpu_ms >= 500UL, "times: SSL_connect's CPU time measured");
    expect_true(times.hs_ms >= times.hs_cpu_ms && times.hs_ms >= times.hs_wait_ms, "times: parts within the whole");
    expect_true(times.rounds >= 6UL && times.rounds <= 8UL, "times: rounds counted");
    expect_true(times.store_ca == 140L && times.store_end == 140L, "times: CA store size");
    expect_true(strcmp(times.version, "TLSv1.3") == 0 && strcmp(times.cipher, "TLS_AES_128_GCM_SHA256") == 0 &&
        times.reused == 0, "times: protocol and cipher names");
    handshake_done(&socket_state);
    host_ca_ms = 0U;

    handshake_fixture(&socket_state, 6UL);
    host_session.handshake_bytes = 6UL;
    expect_true(socket_state.tls_times == NULL, "times: off unless asked for");
    expect_true(oc_amiga_socket_enable_tls_verified(&socket_state, "example.org", NULL, NULL) == OC_SOCKET_OK,
        "times: unmeasured handshake succeeds as before");
    handshake_done(&socket_state);
}

/* A silent peer: given up after the wait limit on the clock. */
static void test_handshake_silent_peer(void)
{
    oc_amiga_socket socket_state;
    unsigned long start;
    unsigned long elapsed;
    handshake_fixture(&socket_state, 0UL);
    start = host_ms();
    expect_true(oc_amiga_socket_enable_tls_verified(&socket_state, "example.org", NULL, NULL) ==
        OC_SOCKET_TLS_HANDSHAKE_FAILED, "handshake: silent peer fails");
    elapsed = host_ms() - start;
    expect_true(within(elapsed, (unsigned long)OC_SOCKET_TLS_WAIT_MS - 50UL,
        (unsigned long)OC_SOCKET_TLS_WAIT_MS + 600UL), "handshake: silent peer: the wait limit on the clock");
    expect_true(!is_nonblocking(pair[0]), "handshake: silent peer: socket blocking again");
    handshake_done(&socket_state);

    handshake_fixture(&socket_state, 0UL);
    start = host_ms();
    cancel_at_ms = start + 150UL;
    expect_true(oc_amiga_socket_enable_tls_verified(&socket_state, "example.org", cancel_by_time, NULL) ==
        OC_SOCKET_CANCELLED, "handshake: cancel ends it");
    expect_true(host_ms() - start < 500UL, "handshake: cancel at once");
    handshake_done(&socket_state);
}

/* Readiness without progress: the round backstop ends the loop. */
static void test_handshake_stuck_backstop(void)
{
    oc_amiga_socket socket_state;
    handshake_fixture(&socket_state, 1UL);
    host_session.stuck = 1;
    expect_true(oc_amiga_socket_enable_tls_verified(&socket_state, "example.org", NULL, NULL) ==
        OC_SOCKET_TLS_HANDSHAKE_FAILED, "handshake: stuck session fails");
    expect_true(host_session.connect_calls == (unsigned long)OC_SOCKET_TLS_ROUNDS_MAX,
        "handshake: stuck session ends at the round backstop");
    handshake_done(&socket_state);
}

/* A cancel made while the resolver ran wins over its answer (#61). */
static int resolve_calls;
static int cancel_after_first(void *context)
{
    (void)context;
    return resolve_calls++ > 0;
}

static void test_resolve_cancel(void)
{
    oc_amiga_socket socket_state;
    pair_open(0);
    oc_amiga_socket_init(&socket_state);
    socket_state.descriptor = pair[0];
    resolve_calls = 0;
    expect_true(oc_amiga_socket_connect_cancellable(&socket_state, "localhost", 80U,
        cancel_after_first, NULL) == OC_SOCKET_CANCELLED, "resolve: a cancel meanwhile wins");
    expect_true(resolve_calls == 2, "resolve: asked before and after the lookup");
    pair_close();
}


/* --- #128: AmiSSL and one verified context kept for one fetch ----------- */

/* A connection of the keep's scope: opened by the layer (the library comes
 * from the keep), then its socket swapped for our pair's end. */
static void keep_connection(oc_amiga_socket *socket_state, oc_amiga_tls_keep *keep, oc_socket_tls_times *times)
{
    pair_open(0);
    memset(&host, 0, sizeof(host));
    memset(&host_session, 0, sizeof(host_session));
    oc_amiga_socket_init(socket_state);
    socket_state->tls_keep = keep;
    socket_state->tls_times = times;
    expect_true(oc_amiga_socket_open(socket_state) == OC_SOCKET_OK, "keep: socket opens");
    (void)close((int)socket_state->descriptor);
    socket_state->descriptor = pair[0];
    expect_true(write(pair[1], "\x16\x16\x16\x16", 4U) == 4, "keep: peer sends handshake bytes");
    host_session.handshake_bytes = 4UL;
}

static void keep_connection_done(oc_amiga_socket *socket_state)
{
    oc_amiga_socket_close(socket_state);
    expect_true(fcntl(pair[0], F_GETFL, 0) < 0, "keep: the connection's own socket closed");
    pair[0] = -1;
    pair_close();
}

static void test_tls_keep(void)
{
    oc_amiga_tls_keep keep;
    oc_amiga_socket socket_state;
    oc_socket_tls_times times;
    memset(&lib, 0, sizeof(lib));
    lib.verify_result = X509_V_OK;
    SocketBase = NULL;
    AmiSSLMasterBase = NULL;
    oc_amiga_tls_keep_init(&keep);

    /* 1: github.com, everything made once. */
    keep_connection(&socket_state, &keep, &times);
    expect_true(lib.socket_opens == 1UL && keep.library_open && SocketBase != NULL, "keep: library opened once");
    expect_true(oc_amiga_socket_enable_tls_verified(&socket_state, "github.com", NULL, NULL) == OC_SOCKET_OK,
        "keep: first handshake succeeds");
    expect_true(lib.amissl_opens == 1UL && lib.ctx_new == 1UL && lib.ca_loads == 1UL && keep.contexts == 1UL,
        "keep: AmiSSL, context and CA store made for the first connection");
    expect_true(lib.verify_mode == SSL_VERIFY_PEER, "keep: the kept context verifies the peer");
    expect_true(lib.cache_mode_calls == 1UL && lib.cache_mode == SSL_SESS_CACHE_OFF, "keep: no session cache");
    expect_true(lib.ssl_new == 1UL && lib.sni == 1UL && lib.host_checks == 1UL &&
        strcmp(lib.last_host, "github.com") == 0 && strcmp(lib.last_sni, "github.com") == 0,
        "keep: own SSL, SNI and host name check");
    expect_true(times.kept == 0 && times.store_ca == 140L, "keep: first connection not marked kept");
    keep_connection_done(&socket_state);
    expect_true(lib.closes == 0UL && lib.amissl_closes == 0UL && lib.ctx_free == 0UL && lib.ssl_free == 1UL &&
        SocketBase != NULL && AmiSSLMasterBase != NULL, "keep: closing a connection keeps library, AmiSSL, context");

    /* 2: another host on the same keep: a fresh SSL and full handshake. */
    keep_connection(&socket_state, &keep, &times);
    expect_true(lib.socket_opens == 1UL, "keep: library not opened again");
    expect_true(oc_amiga_socket_enable_tls_verified(&socket_state, "release-assets.githubusercontent.com", NULL,
        NULL) == OC_SOCKET_OK, "keep: second host's handshake succeeds");
    expect_true(lib.amissl_opens == 1UL && lib.ctx_new == 1UL && lib.ca_loads == 1UL,
        "keep: no second AmiSSL open, context or CA load");
    expect_true(lib.ssl_new == 2UL && lib.sni == 2UL && lib.host_checks == 2UL &&
        strcmp(lib.last_host, "release-assets.githubusercontent.com") == 0 &&
        strcmp(lib.last_sni, "release-assets.githubusercontent.com") == 0,
        "keep: second host gets its own SSL, SNI and host name check");
    expect_true(host_session.connect_calls >= 4UL, "keep: second host: a handshake of its own");
    expect_true(times.kept == 1 && times.open_ms == 0UL && times.ctx_ms == 0UL && times.ca_ms == 0UL,
        "keep: second connection marked kept, no setup time");
    keep_connection_done(&socket_state);

    /* 3: a resumed session is refused on a kept context. */
    keep_connection(&socket_state, &keep, NULL);
    lib.reused = 1;
    expect_true(oc_amiga_socket_enable_tls_verified(&socket_state, "github.com", NULL, NULL) ==
        OC_SOCKET_TLS_HANDSHAKE_FAILED, "keep: resumed session refused");
    lib.reused = 0;
    keep_connection_done(&socket_state);

    /* 4: the chain check still decides on a kept context. */
    keep_connection(&socket_state, &keep, NULL);
    lib.verify_result = 20L;
    expect_true(oc_amiga_socket_enable_tls_verified(&socket_state, "github.com", NULL, NULL) ==
        OC_SOCKET_TLS_CERTIFICATE_UNTRUSTED, "keep: untrusted chain refused on a kept context");
    lib.verify_result = X509_V_OK;
    keep_connection_done(&socket_state);

    /* 5: no second TLS on one connection. */
    keep_connection(&socket_state, &keep, NULL);
    expect_true(oc_amiga_socket_enable_tls_verified(&socket_state, "github.com", NULL, NULL) == OC_SOCKET_OK,
        "keep: handshake");
    expect_true(oc_amiga_socket_enable_tls_verified(&socket_state, "github.com", NULL, NULL) ==
        OC_SOCKET_INVALID_ARGUMENT, "keep: a second TLS on the same connection refused");
    keep_connection_done(&socket_state);

    /* 6: the end of the scope closes everything, once. */
    oc_amiga_tls_keep_close(&keep);
    expect_true(lib.ctx_free == 1UL && lib.amissl_closes == 1UL && lib.closes == 2UL &&
        SocketBase == NULL && AmiSSLMasterBase == NULL && AmiSSLBase == NULL && keep.tls_context == NULL &&
        !keep.library_open && !keep.master_open && !keep.amissl_open, "keep: scope end closes all of it");
    oc_amiga_tls_keep_close(&keep);
    expect_true(lib.ctx_free == 1UL && lib.amissl_closes == 1UL && lib.closes == 2UL, "keep: second close harmless");

    /* 7: a CA store that fails to load leaves no context behind. */
    memset(&lib, 0, sizeof(lib));
    lib.ca_fails = 1;
    oc_amiga_tls_keep_init(&keep);
    keep_connection(&socket_state, &keep, NULL);
    expect_true(oc_amiga_socket_enable_tls_verified(&socket_state, "github.com", NULL, NULL) ==
        OC_SOCKET_TLS_CERTIFICATE_UNTRUSTED, "keep: CA store failure refused");
    expect_true(keep.tls_context == NULL && lib.ctx_free == 1UL, "keep: failed context freed, not kept");
    keep_connection_done(&socket_state);
    oc_amiga_tls_keep_close(&keep);
    expect_true(lib.amissl_closes == 1UL && SocketBase == NULL, "keep: failed scope closed");
    lib.ca_fails = 0;

    /* 8: without a keep (every other client) each connection is as before. */
    memset(&lib, 0, sizeof(lib));
    lib.verify_result = X509_V_OK;
    handshake_fixture(&socket_state, 4UL);
    host_session.handshake_bytes = 4UL;
    expect_true(oc_amiga_socket_enable_tls_verified(&socket_state, "github.com", NULL, NULL) == OC_SOCKET_OK,
        "no keep: handshake");
    handshake_done(&socket_state);
    handshake_fixture(&socket_state, 4UL);
    host_session.handshake_bytes = 4UL;
    expect_true(oc_amiga_socket_enable_tls_verified(&socket_state, "github.com", NULL, NULL) == OC_SOCKET_OK,
        "no keep: second handshake");
    handshake_done(&socket_state);
    expect_true(lib.amissl_opens == 2UL && lib.amissl_closes == 2UL && lib.ctx_new == 2UL && lib.ctx_free == 2UL &&
        lib.cache_mode_calls == 0UL && SocketBase == NULL && AmiSSLMasterBase == NULL,
        "no keep: AmiSSL and context per connection, unchanged");
}

int main(void)
{
    int tls;
    test_plain_cancellable_send_restores();
    test_handshake_quick_rounds();
    test_handshake_slow_cpu();
    test_handshake_times();
    test_handshake_silent_peer();
    test_handshake_stuck_backstop();
    test_resolve_cancel();
    test_tls_keep();
    for (tls = 0; tls <= 1; tls++) {
        test_close_default_time(tls);
        test_pong_bounded_and_restored(tls);
        test_ping_cancel_and_deadline(tls);
        test_ping_to_reading_peer(tls);
        test_restore_failure_latches(tls);
    }
    pair_close();
    if (failures != 0) {
        fprintf(stderr, "%d test(s) failed\n", failures);
        return 1;
    }
    printf("all socket_amiga host tests passed\n");
    return 0;
}
