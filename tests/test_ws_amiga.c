#include <stdio.h>
#include <string.h>

#include "openclaw/oc_ws_amiga.h"

/*
 * Host test of the WebSocket layer over a scripted fake of
 * oc_socket_amiga (F-H3): CLOSE, PONG and PING never use the blocking send,
 * give up after a deadline on the clock when the peer stops reading (also
 * when the socket layer asks its predicate twice per wait, as the TLS path
 * does), and no frame (CLOSE included) follows a failed or cancelled write.
 * tests/test_socket_amiga_host.c runs the real socket code.
 */

#define STALL_GUARD 100000UL

static int failures = 0;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        printf("FAIL: %s\n", name);
        failures++;
    }
}

/* --- The fake socket ------------------------------------------------------ */

static struct fake {
    /* 1: the peer reads nothing, every write waits until cancelled. */
    int stalled;
    /* Predicate calls per 100 ms write wait: 1 plain, 2 like TLS. */
    unsigned int checks_per_wait;
    /* The fake clock (oc_amiga_socket_clock_ms); each wait adds 100 ms. */
    unsigned long now_ms;
    /* Result of a non-stalled cancellable send (OC_SOCKET_OK normally). */
    oc_socket_result send_result;
    unsigned long blocking_sends;
    unsigned long cancellable_sends;
    unsigned long polls;
    unsigned long closes;
    unsigned char sent[512];
    size_t sent_length;
    unsigned char inbound[64];
    size_t inbound_length;
    size_t inbound_used;
} fake;

/* 1: the first cancellable write goes through, every later one stalls. */
static int stall_after_first = 0;

static void fake_reset(void)
{
    memset(&fake, 0, sizeof(fake));
    fake.send_result = OC_SOCKET_OK;
    fake.checks_per_wait = 1U;
    /* Near the wrap: deadlines are differences. */
    fake.now_ms = 0xFFFFF000UL;
}

unsigned long oc_amiga_socket_clock_ms(void)
{
    return fake.now_ms;
}

void oc_amiga_socket_init(oc_amiga_socket *socket_state)
{
    memset(socket_state, 0, sizeof(*socket_state));
    socket_state->descriptor = -1L;
}

int oc_amiga_socket_take_break(void) { return 0; }

oc_socket_result oc_amiga_socket_open(oc_amiga_socket *socket_state)
{
    socket_state->descriptor = 3L;
    return OC_SOCKET_OK;
}

oc_socket_result oc_amiga_socket_connect_cancellable(oc_amiga_socket *socket_state,
    const char *host, unsigned int port, oc_socket_cancel_fn cancelled, void *cancel_context)
{
    (void)socket_state; (void)host; (void)port; (void)cancelled; (void)cancel_context;
    return OC_SOCKET_CONNECT_FAILED;
}

oc_socket_result oc_amiga_socket_enable_tls(oc_amiga_socket *socket_state, const char *host,
    const char *fingerprint, oc_socket_cancel_fn cancelled, void *cancel_context)
{
    (void)socket_state; (void)host; (void)fingerprint; (void)cancelled; (void)cancel_context;
    return OC_SOCKET_TLS_UNAVAILABLE;
}

/* On the Amiga this blocks until the TCP timeout when the peer does not
 * read; here it only counts, and fails, so a regression cannot hang. */
oc_socket_result oc_amiga_socket_send_all(oc_amiga_socket *socket_state, const void *data, size_t length)
{
    (void)socket_state; (void)data; (void)length;
    fake.blocking_sends++;
    return fake.stalled ? OC_SOCKET_IO_FAILED : OC_SOCKET_OK;
}

oc_socket_result oc_amiga_socket_send_all_cancellable(oc_amiga_socket *socket_state,
    const void *data, size_t length, oc_socket_cancel_fn cancelled, void *cancel_context)
{
    (void)socket_state;
    fake.cancellable_sends++;
    if (stall_after_first && fake.cancellable_sends > 1UL) fake.stalled = 1;
    if (fake.stalled) {
        /* Like the real loops: the predicate before every 100 ms write
         * wait, on TLS also before every SSL_write retry. */
        while (fake.polls < STALL_GUARD) {
            unsigned int check;
            fake.polls++;
            for (check = 0U; check < fake.checks_per_wait; check++)
                if (cancelled != NULL && cancelled(cancel_context)) return OC_SOCKET_CANCELLED;
            fake.now_ms += 100UL;
        }
        return OC_SOCKET_TIMEOUT;
    }
    if (fake.send_result != OC_SOCKET_OK) return fake.send_result;
    if (fake.sent_length + length <= sizeof(fake.sent)) {
        memcpy(fake.sent + fake.sent_length, data, length);
        fake.sent_length += length;
    }
    return OC_SOCKET_OK;
}

oc_socket_result oc_amiga_socket_receive_wait(oc_amiga_socket *socket_state, void *data,
    size_t capacity, size_t *received, unsigned int timeout_ms,
    oc_socket_cancel_fn cancelled, void *cancel_context)
{
    size_t length;
    (void)socket_state; (void)timeout_ms; (void)cancelled; (void)cancel_context;
    *received = 0U;
    if (fake.inbound_used >= fake.inbound_length) return OC_SOCKET_TIMEOUT;
    length = fake.inbound_length - fake.inbound_used;
    if (length > capacity) length = capacity;
    memcpy(data, fake.inbound + fake.inbound_used, length);
    fake.inbound_used += length;
    *received = length;
    return OC_SOCKET_OK;
}

void oc_amiga_socket_close(oc_amiga_socket *socket_state)
{
    if (socket_state->descriptor >= 0L) fake.closes++;
    socket_state->descriptor = -1L;
}

/* --- Fixture -------------------------------------------------------------- */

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

static void connected(oc_amiga_ws *ws)
{
    fake_reset();
    oc_random_source_init(&random_source, fill_counter, NULL);
    oc_amiga_ws_init(ws, stream_storage, sizeof(stream_storage), message_storage,
        sizeof(message_storage), wire, sizeof(wire), &random_source);
    ws->socket.descriptor = 3L;
}

static void inbound(const unsigned char *bytes, size_t length)
{
    memcpy(fake.inbound, bytes, length);
    fake.inbound_length = length;
    fake.inbound_used = 0U;
}

static int always_cancelled(void *context)
{
    (void)context;
    return 1;
}

static size_t short_read(void *user, unsigned char *output, size_t length)
{
    (void)user; (void)output;
    return length - 1U;
}

/* --- Tests ---------------------------------------------------------------- */

static void test_close_handshake(void)
{
    oc_amiga_ws ws;
    static const unsigned char peer_close[] = { 0x88U, 0x02U, 0x03U, 0xE8U };
    connected(&ws);
    inbound(peer_close, sizeof(peer_close));
    oc_amiga_ws_close(&ws, 1000U);
    expect_true(fake.blocking_sends == 0UL, "close: no blocking send");
    expect_true(fake.cancellable_sends == 1UL, "close: CLOSE written once");
    expect_true(fake.sent_length >= 2U && fake.sent[0] == 0x88U, "close: a CLOSE frame");
    expect_true((fake.sent[1] & 0x80U) != 0U, "close: masked");
    expect_true(fake.closes == 1UL && ws.socket.descriptor < 0L, "close: socket closed");
    expect_true(!ws.send_failed, "close: no failure recorded");
}

static void test_close_stalled_peer_is_bounded(void)
{
    oc_amiga_ws ws;
    connected(&ws);
    fake.stalled = 1;
    oc_amiga_ws_close(&ws, 1000U);
    expect_true(fake.blocking_sends == 0UL, "stalled close: no blocking send");
    expect_true(fake.polls >= 20UL && fake.polls <= 21UL, "stalled close: ~2 s of write waits");
    expect_true(ws.send_failed, "stalled close: failure recorded");
    expect_true(fake.closes == 1UL, "stalled close: socket closed anyway");
}

static void test_failed_send_skips_close(void)
{
    oc_amiga_ws ws;
    static const unsigned char text[] = "{\"x\":1}";
    connected(&ws);
    fake.send_result = OC_SOCKET_CANCELLED;
    expect_true(!oc_amiga_ws_send(&ws, OC_WS_OPCODE_TEXT, text, sizeof(text) - 1U,
        always_cancelled, NULL), "cancelled send fails");
    expect_true(ws.send_failed, "cancelled send latches send_failed");
    expect_true(ws.last_socket_result == OC_SOCKET_CANCELLED, "cancelled send keeps its result");
    fake.send_result = OC_SOCKET_OK;
    fake.cancellable_sends = 0UL;
    expect_true(!oc_amiga_ws_send(&ws, OC_WS_OPCODE_TEXT, text, sizeof(text) - 1U, NULL, NULL),
        "no frame after a failed write");
    oc_amiga_ws_close(&ws, 1000U);
    expect_true(fake.cancellable_sends == 0UL && fake.blocking_sends == 0UL,
        "close after failed write: nothing written");
    expect_true(fake.closes == 1UL, "close after failed write: socket closed");
}

static void test_short_stream_latches(void)
{
    oc_amiga_ws ws;
    connected(&ws);
    expect_true(!oc_amiga_ws_send_stream(&ws, OC_WS_OPCODE_TEXT, 100U, short_read, NULL,
        NULL, NULL), "short stream source fails");
    expect_true(ws.send_failed, "half frame on the wire latches send_failed");
    fake.cancellable_sends = 0UL;
    oc_amiga_ws_close(&ws, 1000U);
    expect_true(fake.cancellable_sends == 0UL, "no CLOSE behind a half frame");
}

static void test_pong_not_blocking(void)
{
    oc_amiga_ws ws;
    static const unsigned char peer_ping[] = { 0x89U, 0x00U };
    connected(&ws);
    inbound(peer_ping, sizeof(peer_ping));
    /* The caller's own cancellation ("stop this command") must not drop a
     * healthy connection's PONG. */
    expect_true(oc_amiga_ws_next(&ws, 100U, always_cancelled, NULL) == OC_AMIGA_WS_CONTROL,
        "ping answered");
    expect_true(fake.blocking_sends == 0UL, "pong: no blocking send");
    expect_true(fake.sent_length >= 2U && fake.sent[0] == 0x8AU, "pong: a PONG frame");
}

static void test_pong_stalled_peer_is_bounded(void)
{
    oc_amiga_ws ws;
    static const unsigned char peer_ping[] = { 0x89U, 0x00U };
    connected(&ws);
    inbound(peer_ping, sizeof(peer_ping));
    fake.stalled = 1;
    expect_true(oc_amiga_ws_next(&ws, 100U, NULL, NULL) == OC_AMIGA_WS_FAILED,
        "stalled pong fails the connection");
    expect_true(fake.blocking_sends == 0UL, "stalled pong: no blocking send");
    expect_true(fake.polls >= 100UL && fake.polls <= 101UL, "stalled pong: ~10 s, longer than CLOSE");
    expect_true(ws.send_failed, "stalled pong latches send_failed");
    fake.polls = 0UL;
    oc_amiga_ws_close(&ws, 1000U);
    expect_true(fake.polls == 0UL && fake.closes == 1UL, "close after stalled pong: just the socket");
}

/* TLS asks the predicate per SSL_write and per wait: the time stays the
 * same, it is not halved by a count of calls. */
static void test_tls_double_checks_keep_time(void)
{
    oc_amiga_ws ws;
    static const unsigned char peer_ping[] = { 0x89U, 0x00U };
    unsigned long start;
    connected(&ws);
    fake.stalled = 1;
    fake.checks_per_wait = 2U;
    start = fake.now_ms;
    oc_amiga_ws_close(&ws, 1000U);
    expect_true(fake.now_ms - start >= 2000UL && fake.now_ms - start <= 2100UL,
        "tls close: about 2 s on the clock");
    connected(&ws);
    inbound(peer_ping, sizeof(peer_ping));
    fake.stalled = 1;
    fake.checks_per_wait = 2U;
    start = fake.now_ms;
    expect_true(oc_amiga_ws_next(&ws, 100U, NULL, NULL) == OC_AMIGA_WS_FAILED, "tls pong fails");
    expect_true(fake.now_ms - start >= 10000UL && fake.now_ms - start <= 10100UL,
        "tls pong: about 10 s on the clock");
}

static int cancel_after;
static int cancel_after_calls(void *context)
{
    (void)context;
    if (cancel_after == 0) return 1;
    cancel_after--;
    return 0;
}

static void test_ping_bounded_and_cancellable(void)
{
    oc_amiga_ws ws;
    unsigned long start;
    connected(&ws);
    expect_true(oc_amiga_ws_ping(&ws, (const unsigned char *)"term", 4U, NULL, NULL), "ping sent");
    expect_true(fake.blocking_sends == 0UL && fake.cancellable_sends == 1UL, "ping: no blocking send");
    expect_true(fake.sent_length >= 6U && fake.sent[0] == 0x89U && (fake.sent[1] & 0x80U) != 0U &&
        (fake.sent[1] & 0x7FU) == 4U, "ping: a masked PING of 4 bytes");
    expect_true(!oc_amiga_ws_ping(&ws, (const unsigned char *)"x", 126U, NULL, NULL),
        "ping: payload over 125 refused");
    expect_true(!ws.send_failed, "ping: refusal writes nothing");
    connected(&ws);
    fake.stalled = 1;
    start = fake.now_ms;
    expect_true(!oc_amiga_ws_ping(&ws, (const unsigned char *)"term", 4U, NULL, NULL),
        "stalled ping fails");
    expect_true(fake.now_ms - start >= 10000UL && fake.now_ms - start <= 10100UL,
        "stalled ping: about 10 s");
    expect_true(ws.send_failed, "stalled ping latches send_failed");
    connected(&ws);
    fake.stalled = 1;
    cancel_after = 3;
    start = fake.now_ms;
    expect_true(!oc_amiga_ws_ping(&ws, (const unsigned char *)"term", 4U, cancel_after_calls, NULL),
        "cancelled ping fails");
    expect_true(fake.now_ms - start <= 300UL, "a cancel ends the stalled ping at once");
    expect_true(ws.send_failed && ws.last_socket_result == OC_SOCKET_CANCELLED,
        "cancelled ping latches send_failed");
}

/* A PING of the peer while close waits for its CLOSE: no PONG follows our
 * CLOSE (and so no write can stall), close stays near three seconds. */
static void test_ping_inside_close_bounded(void)
{
    oc_amiga_ws ws;
    static const unsigned char peer_ping[] = { 0x89U, 0x00U };
    unsigned long start;
    connected(&ws);
    inbound(peer_ping, sizeof(peer_ping));
    /* The CLOSE goes out, then the peer would stop reading. */
    start = fake.now_ms;
    stall_after_first = 1;
    oc_amiga_ws_close(&ws, 1000U);
    expect_true(fake.now_ms - start <= 2100UL, "ping inside close: within the CLOSE's time");
    expect_true(fake.cancellable_sends == 1UL && fake.blocking_sends == 0UL,
        "ping inside close: only the CLOSE written");
    expect_true(fake.closes == 1UL, "pong inside close: socket closed");
    stall_after_first = 0;
}

static int all_zero(const unsigned char *data, size_t length)
{
    size_t i;
    for (i = 0U; i < length; i++)
        if (data[i] != 0U) return 0;
    return 1;
}

/* F-M7: after a frame that carried a secret (hello-ok with a device
 * token) the decoded bytes, the spare stream, the wire and the message
 * are wiped; the next, still unread frame stays and is read normally. */
static void test_wipe_spent_keeps_unread(void)
{
    static const unsigned char frames[] = {
        0x81, 0x04, 'T', 'O', 'K', 'N',
        0x81, 0x02, 'h', 'i'
    };
    oc_amiga_ws ws;
    connected(&ws);
    memset(stream_storage, 0xAA, sizeof(stream_storage));
    expect_true(oc_amiga_ws_send(&ws, OC_WS_OPCODE_TEXT, (const unsigned char *)"secret", 6U, NULL, NULL),
        "a frame goes out");
    expect_true(!all_zero(wire, sizeof(wire)), "the wire holds the sent frame");
    inbound(frames, sizeof(frames));
    expect_true(oc_amiga_ws_next(&ws, 10U, NULL, NULL) == OC_AMIGA_WS_MESSAGE &&
        ws.reader.message_length == 4U && memcmp(ws.reader.message, "TOKN", 4U) == 0, "first frame read");
    expect_true(ws.stream.length == sizeof(frames), "both frames buffered");
    oc_amiga_ws_wipe_spent(&ws);
    expect_true(all_zero(stream_storage, 6U), "decoded bytes wiped");
    expect_true(memcmp(stream_storage + 6, frames + 6, 4U) == 0, "unread frame kept");
    expect_true(all_zero(stream_storage + sizeof(frames), sizeof(stream_storage) - sizeof(frames)),
        "spare stream wiped");
    expect_true(all_zero(wire, sizeof(wire)), "wire wiped");
    expect_true(all_zero(message_storage, 4U), "message wiped");
    expect_true(oc_amiga_ws_next(&ws, 10U, NULL, NULL) == OC_AMIGA_WS_MESSAGE &&
        ws.reader.message_length == 2U && memcmp(ws.reader.message, "hi", 2U) == 0, "next frame still read");
    oc_amiga_ws_wipe_spent(NULL);
}

static int contains(const unsigned char *data, size_t length, const char *needle)
{
    size_t n = strlen(needle);
    size_t i;
    for (i = 0U; i + n <= length; i++)
        if (memcmp(data + i, needle, n) == 0) return 1;
    return 0;
}

/* F-M7 with decoding deferred (the terminal's copy, OC_WS_DEFER_CONSUME):
 * two frames read, so the stream still holds both at its front (consumed
 * and pending); a wipe takes both and keeps the third, unread one. The
 * plain copy has moved the first out already; it must hold there too. */
static void test_wipe_spent_after_two_frames(void)
{
    static const unsigned char frames[] = {
        0x81, 0x04, 'S', 'E', 'C', '1',
        0x81, 0x04, 'S', 'E', 'C', '2',
        0x81, 0x04, 'n', 'e', 'x', 't'
    };
    oc_amiga_ws ws;
    connected(&ws);
    memset(stream_storage, 0xAA, sizeof(stream_storage));
    inbound(frames, sizeof(frames));
    expect_true(oc_amiga_ws_next(&ws, 10U, NULL, NULL) == OC_AMIGA_WS_MESSAGE &&
        ws.reader.message_length == 4U && memcmp(ws.reader.message, "SEC1", 4U) == 0, "two frames: first read");
    expect_true(oc_amiga_ws_next(&ws, 10U, NULL, NULL) == OC_AMIGA_WS_MESSAGE &&
        ws.reader.message_length == 4U && memcmp(ws.reader.message, "SEC2", 4U) == 0, "two frames: second read");
#ifdef OC_WS_DEFER_CONSUME
    expect_true(ws.consumed == 6U && ws.pending == 6U, "two frames: both still at the front (deferred)");
#endif
    oc_amiga_ws_wipe_spent(&ws);
    expect_true(!contains(stream_storage, sizeof(stream_storage), "SEC1") &&
        !contains(stream_storage, sizeof(stream_storage), "SEC2"), "two frames: both wiped from the stream");
    expect_true(!contains(message_storage, 4U, "SEC2"), "two frames: message wiped");
    expect_true(oc_amiga_ws_next(&ws, 10U, NULL, NULL) == OC_AMIGA_WS_MESSAGE &&
        ws.reader.message_length == 4U && memcmp(ws.reader.message, "next", 4U) == 0, "two frames: third still read");
}

int main(void)
{
    test_close_handshake();
    test_close_stalled_peer_is_bounded();
    test_failed_send_skips_close();
    test_short_stream_latches();
    test_pong_not_blocking();
    test_pong_stalled_peer_is_bounded();
    test_tls_double_checks_keep_time();
    test_ping_bounded_and_cancellable();
    test_ping_inside_close_bounded();
    test_wipe_spent_keeps_unread();
    test_wipe_spent_after_two_frames();
    if (failures != 0) {
        fprintf(stderr, "%d test(s) failed\n", failures);
        return 1;
    }
    printf("all ws_amiga tests passed\n");
    return 0;
}
