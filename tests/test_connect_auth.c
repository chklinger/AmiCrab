#include <stdio.h>
#include <string.h>

#include "openclaw/oc_connect_auth.h"
#include "openclaw/oc_gateway.h"
#include "openclaw/oc_identity.h"

static int failures = 0;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

/* Canonical vector: seed 00..1f with the payload fields from test_crypto, so
   the embedded signature must match the proven Ed25519 vector byte for byte.
   Split into fragments because C89 caps string literals at 509 bytes. */
static const char *const expected_request_parts[] = {
    "{\"type\":\"req\",\"id\":\"req-1\",\"method\":\"connect\",\"params\":{"
    "\"minProtocol\":4,\"maxProtocol\":4,\"client\":{\"id\":\"openclaw-amiga\","
    "\"displayName\":\"OpenClaw Amiga\",\"version\":\"0.1.0\","
    "\"platform\":\"amigaos\",\"deviceFamily\":\"amiga\",\"mode\":\"ui\"},"
    "\"caps\":[],\"role\":\"operator\","
    "\"scopes\":[\"operator.read\",\"operator.write\"],"
    "\"auth\":{\"token\":\"test-token\"},\"device\":{",
    "\"id\":\"56475aa75463474c0285df5dbf2bcab73da651358839e9b77481b2eab107708c\","
    "\"publicKey\":\"A6EHv_POEL4dcN0Y50vAmWfk1jCbpQ1fHdyGZBJVMbg\","
    "\"signature\":\"LNVoovjVOfOKxOURlYdJPpbmXWLA8uSuXHWOtRp1hscIIxDeUm0192FFPfovcGSjuhcdzxGfGTBnzUMHKApdBQ\","
    "\"signedAt\":1712345678901,\"nonce\":\"test-nonce\"}}}"
};

static char expected_request[1024];

static void make_expected_request(void)
{
    unsigned int i;
    expected_request[0] = '\0';
    for (i = 0U; i < sizeof(expected_request_parts) / sizeof(expected_request_parts[0]); i++) {
        strcat(expected_request, expected_request_parts[i]);
    }
}

static void make_identity(oc_identity *identity)
{
    unsigned char seed[OC_IDENTITY_SEED_BYTES];
    unsigned int i;
    for (i = 0U; i < OC_IDENTITY_SEED_BYTES; i++) seed[i] = (unsigned char)i;
    expect_true(oc_identity_from_seed(identity, seed) == OC_IDENTITY_OK,
        "identity derives from the 00..1f seed");
}

/* Recomputes the expected base64url signature for a token through the same
   shared modules, independently of the module under test. */
static void expected_signature_for_token(
    const oc_identity *identity,
    const char *token,
    char *text,
    size_t text_capacity)
{
    char payload[OC_CONNECT_AUTH_PAYLOAD_CAPACITY];
    char device_id[OC_IDENTITY_DEVICE_ID_CAPACITY];
    unsigned char signature[OC_IDENTITY_SIGNATURE_BYTES];
    expect_true(oc_identity_device_id(identity, device_id, sizeof(device_id)) == OC_IDENTITY_OK,
        "reference device id derives");
    expect_true(oc_build_device_auth_payload_v3(payload, sizeof(payload), device_id,
        OC_DEVICE_SCOPES_CSV, "1712345678901", token, "test-nonce") == OC_OK,
        "reference payload builds");
    expect_true(oc_identity_sign(identity, (const unsigned char *)payload,
        strlen(payload), signature) == OC_IDENTITY_OK, "reference payload signs");
    expect_true(oc_identity_signature_base64url(signature, text, text_capacity) ==
        OC_IDENTITY_OK, "reference signature encodes");
}

static void test_canonical_vector(void)
{
    oc_identity identity;
    char output[1024];
    make_identity(&identity);
    expect_true(oc_connect_auth_build_request(output, sizeof(output), &identity,
        "test-nonce", "1712345678901", "req-1", "0.1.0", "test-token") == OC_OK,
        "canonical connect request builds");
    expect_true(strcmp(output, expected_request) == 0,
        "canonical connect request matches the byte-exact vector");
}

static void test_empty_token(void)
{
    oc_identity identity;
    char output[1024];
    char signature_text[OC_IDENTITY_SIGNATURE_BASE64URL_CAPACITY];
    make_identity(&identity);
    expect_true(oc_connect_auth_build_request(output, sizeof(output), &identity,
        "test-nonce", "1712345678901", "req-1", "0.1.0", "") == OC_OK,
        "empty token connect request builds");
    expect_true(strstr(output, "\"auth\":{\"token\":\"\"}") != NULL,
        "empty token is emitted as an empty JSON string");
    expected_signature_for_token(&identity, "", signature_text, sizeof(signature_text));
    expect_true(strstr(output, signature_text) != NULL,
        "empty token signature covers the empty-token payload");
}

static void test_escaped_token(void)
{
    oc_identity identity;
    char output[1024];
    char signature_text[OC_IDENTITY_SIGNATURE_BASE64URL_CAPACITY];
    make_identity(&identity);
    expect_true(oc_connect_auth_build_request(output, sizeof(output), &identity,
        "test-nonce", "1712345678901", "req-1", "0.1.0", "a\"b\\c") == OC_OK,
        "escaped token connect request builds");
    expect_true(strstr(output, "\"auth\":{\"token\":\"a\\\"b\\\\c\"}") != NULL,
        "token quotes and backslashes are JSON-escaped");
    expected_signature_for_token(&identity, "a\"b\\c", signature_text, sizeof(signature_text));
    expect_true(strstr(output, signature_text) != NULL,
        "escaped token signature covers the raw unescaped token");
}

static void test_short_buffers(void)
{
    oc_identity identity;
    char output[1024];
    char long_token[OC_CONNECT_AUTH_PAYLOAD_CAPACITY + 64U];
    size_t exact;
    make_identity(&identity);
    exact = strlen(expected_request) + 1U;
    expect_true(oc_connect_auth_build_request(output, 16U, &identity,
        "test-nonce", "1712345678901", "req-1", "0.1.0", "test-token") == OC_BUFFER_TOO_SMALL,
        "tiny output buffer is rejected");
    expect_true(oc_connect_auth_build_request(output, exact - 1U, &identity,
        "test-nonce", "1712345678901", "req-1", "0.1.0", "test-token") == OC_BUFFER_TOO_SMALL,
        "output buffer one byte short is rejected");
    expect_true(oc_connect_auth_build_request(output, exact, &identity,
        "test-nonce", "1712345678901", "req-1", "0.1.0", "test-token") == OC_OK &&
        strcmp(output, expected_request) == 0,
        "exact-fit output buffer succeeds byte-exactly");
    memset(long_token, 'a', sizeof(long_token) - 1U);
    long_token[sizeof(long_token) - 1U] = '\0';
    expect_true(oc_connect_auth_build_request(output, sizeof(output), &identity,
        "test-nonce", "1712345678901", "req-1", "0.1.0", long_token) == OC_BUFFER_TOO_SMALL,
        "token overflowing the payload bound is rejected");
}

static void test_invalid_arguments(void)
{
    oc_identity identity;
    char output[1024];
    make_identity(&identity);
    expect_true(oc_connect_auth_build_request(NULL, 1024U, &identity,
        "test-nonce", "1712345678901", "req-1", "0.1.0", "t") == OC_INVALID_ARGUMENT,
        "NULL output is rejected");
    expect_true(oc_connect_auth_build_request(output, sizeof(output), NULL,
        "test-nonce", "1712345678901", "req-1", "0.1.0", "t") == OC_INVALID_ARGUMENT,
        "NULL identity is rejected");
    expect_true(oc_connect_auth_build_request(output, sizeof(output), &identity,
        NULL, "1712345678901", "req-1", "0.1.0", "t") == OC_INVALID_ARGUMENT,
        "NULL nonce is rejected");
    expect_true(oc_connect_auth_build_request(output, sizeof(output), &identity,
        "", "1712345678901", "req-1", "0.1.0", "t") == OC_INVALID_ARGUMENT,
        "empty nonce is rejected");
    expect_true(oc_connect_auth_build_request(output, sizeof(output), &identity,
        "test-nonce", NULL, "req-1", "0.1.0", "t") == OC_INVALID_ARGUMENT,
        "NULL timestamp is rejected");
    expect_true(oc_connect_auth_build_request(output, sizeof(output), &identity,
        "test-nonce", "", "req-1", "0.1.0", "t") == OC_INVALID_ARGUMENT,
        "empty timestamp is rejected");
    expect_true(oc_connect_auth_build_request(output, sizeof(output), &identity,
        "test-nonce", "0123", "req-1", "0.1.0", "t") == OC_INVALID_ARGUMENT,
        "leading-zero timestamp is rejected");
    expect_true(oc_connect_auth_build_request(output, sizeof(output), &identity,
        "test-nonce", "12a4", "req-1", "0.1.0", "t") == OC_INVALID_ARGUMENT,
        "non-digit timestamp is rejected");
    expect_true(oc_connect_auth_build_request(output, sizeof(output), &identity,
        "test-nonce", "17123456789012345", "req-1", "0.1.0", "t") == OC_INVALID_ARGUMENT,
        "overlong timestamp is rejected");
    expect_true(oc_connect_auth_build_request(output, sizeof(output), &identity,
        "test-nonce", "1712345678901", "", "0.1.0", "t") == OC_INVALID_ARGUMENT,
        "empty request id is rejected");
    expect_true(oc_connect_auth_build_request(output, sizeof(output), &identity,
        "test-nonce", "1712345678901", "req-1", "", "t") == OC_INVALID_ARGUMENT,
        "empty client version is rejected");
    expect_true(oc_connect_auth_build_request(output, sizeof(output), &identity,
        "test-nonce", "1712345678901", "req-1", "0.1.0", NULL) == OC_INVALID_ARGUMENT,
        "NULL token is rejected");
}

static void test_operator_hello_auth(void)
{
    const char *hello;
    oc_connect_hello_auth auth;
    hello = "{\"type\":\"res\",\"id\":\"1\",\"ok\":true,\"payload\":{\"type\":\"hello-ok\",\"protocol\":4,\"server\":{\"version\":\"proof\",\"connId\":\"chat-proof\"},\"features\":{\"methods\":[\"chat.send\",\"chat.abort\"],\"events\":[\"chat\"]},\"snapshot\":{},\"auth\":{\"method\":\"token\",\"role\":\"operator\",\"scopes\":[\"operator.read\",\"operator.write\"],\"deviceToken\":\"chat-device-proof\"},\"policy\":{\"maxPayload\":65535}}}";
    expect_true(oc_connect_auth_parse_hello_auth(hello, strlen(hello), &auth) == OC_OK,
        "operator hello auth parses");
    expect_true(auth.has_device_token && strcmp(auth.device_token, "chat-device-proof") == 0,
        "operator hello device token captured");
}

/* 1.0.17: the terminal connection signs and requests operator.admin with
   read and write, in the same order; the chat's default stays unchanged. */
static void test_scoped_terminal_request(void)
{
    oc_identity identity;
    char output[1024];
    char chat[1024];
    char payload[OC_CONNECT_AUTH_PAYLOAD_CAPACITY];
    char device_id[OC_IDENTITY_DEVICE_ID_CAPACITY];
    unsigned char signature[OC_IDENTITY_SIGNATURE_BYTES];
    char signature_text[OC_IDENTITY_SIGNATURE_BASE64URL_CAPACITY];
    make_identity(&identity);
    expect_true(oc_connect_auth_build_request_scoped(output, sizeof(output), &identity,
        "test-nonce", "1712345678901", "1", "1.0.17", NULL, "deviceToken", "device-token-x",
        "operator.read,operator.write,operator.admin",
        "[\"operator.read\",\"operator.write\",\"operator.admin\"]") == OC_OK,
        "scoped terminal connect request builds");
    expect_true(strstr(output, "\"scopes\":[\"operator.read\",\"operator.write\",\"operator.admin\"],\"auth\":{\"deviceToken\":\"device-token-x\"}") != NULL,
        "scoped request carries the admin scope set and the device token");
    expect_true(oc_identity_device_id(&identity, device_id, sizeof(device_id)) == OC_IDENTITY_OK &&
        oc_build_device_auth_payload_v3(payload, sizeof(payload), device_id,
        "operator.read,operator.write,operator.admin", "1712345678901", "device-token-x", "test-nonce") == OC_OK &&
        oc_identity_sign(&identity, (const unsigned char *)payload, strlen(payload), signature) == OC_IDENTITY_OK &&
        oc_identity_signature_base64url(signature, signature_text, sizeof(signature_text)) == OC_IDENTITY_OK,
        "reference admin payload signs");
    expect_true(strstr(output, signature_text) != NULL, "scoped signature covers the admin scope list");
    expect_true(oc_connect_auth_build_request_with_field(chat, sizeof(chat), &identity,
        "test-nonce", "1712345678901", "1", "1.0.17", NULL, "deviceToken", "device-token-x") == OC_OK &&
        strstr(chat, "\"scopes\":[\"operator.read\",\"operator.write\"],") != NULL &&
        strstr(chat, "operator.admin") == NULL, "the chat request never asks for operator.admin");
    expect_true(oc_connect_auth_build_request_scoped(output, sizeof(output), &identity,
        "test-nonce", "1712345678901", "1", "1.0.17", NULL, "deviceToken", "x", NULL, "[]") ==
        OC_INVALID_ARGUMENT, "scoped request without scopes is refused");
    expect_true(oc_connect_auth_build_request_scoped(output, sizeof(output), &identity,
        "test-nonce", "1712345678901", "1", "1.0.17", NULL, "deviceToken", "x", "a", "a") ==
        OC_INVALID_ARGUMENT, "scoped request with a non-array is refused");
}

int main(void)
{
    make_expected_request();
    test_canonical_vector();
    test_empty_token();
    test_escaped_token();
    test_short_buffers();
    test_invalid_arguments();
    test_operator_hello_auth();
    test_scoped_terminal_request();
    if (failures != 0) {
        fprintf(stderr, "%d connect auth test failure(s)\n", failures);
        return 1;
    }
    printf("connect auth tests passed\n");
    return 0;
}
