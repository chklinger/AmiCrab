/*
 * The Gateway media request and its response (oc_media_fetch, 0.9.31):
 * only the authenticated media route, the token only in its header line,
 * strict response checks (200 only, image/png or image/jpeg, identity,
 * bounded, chunked or sized) and safe sources only.
 */
#include <stdio.h>
#include <string.h>

#include "openclaw/oc_chat.h"
#include "openclaw/oc_media_fetch.h"

static unsigned int failures;
static unsigned int checks;

#define CHECK(condition) check((condition) != 0, #condition, __LINE__)

static void check(int ok, const char *text, int line)
{
    checks++;
    if (ok) return;
    failures++;
    printf("FAIL line %d: %s\n", line, text);
}

static char request[OC_MEDIA_FETCH_REQUEST_CAPACITY];
static unsigned char body[4096];
static oc_media_fetch_response response;

static void test_sources(void)
{
    CHECK(oc_chat_media_source_valid("media://inbound/7f3c2a.png"));
    CHECK(oc_chat_media_source_valid("media://inbound/amicrab-screenshot-1_ab.c-d.jpg"));
    CHECK(!oc_chat_media_source_valid("media://inbound/"));
    CHECK(!oc_chat_media_source_valid("media://inbound/.."));
    CHECK(!oc_chat_media_source_valid("media://inbound/."));
    CHECK(!oc_chat_media_source_valid("media://inbound/a/b.png"));
    CHECK(!oc_chat_media_source_valid("media://inbound/a%2Fb.png"));
    CHECK(!oc_chat_media_source_valid("media://inbound/a b.png"));
    CHECK(!oc_chat_media_source_valid("media://inbound/a\\b.png"));
    CHECK(!oc_chat_media_source_valid("media://inbound/x.png?y=1"));
    CHECK(!oc_chat_media_source_valid("media://outbound/x.png"));
    CHECK(!oc_chat_media_source_valid("MEDIA://inbound/x.png"));
    CHECK(!oc_chat_media_source_valid("http://evil.example/x.png"));
    CHECK(!oc_chat_media_source_valid("/api/chat/media/outgoing/agent%3Amain%3Amain/m2/full"));
    CHECK(!oc_chat_media_source_valid("/etc/passwd"));
    CHECK(!oc_chat_media_source_valid(NULL));
    CHECK(oc_chat_message_id_valid("msg-2"));
    CHECK(oc_chat_message_id_valid("agent:main:main:42"));
    CHECK(!oc_chat_message_id_valid(""));
    CHECK(!oc_chat_message_id_valid("a/b"));
    CHECK(!oc_chat_message_id_valid("a\r\nX-Evil: 1"));
}

static void test_request(void)
{
    char auth[256];
    CHECK(oc_media_fetch_request(request, sizeof(request), "192.168.1.5", 18789U, 0,
        "media://inbound/ab_c.png", "agent:main:main", "msg-7", "AmiCrab"));
    CHECK(strncmp(request, "GET /__openclaw__/assistant-media?source=media%3A%2F%2Finbound%2Fab_c.png"
        "&sessionKey=agent%3Amain%3Amain&messageId=msg-7 HTTP/1.1\r\nHost: 192.168.1.5:18789\r\n", 155U) == 0);
    CHECK(strstr(request, "Accept: image/png, image/jpeg\r\n") != NULL);
    CHECK(strstr(request, "Connection: close\r\n") != NULL);
    CHECK(strstr(request, "Authorization") == NULL && strstr(request, "token") == NULL);
    /* The default port is left out; the request does not end yet. */
    CHECK(oc_media_fetch_request(request, sizeof(request), "gw.local", 443U, 1,
        "media://inbound/x.jpg", "main", "m1", NULL));
    CHECK(strstr(request, "Host: gw.local\r\n") != NULL);
    CHECK(strstr(request, "\r\n\r\n") == NULL);
    /* Nothing unsafe is ever put into a request. */
    CHECK(!oc_media_fetch_request(request, sizeof(request), "gw.local", 443U, 1,
        "http://evil/x.png", "main", "m1", NULL) && request[0] == '\0');
    CHECK(!oc_media_fetch_request(request, sizeof(request), "gw.local\r\nX: y", 443U, 1,
        "media://inbound/x.jpg", "main", "m1", NULL));
    CHECK(!oc_media_fetch_request(request, sizeof(request), "gw.local", 443U, 1,
        "media://inbound/x.jpg", "ma in", "m1", NULL));
    CHECK(!oc_media_fetch_request(request, sizeof(request), "gw.local", 0U, 1,
        "media://inbound/x.jpg", "main", "m1", NULL));
    CHECK(!oc_media_fetch_request(request, 40U, "gw.local", 443U, 1,
        "media://inbound/x.jpg", "main", "m1", NULL));
    CHECK(oc_media_fetch_auth_line(auth, sizeof(auth), "dev-token_1") &&
        strcmp(auth, "Authorization: Bearer dev-token_1\r\n\r\n") == 0);
    CHECK(!oc_media_fetch_auth_line(auth, sizeof(auth), ""));
    CHECK(!oc_media_fetch_auth_line(auth, sizeof(auth), "a\r\nb"));
    CHECK(!oc_media_fetch_auth_line(auth, 20U, "dev-token_1") && auth[0] == '\0');
}

static oc_media_fetch_status feed_all(const char *text, size_t piece)
{
    oc_media_fetch_status status;
    size_t length;
    size_t at;
    oc_media_fetch_response_init(&response, body, sizeof(body));
    length = strlen(text);
    status = OC_MEDIA_FETCH_MORE;
    for (at = 0U; at < length && status == OC_MEDIA_FETCH_MORE; at += piece) {
        size_t n;
        n = length - at < piece ? length - at : piece;
        status = oc_media_fetch_feed(&response, (const unsigned char *)text + at, n);
    }
    if (status == OC_MEDIA_FETCH_MORE) status = oc_media_fetch_finish(&response);
    return status;
}

static void test_response(void)
{
    static const size_t pieces[4] = { 1U, 3U, 17U, 4096U };
    unsigned int i;
    for (i = 0U; i < 4U; i++) {
        CHECK(feed_all("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: 5\r\n\r\nPNGxyEXTRA",
            pieces[i]) == OC_MEDIA_FETCH_DONE && response.length == 5U &&
            memcmp(body, "PNGxy", 5U) == 0 && response.type == OC_MEDIA_FETCH_TYPE_PNG);
        CHECK(feed_all("HTTP/1.1 200 OK\r\ncontent-type: image/jpeg; charset=binary\r\n"
            "Transfer-Encoding: chunked\r\nCache-Control: private\r\n\r\n4;x=y\r\nJPEG\r\nA\r\n0123456789\r\n"
            "0\r\nX-Trailer: 1\r\n\r\n", pieces[i]) == OC_MEDIA_FETCH_DONE && response.length == 14U &&
            memcmp(body, "JPEG0123456789", 14U) == 0 && response.type == OC_MEDIA_FETCH_TYPE_JPEG);
    }
    /* Without a length the body ends with the connection. */
    CHECK(feed_all("HTTP/1.0 200 OK\r\nContent-Type: image/png\r\n\r\nabc", 7U) == OC_MEDIA_FETCH_DONE &&
        response.length == 3U);
    /* A redirect is never followed; nothing but 200 is taken. */
    CHECK(feed_all("HTTP/1.1 302 Found\r\nLocation: http://evil/\r\n\r\n", 5U) == OC_MEDIA_FETCH_REFUSED);
    CHECK(feed_all("HTTP/1.1 401 Unauthorized\r\n\r\n", 5U) == OC_MEDIA_FETCH_REFUSED);
    CHECK(feed_all("HTTP/1.1 404 Not Found\r\n\r\n", 5U) == OC_MEDIA_FETCH_REFUSED);
    CHECK(feed_all("HTTP/1.1 206 Partial\r\nContent-Type: image/png\r\n\r\n", 5U) == OC_MEDIA_FETCH_REFUSED);
    /* Other types and encodings are refused. */
    CHECK(feed_all("HTTP/1.1 200 OK\r\nContent-Type: image/webp\r\n\r\nRIFF", 5U) == OC_MEDIA_FETCH_REFUSED);
    CHECK(feed_all("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n<html>", 5U) == OC_MEDIA_FETCH_REFUSED);
    CHECK(feed_all("HTTP/1.1 200 OK\r\n\r\nPNG", 5U) == OC_MEDIA_FETCH_REFUSED);
    CHECK(feed_all("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Encoding: gzip\r\n\r\nx", 5U) ==
        OC_MEDIA_FETCH_REFUSED);
    CHECK(feed_all("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nTransfer-Encoding: gzip, chunked\r\n\r\n",
        5U) == OC_MEDIA_FETCH_REFUSED);
    /* Bounds: a length above the buffer or the limit, a body that grows. */
    CHECK(feed_all("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: 5000\r\n\r\n", 9U) ==
        OC_MEDIA_FETCH_REFUSED);
    CHECK(feed_all("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: 99999999999\r\n\r\n", 9U) ==
        OC_MEDIA_FETCH_MALFORMED);
    CHECK(feed_all("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nTransfer-Encoding: chunked\r\n\r\n"
        "FFFFFF\r\n", 9U) == OC_MEDIA_FETCH_REFUSED);
    {
        static char big[6000];
        size_t at;
        strcpy(big, "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\n\r\n");
        for (at = strlen(big); at < sizeof(big) - 1U; at++) big[at] = 'x';
        big[sizeof(big) - 1U] = '\0';
        CHECK(feed_all(big, 512U) == OC_MEDIA_FETCH_REFUSED);
    }
    /* Malformed. */
    CHECK(feed_all("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: 1\r\nContent-Length: 1\r\n\r\nx",
        5U) == OC_MEDIA_FETCH_MALFORMED);
    CHECK(feed_all("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nTransfer-Encoding: chunked\r\n"
        "Content-Length: 4\r\n\r\n", 5U) == OC_MEDIA_FETCH_MALFORMED);
    CHECK(feed_all("SSH-2.0-OpenSSH\r\n\r\n", 5U) == OC_MEDIA_FETCH_MALFORMED);
    CHECK(feed_all("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: 9\r\n\r\nshort", 5U) ==
        OC_MEDIA_FETCH_MALFORMED);
    CHECK(feed_all("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nTransfer-Encoding: chunked\r\n\r\n4\r\nab",
        5U) == OC_MEDIA_FETCH_MALFORMED);
    CHECK(feed_all("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n",
        5U) == OC_MEDIA_FETCH_MALFORMED);
    CHECK(feed_all("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\n", 5U) == OC_MEDIA_FETCH_MALFORMED);
    {
        static char head[9000];
        size_t at;
        strcpy(head, "HTTP/1.1 200 OK\r\nX: ");
        for (at = strlen(head); at < sizeof(head) - 1U; at++) head[at] = 'y';
        head[sizeof(head) - 1U] = '\0';
        CHECK(feed_all(head, 1000U) == OC_MEDIA_FETCH_MALFORMED);
    }
}

/* #113: tick count as src/oc_media_amiga.c computes it, in 32 bits. */
static unsigned long media_ticks(unsigned long days, unsigned long minute, unsigned long tick)
{
    return (days * 4320000UL + minute * 3000UL + tick) & 0xFFFFFFFFUL;
}

/* Seconds `offset` from 2026-12-30 16:43:46.56 (the wrap: day 17895,
 * minute 1003, tick 2328), as ticks. */
static unsigned long wrap_ticks(long offset)
{
    long tick = 2328L + offset * 50L;
    long minute = 1003L;
    long day = 17895L;
    while (tick < 0L) { tick += 3000L; minute--; }
    while (tick >= 3000L) { tick -= 3000L; minute++; }
    while (minute < 0L) { minute += 1440L; day--; }
    while (minute >= 1440L) { minute -= 1440L; day++; }
    return media_ticks((unsigned long)day, (unsigned long)minute, (unsigned long)tick);
}

static int media_passed(long set, unsigned long limit_ticks, long check)
{
    unsigned long deadline = (wrap_ticks(set) + limit_ticks) & 0xFFFFFFFFUL;
    return oc_media_fetch_deadline_passed(wrap_ticks(check), deadline);
}

static void test_deadline_wrap(void)
{
    const unsigned long send = 20UL * 50UL;   /* MEDIA_SEND_TICKS */
    const unsigned long answer = 60UL * 50UL; /* MEDIA_ANSWER_TICKS */
    CHECK(wrap_ticks(0L) == 0UL && wrap_ticks(-1L) == 0xFFFFFFFFUL - 49UL);
    /* An ordinary day. */
    CHECK(!media_passed(-30L * 86400L, send, -30L * 86400L + 5L));
    CHECK(media_passed(-30L * 86400L, send, -30L * 86400L + 25L));
    /* Set 10 s before the wrap: the deadline itself wraps to a small
     * value, so the old plain > ended the fetch at once. Not any more ... */
    CHECK(!media_passed(-10L, send, -9L));
    CHECK(!media_passed(-10L, send, 5L));
    CHECK(!media_passed(-10L, send, 9L));
    CHECK(media_passed(-10L, send, 11L));
    CHECK(media_passed(-10L, send, 3600L));
    /* ... nor missed: set 30 s before, checked well after. */
    CHECK(media_passed(-30L, send, 10L));
    CHECK(!media_passed(-50L, answer, -45L));
    CHECK(!media_passed(-50L, answer, 9L));
    CHECK(media_passed(-50L, answer, 11L));
    /* Exactly at the deadline it is not yet past (like the old >). */
    CHECK(!oc_media_fetch_deadline_passed(1000UL, 1000UL));
    CHECK(oc_media_fetch_deadline_passed(1001UL, 1000UL));
    CHECK(oc_media_fetch_deadline_passed(5UL, 0xFFFFFFF0UL));
    CHECK(!oc_media_fetch_deadline_passed(0xFFFFFFF0UL, 5UL));
}

int main(void)
{
    test_sources();
    test_request();
    test_response();
    test_deadline_wrap();
    if (failures != 0U) {
        printf("media fetch: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("media fetch tests passed (%u checks)\n", checks);
    return 0;
}
