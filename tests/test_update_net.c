#include <stdio.h>
#include <string.h>

#include "openclaw/oc_update_net.h"

static int failures = 0;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

static void test_url(void)
{
    oc_update_url url;
    expect_true(oc_update_url_parse("http://192.0.2.10:19380/amicrab/", &url) && !url.secure &&
        strcmp(url.host, "192.0.2.10") == 0 && url.port == 19380U && strcmp(url.path, "/amicrab/") == 0, "LAN URL");
    expect_true(oc_update_url_parse("https://GitHub.com", &url) && url.secure && url.port == 443U &&
        strcmp(url.host, "github.com") == 0 && strcmp(url.path, "/") == 0, "host lowercased, root path");
    expect_true(!oc_update_url_parse("http://user:pw@nas/x", &url), "user information refused");
    expect_true(!oc_update_url_parse("http://nas@evil/x", &url), "user name refused");
    expect_true(!oc_update_url_parse("ftp://nas/x", &url) && !oc_update_url_parse("HTTP://nas/x", &url) &&
        !oc_update_url_parse("file:///x", &url), "only http and https");
    expect_true(!oc_update_url_parse("http://nas:0/x", &url) && !oc_update_url_parse("http://nas:65536/", &url) &&
        !oc_update_url_parse("http://nas:/", &url) && !oc_update_url_parse("http://nas:80x/", &url), "ports");
    expect_true(!oc_update_url_parse("http://nas/a b", &url) && !oc_update_url_parse("http://nas/a\r\nX: y", &url) &&
        !oc_update_url_parse("http://nas/a\"b", &url) && !oc_update_url_parse("http://nas/a#f", &url) &&
        !oc_update_url_parse("http://[::1]/", &url) && !oc_update_url_parse("http:///x", &url) &&
        !oc_update_url_parse("http://.nas/", &url) && !oc_update_url_parse("http://na..s/", &url), "bad characters");
    expect_true(oc_update_url_parse("https://objects.githubusercontent.com/a/b?x=1&y=%2F", &url) &&
        strcmp(url.path, "/a/b?x=1&y=%2F") == 0, "query kept");
}

static void test_drawer(void)
{
    expect_true(oc_update_drawer_valid("NAS:AmiCrab/Updates") && oc_update_drawer_valid("Work:") &&
        oc_update_drawer_valid("SMB0:Amiga Updates"), "drawers");
    expect_true(!oc_update_drawer_valid("AmiCrab") && !oc_update_drawer_valid(":x") && !oc_update_drawer_valid("A:B:C") &&
        !oc_update_drawer_valid("Work:x/") && !oc_update_drawer_valid("Work:#?") && !oc_update_drawer_valid("Work:a\"b") &&
        !oc_update_drawer_valid("Work:/x") && !oc_update_drawer_valid("Work:a//b") && !oc_update_drawer_valid("") &&
        !oc_update_drawer_valid("Work:a\nb"), "drawer refusals");
}

static void test_locate(void)
{
    oc_update_prefs prefs;
    oc_update_offer offer;
    oc_update_location location;
    oc_update_prefs_defaults(&prefs);
    memset(&offer, 0, sizeof(offer));
    strcpy(offer.archive, "AmiCrab-0.9.38-Workbench.lha");
    strcpy(offer.tag, "v0.9.38");
    expect_true(oc_update_locate(&prefs, NULL, &location) == OC_UPDATE_LOCATE_OK && location.url.secure &&
        strcmp(location.url.host, "github.com") == 0 &&
        strcmp(location.url.path, "/chklinger/AmiCrab/releases/latest/download/AmiCrab-Update.txt") == 0,
        "GitHub manifest");
    expect_true(oc_update_locate(&prefs, &offer, &location) == OC_UPDATE_LOCATE_OK &&
        strcmp(location.url.path, "/chklinger/AmiCrab/releases/download/v0.9.38/AmiCrab-0.9.38-Workbench.lha") == 0,
        "GitHub archive by tag");
    prefs.source = OC_UPDATE_SOURCE_HTTP;
    expect_true(oc_update_locate(&prefs, NULL, &location) == OC_UPDATE_LOCATE_NO_SOURCE, "HTTP without URL");
    strcpy(prefs.url, "http://127.0.0.1:19380/u");
    expect_true(oc_update_locate(&prefs, NULL, &location) == OC_UPDATE_LOCATE_OK && !location.is_drawer &&
        strcmp(location.url.path, "/u/AmiCrab-Update.txt") == 0 && location.url.port == 19380U, "HTTP manifest");
    strcpy(prefs.url, "http://127.0.0.1:19380/u/");
    expect_true(oc_update_locate(&prefs, &offer, &location) == OC_UPDATE_LOCATE_OK &&
        strcmp(location.url.path, "/u/AmiCrab-0.9.38-Workbench.lha") == 0, "HTTP archive");
    strcpy(prefs.url, "http://127.0.0.1/u?x=1");
    expect_true(oc_update_locate(&prefs, NULL, &location) == OC_UPDATE_LOCATE_BAD_SOURCE, "HTTP base with query");
    strcpy(prefs.url, "http://a:b@127.0.0.1/u");
    expect_true(oc_update_locate(&prefs, NULL, &location) == OC_UPDATE_LOCATE_BAD_SOURCE, "credentials in URL");
    prefs.source = OC_UPDATE_SOURCE_DRAWER;
    expect_true(oc_update_locate(&prefs, NULL, &location) == OC_UPDATE_LOCATE_NO_SOURCE, "drawer missing");
    strcpy(prefs.drawer, "NAS:Updates");
    expect_true(oc_update_locate(&prefs, NULL, &location) == OC_UPDATE_LOCATE_OK && location.is_drawer &&
        strcmp(location.path, "NAS:Updates/AmiCrab-Update.txt") == 0, "drawer manifest");
    strcpy(prefs.drawer, "NAS:");
    expect_true(oc_update_locate(&prefs, &offer, &location) == OC_UPDATE_LOCATE_OK &&
        strcmp(location.path, "NAS:AmiCrab-0.9.38-Workbench.lha") == 0, "volume root");
    strcpy(offer.archive, "../x.lha");
    expect_true(oc_update_locate(&prefs, &offer, &location) == OC_UPDATE_LOCATE_BAD_SOURCE, "unsafe archive name");
}

static void test_redirects(void)
{
    oc_update_url from;
    oc_update_url to;
    (void)oc_update_url_parse("https://github.com/chklinger/AmiCrab/releases/latest/download/AmiCrab-Update.txt", &from);
    expect_true(oc_update_redirect(OC_UPDATE_SOURCE_GITHUB, &from,
        "https://github.com/chklinger/AmiCrab/releases/download/v0.9.38/AmiCrab-Update.txt", 1U, &to) &&
        strcmp(to.host, "github.com") == 0, "GitHub to GitHub");
    expect_true(oc_update_redirect(OC_UPDATE_SOURCE_GITHUB, &from,
        "https://release-assets.githubusercontent.com/github-production-release-asset/1?sp=r&sig=abc%3D", 2U, &to) &&
        strcmp(to.host, "release-assets.githubusercontent.com") == 0, "GitHub to its asset host");
    expect_true(oc_update_redirect(OC_UPDATE_SOURCE_GITHUB, &from, "/chklinger/AmiCrab/x", 1U, &to) &&
        strcmp(to.host, "github.com") == 0 && to.secure && strcmp(to.path, "/chklinger/AmiCrab/x") == 0, "relative");
    expect_true(!oc_update_redirect(OC_UPDATE_SOURCE_GITHUB, &from, "http://github.com/x", 1U, &to) &&
        to.host[0] == '\0', "no downgrade to http");
    expect_true(!oc_update_redirect(OC_UPDATE_SOURCE_GITHUB, &from, "https://evil.example/x", 1U, &to), "foreign host");
    expect_true(!oc_update_redirect(OC_UPDATE_SOURCE_GITHUB, &from, "https://github.com.evil.example/x", 1U, &to),
        "lookalike host");
    expect_true(!oc_update_redirect(OC_UPDATE_SOURCE_GITHUB, &from, "https://github.com:8443/x", 1U, &to), "other port");
    expect_true(!oc_update_redirect(OC_UPDATE_SOURCE_GITHUB, &from, "//evil.example/x", 1U, &to),
        "scheme-relative refused");
    expect_true(!oc_update_redirect(OC_UPDATE_SOURCE_GITHUB, &from, "https://github.com/x", 6U, &to) &&
        !oc_update_redirect(OC_UPDATE_SOURCE_GITHUB, &from, "https://github.com/x", 0U, &to), "hop limit");
    expect_true(!oc_update_redirect(OC_UPDATE_SOURCE_HTTP, &from, "https://github.com/x", 1U, &to) &&
        !oc_update_redirect(OC_UPDATE_SOURCE_DRAWER, &from, "https://github.com/x", 1U, &to), "LAN never redirects");
    (void)oc_update_url_parse("http://github.com/x", &from);
    expect_true(!oc_update_redirect(OC_UPDATE_SOURCE_GITHUB, &from, "/y", 1U, &to), "never from plain http");
    expect_true(!oc_update_github_host("githubusercontent.com") && oc_update_github_host("objects.githubusercontent.com"),
        "host list");
}

static void test_request(void)
{
    oc_update_url url;
    char request[OC_UPDATE_REQUEST_MAX];
    (void)oc_update_url_parse("http://127.0.0.1:19380/u/AmiCrab-Update.txt", &url);
    expect_true(oc_update_request(request, sizeof(request), &url, "AmiCrab/0.9.38") &&
        strcmp(request, "GET /u/AmiCrab-Update.txt HTTP/1.1\r\nHost: 127.0.0.1:19380\r\nUser-Agent: AmiCrab/0.9.38\r\n"
            "Accept: */*\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n") == 0, "exact request");
    expect_true(strstr(request, "Authorization") == NULL && strstr(request, "Cookie") == NULL, "no credentials");
    (void)oc_update_url_parse("https://github.com/x", &url);
    expect_true(oc_update_request(request, sizeof(request), &url, "Ami\r\nCookie: x") &&
        strstr(request, "Host: github.com\r\n") != NULL && strstr(request, "Cookie") == NULL &&
        strstr(request, "User-Agent: AmiCrab\r\n") != NULL, "default port omitted; agent sanitized");
    strcpy(url.path, "/a b");
    expect_true(!oc_update_request(request, sizeof(request), &url, NULL), "bad path refused");
    (void)oc_update_url_parse("https://github.com/x", &url);
    expect_true(!oc_update_request(request, 40U, &url, NULL) && request[0] == '\0', "too small");
}

typedef struct sink_state {
    unsigned char data[256];
    size_t length;
    int fail;
} sink_state;

static int sink(void *user, const unsigned char *data, size_t length)
{
    sink_state *s;
    s = (sink_state *)user;
    if (s->fail) return 1;
    if (s->length + length > sizeof(s->data)) return 1;
    memcpy(s->data + s->length, data, length);
    s->length += length;
    return 0;
}

static oc_update_http_status feed_all(oc_update_response *r, const char *text, int bytewise)
{
    oc_update_http_status status;
    size_t i;
    size_t n;
    n = strlen(text);
    if (!bytewise) return oc_update_response_feed(r, (const unsigned char *)text, n);
    status = OC_UPDATE_HTTP_MORE;
    for (i = 0U; i < n && status == OC_UPDATE_HTTP_MORE; i++)
        status = oc_update_response_feed(r, (const unsigned char *)text + i, 1U);
    return status;
}

static void test_response(void)
{
    static oc_update_response r;
    sink_state s;
    int bytewise;
    for (bytewise = 0; bytewise < 2; bytewise++) {
        memset(&s, 0, sizeof(s));
        oc_update_response_init(&r, 100UL, sink, &s);
        expect_true(feed_all(&r, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\nSet-Cookie: a=b\r\n\r\nhelloEXTRA", bytewise) ==
            OC_UPDATE_HTTP_DONE && s.length == 5U && memcmp(s.data, "hello", 5U) == 0, "content length");
        memset(&s, 0, sizeof(s));
        oc_update_response_init(&r, 100UL, sink, &s);
        expect_true(feed_all(&r, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n2;x=y\r\nde\r\n0\r\nT: 1\r\n\r\n",
            bytewise) == OC_UPDATE_HTTP_DONE && s.length == 5U && memcmp(s.data, "abcde", 5U) == 0, "chunked");
    }
    memset(&s, 0, sizeof(s));
    oc_update_response_init(&r, 100UL, sink, &s);
    expect_true(feed_all(&r, "HTTP/1.1 302 Found\r\nLocation: https://github.com/x\r\nContent-Length: 0\r\n\r\n", 0) ==
        OC_UPDATE_HTTP_REDIRECT && strcmp(r.location, "https://github.com/x") == 0 && s.length == 0U, "redirect");
    oc_update_response_init(&r, 100UL, sink, &s);
    expect_true(feed_all(&r, "HTTP/1.1 302 Found\r\n\r\n", 0) == OC_UPDATE_HTTP_REFUSED, "redirect without Location");
    oc_update_response_init(&r, 100UL, sink, &s);
    expect_true(feed_all(&r, "HTTP/1.1 404 Not Found\r\n\r\n", 0) == OC_UPDATE_HTTP_REFUSED && r.status == 404, "404");
    oc_update_response_init(&r, 4UL, sink, &s);
    expect_true(feed_all(&r, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\n", 0) == OC_UPDATE_HTTP_TOO_LARGE,
        "declared length above the limit");
    memset(&s, 0, sizeof(s));
    oc_update_response_init(&r, 4UL, sink, &s);
    expect_true(feed_all(&r, "HTTP/1.1 200 OK\r\n\r\nhello", 0) == OC_UPDATE_HTTP_TOO_LARGE, "body above the limit");
    oc_update_response_init(&r, 4UL, sink, &s);
    expect_true(feed_all(&r, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n10\r\n", 0) == OC_UPDATE_HTTP_TOO_LARGE,
        "chunk above the limit");
    oc_update_response_init(&r, 100UL, sink, &s);
    expect_true(feed_all(&r, "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\n\r\n", 0) == OC_UPDATE_HTTP_REFUSED, "gzip");
    oc_update_response_init(&r, 100UL, sink, &s);
    expect_true(feed_all(&r, "HTTP/1.1 200 OK\r\nContent-Length: 1\r\nContent-Length: 1\r\n\r\n", 0) ==
        OC_UPDATE_HTTP_MALFORMED, "two lengths");
    oc_update_response_init(&r, 100UL, sink, &s);
    expect_true(feed_all(&r, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nTransfer-Encoding: chunked\r\n\r\n", 0) ==
        OC_UPDATE_HTTP_MALFORMED, "length and chunked");
    oc_update_response_init(&r, 100UL, sink, &s);
    expect_true(feed_all(&r, "SSH-2.0-x\r\n\r\n", 0) == OC_UPDATE_HTTP_MALFORMED, "not HTTP");
    memset(&s, 0, sizeof(s));
    s.fail = 1;
    oc_update_response_init(&r, 100UL, sink, &s);
    expect_true(feed_all(&r, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nab", 0) == OC_UPDATE_HTTP_SINK_FAILED, "sink");
    memset(&s, 0, sizeof(s));
    oc_update_response_init(&r, 100UL, sink, &s);
    expect_true(feed_all(&r, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhel", 0) == OC_UPDATE_HTTP_MORE &&
        oc_update_response_finish(&r) == OC_UPDATE_HTTP_MALFORMED, "short body");
    oc_update_response_init(&r, 100UL, sink, &s);
    expect_true(feed_all(&r, "HTTP/1.1 200 OK\r\n\r\nab", 0) == OC_UPDATE_HTTP_MORE &&
        oc_update_response_finish(&r) == OC_UPDATE_HTTP_DONE, "body until close");
}

/* #53: the request's phases each have a budget, the handshake the long
 * one, and the deadline holds across the wrap of the 32-bit tick clock. */
static void test_deadlines(void)
{
    expect_true(OC_UPDATE_TLS_TICKS >= 3UL * OC_UPDATE_CONNECT_TICKS, "the handshake has the long budget");
    expect_true(OC_UPDATE_CONNECT_TICKS == 30UL * 50UL && OC_UPDATE_SEND_TICKS == 30UL * 50UL,
        "connect and send keep 30 s each");
    expect_true(!oc_update_deadline_passed(1000UL, 1000UL), "deadline: not passed at it");
    expect_true(oc_update_deadline_passed(1001UL, 1000UL), "deadline: passed one tick after");
    expect_true(!oc_update_deadline_passed(999UL, 1000UL), "deadline: not passed before");
    /* Set close to the wrap: the deadline itself wrapped past zero. */
    expect_true(!oc_update_deadline_passed(0xFFFFFF00UL, (0xFFFFFF00UL + OC_UPDATE_TLS_TICKS) & 0xFFFFFFFFUL),
        "deadline: not passed when only the deadline wrapped");
    expect_true(oc_update_deadline_passed(0x00000200UL, 0xFFFFFF00UL), "deadline: passed across the wrap");
    expect_true(!oc_update_deadline_passed(0xFFFFFF00UL, 0x00000010UL), "deadline: before it across the wrap");
}

int main(void)
{
    test_deadlines();
    test_url();
    test_drawer();
    test_locate();
    test_redirects();
    test_request();
    test_response();
    if (failures > 0) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    printf("test_update_net: all tests passed\n");
    return 0;
}
