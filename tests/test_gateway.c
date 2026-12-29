#include <stdio.h>
#include <string.h>

#include "openclaw/oc_buffer.h"
#include "openclaw/oc_gateway.h"

static int failures = 0;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

static void test_json_escaping(void)
{
    char output[64];
    oc_buffer buffer;

    oc_buffer_init(&buffer, output, sizeof(output));
    oc_buffer_append_json_string(&buffer, "a\"b\\c\n");
    expect_true(oc_buffer_finish(&buffer), "JSON string fits");
    expect_true(strcmp(output, "\"a\\\"b\\\\c\\n\"") == 0, "JSON string escaping");
}

static void test_device_payload(void)
{
    char output[256];
    char short_output[8];
    oc_result result;

    result = oc_build_device_auth_payload_v3(
        output,
        sizeof(output),
        "device",
        OC_DEVICE_SCOPES_CSV,
        "456",
        "token",
        "nonce");
    expect_true(result == OC_OK, "device payload builds");
    expect_true(
        strcmp(
            output,
            "v3|device|openclaw-amiga|ui|operator|operator.read,operator.write|456|token|nonce|amigaos|amiga") == 0,
        "device payload matches v3 contract");
    result = oc_build_device_auth_payload_v3(
        short_output,
        sizeof(short_output),
        "device",
        "operator.read",
        "1",
        "token",
        "nonce");
    expect_true(result == OC_BUFFER_TOO_SMALL, "device payload detects short buffer");
    result = oc_build_device_auth_payload_v3(
        output,
        sizeof(output),
        "device",
        "operator.read",
        "1e3",
        "token",
        "nonce");
    expect_true(result == OC_INVALID_ARGUMENT, "device payload rejects non-decimal timestamp");
    result = oc_build_device_auth_payload_v3(
        output, sizeof(output), "device", OC_DEVICE_SCOPES_CSV, "01", "token", "nonce");
    expect_true(result == OC_INVALID_ARGUMENT, "device payload rejects leading-zero timestamp");
    result = oc_build_device_auth_payload_v3(
        output, sizeof(output), "device", OC_DEVICE_SCOPES_CSV, "12345678901234567", "token", "nonce");
    expect_true(result == OC_INVALID_ARGUMENT, "device payload bounds timestamp length");
}

static void test_connect_request(void)
{
    char output[1024];
    oc_connect_request request;
    oc_result result;

    request.request_id = "connect-1";
    request.client_version = "0.1.0";
    request.auth_token = "shared\"token";
    request.device_id = "device";
    request.public_key = "public";
    request.signature = "signature";
    request.signed_at_ms = "456";
    request.nonce = "nonce";
    request.display_name = NULL;
    result = oc_build_connect_request(output, sizeof(output), &request);
    expect_true(result == OC_OK, "connect request builds");
    expect_true(strstr(output, "\"displayName\":\"OpenClaw Amiga\"") != NULL,
        "connect keeps the historical label without a device name");
    {
        oc_gateway_frame gateway_frame;
        const char *legacy;
        const char *modern;
        legacy = "{\"type\":\"event\",\"event\":\"connect.challenge\",\"payload\":{\"nonce\":\"n\",\"ts\":1}}";
        modern = "{\"type\":\"event\",\"event\":\"connect.challenge\",\"payload\":{\"nonce\":\"n\",\"ts\":1,\"capabilities\":[\"other\",\"chat-device-label-v1\"]}}";
        expect_true(oc_decode_gateway_frame(legacy, strlen(legacy), &gateway_frame) == OC_OK &&
            !gateway_frame.supports_device_label, "legacy challenge does not negotiate a label");
        expect_true(oc_decode_gateway_frame(modern, strlen(modern), &gateway_frame) == OC_OK &&
            gateway_frame.supports_device_label, "new challenge negotiates a label");
    }
    request.display_name = "";
    expect_true(oc_build_connect_request(output, sizeof(output), &request) == OC_OK &&
        strstr(output, "\"displayName\":\"OpenClaw Amiga\"") != NULL,
        "an empty device name keeps the historical label");
    request.display_name = "Keller \"A3000\" \xC3\xA4";
    expect_true(oc_build_connect_request(output, sizeof(output), &request) == OC_OK &&
        strstr(output, "\"deviceLabel\":\"Keller \\\"A3000\\\" \xC3\xA4\"") != NULL,
        "connect sends the device name as one escaped JSON string");
    expect_true(strstr(output, "\"displayName\":\"OpenClaw Amiga\"") != NULL,
        "the separate label never replaces the sender name");
    request.display_name = NULL;
    expect_true(oc_build_connect_request(output, sizeof(output), &request) == OC_OK &&
        strstr(output, "\"deviceLabel\"") == NULL,
        "an older gateway does not receive the optional label field");
    expect_true(strstr(output, "\"id\":\"openclaw-amiga\"") != NULL, "connect uses Amiga client id");
    expect_true(strstr(output, "\"minProtocol\":4,\"maxProtocol\":4") != NULL, "connect pins protocol v4");
    expect_true(strstr(output, "\"token\":\"shared\\\"token\"") != NULL, "connect escapes token");
    expect_true(strstr(output, "\"scopes\":[\"operator.read\",\"operator.write\"]") != NULL, "connect requests least scopes");
}

static void test_chat_send_request(void)
{
    char output[512];
    oc_result result;

    result = oc_build_chat_send_request(
        output,
        sizeof(output),
        "req-2",
        "agent:main:main",
        "Hello, \"Amiga\"!\n",
        "idem-1");
    expect_true(result == OC_OK, "chat.send builds");
    expect_true(strstr(output, "\"method\":\"chat.send\"") != NULL, "chat.send method");
    expect_true(strstr(output, "Hello, \\\"Amiga\\\"!\\n") != NULL, "chat.send escapes message");
    expect_true(strstr(output, "\"idempotencyKey\":\"idem-1\"") != NULL, "chat.send idempotency key");
}

static void test_gateway_state(void)
{
    oc_gateway gateway;

    oc_gateway_init(&gateway);
    expect_true(gateway.state == OC_GATEWAY_DISCONNECTED, "initial state");
    expect_true(oc_gateway_socket_opened(&gateway) == OC_OK, "socket transition");
    expect_true(oc_gateway_challenge_received(&gateway) == OC_OK, "challenge transition");
    expect_true(oc_gateway_hello_received(&gateway) == OC_OK, "hello transition");
    expect_true(gateway.state == OC_GATEWAY_READY, "ready state");
    expect_true(oc_gateway_accept_event_sequence(&gateway, 10UL) == OC_OK, "first sequence");
    expect_true(oc_gateway_accept_event_sequence(&gateway, 11UL) == OC_OK, "next sequence");
    expect_true(oc_gateway_accept_event_sequence(&gateway, 13UL) == OC_SEQUENCE_GAP, "sequence gap");
    expect_true(gateway.state == OC_GATEWAY_BACKOFF, "gap retires connection");
}

/* #56: a decoded U+0000 would end the C string early, so a nonce, id or
 * event name with \u0000 would mean less than the Gateway sent (a nonce
 * signed short, an id matched by its prefix). Such frames are refused. */
static void test_decode_refuses_decoded_nul(void)
{
    static const char *const refused[] = {
        "{\"type\":\"event\",\"event\":\"connect.challenge\",\"payload\":{\"nonce\":\"n\\u0000x\",\"ts\":1}}",
        "{\"type\":\"event\",\"event\":\"connect.challenge\",\"payload\":{\"nonce\":\"n\",\"ts\":\"1\\u00002\"}}",
        "{\"type\":\"event\",\"event\":\"connect.challenge\\u0000\",\"payload\":{\"nonce\":\"n\",\"ts\":1}}",
        "{\"type\":\"event\\u0000\",\"event\":\"tick\"}",
        "{\"type\":\"res\",\"id\":\"req-1\\u0000-forged\",\"ok\":true}"
    };
    static const char *const accepted[] = {
        "{\"type\":\"event\",\"event\":\"connect.challenge\",\"payload\":{\"nonce\":\"n\\u0001x\",\"ts\":1}}",
        "{\"type\":\"res\",\"id\":\"req-1\\u00e4\",\"ok\":true}"
    };
    oc_gateway_frame frame;
    unsigned int i;
    for (i = 0U; i < sizeof(refused) / sizeof(refused[0]); i++) {
        char name[64];
        strcpy(name, "#56 frame with decoded NUL refused (0)");
        name[strlen(name) - 2U] = (char)('0' + i);
        expect_true(oc_decode_gateway_frame(refused[i], strlen(refused[i]), &frame) == OC_INVALID_ARGUMENT, name);
    }
    expect_true(oc_decode_gateway_frame(accepted[0], strlen(accepted[0]), &frame) == OC_OK &&
        strcmp(frame.nonce, "n\001x") == 0, "#56 other control escapes still decode");
    expect_true(oc_decode_gateway_frame(accepted[1], strlen(accepted[1]), &frame) == OC_OK &&
        strcmp(frame.id, "req-1\xC3\xA4") == 0 && frame.response_ok, "#56 non-ASCII escapes still decode");
}

int main(void)
{
    test_json_escaping();
    test_device_payload();
    test_connect_request();
    test_chat_send_request();
    test_gateway_state();
    test_decode_refuses_decoded_nul();
    if (failures != 0) {
        fprintf(stderr, "%d test(s) failed\n", failures);
        return 1;
    }
    printf("all gateway core tests passed\n");
    return 0;
}
