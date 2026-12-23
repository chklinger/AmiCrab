#include <stdio.h>
#include <string.h>

#include "openclaw/oc_http.h"
#include "openclaw/oc_stream.h"

static int failures = 0;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

static void test_accept(void)
{
    char output[32];
    expect_true(
        oc_http_websocket_accept("dGhlIHNhbXBsZSBub25jZQ==", output, sizeof(output)) == OC_HTTP_OK,
        "WebSocket accept computes");
    expect_true(strcmp(output, "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") == 0, "WebSocket accept matches RFC 6455");
}

static void test_upgrade(void)
{
    const char *response;
    const char *bad_response;
    char request[512];
    size_t header_length;
    response = "HTTP/1.1 101 Switching Protocols\r\n"
        "upgrade: WebSocket\r\n"
        "Connection: keep-alive, Upgrade\r\n"
        "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n\r\nextra";
    expect_true(
        oc_http_build_websocket_upgrade(request, sizeof(request), "gateway.local:18789", "/", "dGhlIHNhbXBsZSBub25jZQ==") == OC_HTTP_OK,
        "upgrade request builds");
    expect_true(strstr(request, "GET / HTTP/1.1\r\n") == request, "upgrade request line");
    expect_true(strstr(request, "Sec-WebSocket-Version: 13\r\n\r\n") != NULL, "upgrade request terminates");
    expect_true(
        oc_http_build_websocket_upgrade(request, sizeof(request), "safe\r\nInjected: yes", "/", "key") == OC_HTTP_INVALID_ARGUMENT,
        "upgrade request rejects header injection");
    expect_true(
        oc_http_validate_websocket_upgrade(response, strlen(response), "dGhlIHNhbXBsZSBub25jZQ==", &header_length) == OC_HTTP_OK,
        "upgrade response validates");
    expect_true(header_length + 5U == strlen(response), "upgrade leaves coalesced frame bytes");
    expect_true(
        oc_http_validate_websocket_upgrade(response, 20U, "dGhlIHNhbXBsZSBub25jZQ==", &header_length) == OC_HTTP_INCOMPLETE,
        "partial upgrade waits for more");
    bad_response = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: wrong\r\n\r\n";
    expect_true(
        oc_http_validate_websocket_upgrade(
            bad_response, strlen(bad_response), "dGhlIHNhbXBsZSBub25jZQ==", &header_length) == OC_HTTP_BAD_ACCEPT,
        "wrong accept rejected");
}

static void test_stream(void)
{
    unsigned char storage[32];
    oc_stream_buffer stream;
    size_t header_length;
    oc_stream_init(&stream, storage, sizeof(storage));
    expect_true(oc_stream_append(&stream, (const unsigned char *)"HTTP\r\n", 6U) == OC_STREAM_OK, "stream first chunk");
    expect_true(!oc_stream_find_http_end(&stream, &header_length), "stream header incomplete");
    expect_true(oc_stream_append(&stream, (const unsigned char *)"\r\nXYZ", 5U) == OC_STREAM_OK, "stream second chunk");
    expect_true(oc_stream_find_http_end(&stream, &header_length) && header_length == 8U, "stream finds header boundary");
    expect_true(oc_stream_consume(&stream, header_length) == OC_STREAM_OK, "stream consumes header");
    expect_true(stream.length == 3U && memcmp(stream.data, "XYZ", 3U) == 0, "stream preserves coalesced payload");
    expect_true(oc_stream_append(&stream, storage, sizeof(storage)) == OC_STREAM_FULL, "stream overflow rejected");
}

int main(void)
{
    test_accept();
    test_upgrade();
    test_stream();
    if (failures != 0) {
        fprintf(stderr, "%d test(s) failed\n", failures);
        return 1;
    }
    printf("all HTTP transport tests passed\n");
    return 0;
}
