#include <stdio.h>
#include <string.h>

#include "openclaw/oc_gateway.h"
#include "openclaw/oc_http.h"
#include "openclaw/oc_json.h"
#include "openclaw/oc_random.h"
#include "openclaw/oc_websocket.h"

static int failures = 0;
static volatile size_t failing_fill_observed = 0U;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

/* Deterministic fill: emits a running byte counter so successive calls differ. */
static int counter_fill(void *context, unsigned char *output, size_t length)
{
    unsigned int *next = (unsigned int *)context;
    size_t i;
    for (i = 0U; i < length; i++) output[i] = (unsigned char)((*next)++ & 0xffU);
    return 0;
}

static int text_fill(void *context, unsigned char *output, size_t length)
{
    memcpy(output, context, length);
    return 0;
}

static int failing_fill(void *context, unsigned char *output, size_t length)
{
    failing_fill_observed = length + (context != NULL ? 1U : 0U) + (output != NULL ? 1U : 0U);
    return -1;
}

static int base64_alphabet(const char *text, size_t length)
{
    size_t i;
    for (i = 0U; i < length; i++) {
        char c = text[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '/')) return 0;
    }
    return 1;
}

/* Unmasks a client frame built with a 7-bit length and compares opcode and payload. */
static int client_frame_matches(
    const unsigned char *frame,
    size_t frame_length,
    unsigned int opcode,
    const unsigned char *payload,
    size_t payload_length)
{
    size_t i;
    if (frame_length != 6U + payload_length) return 0;
    if (frame[0] != (0x80U | opcode) || frame[1] != (0x80U | payload_length)) return 0;
    for (i = 0U; i < payload_length; i++) {
        if ((unsigned char)(frame[6U + i] ^ frame[2U + (i & 3U)]) != payload[i]) return 0;
    }
    return 1;
}

/* Large-frame scratch space kept static so test stacks stay small. */
static unsigned char big_wire[70100];
static unsigned char big_storage[70000];
static unsigned char big_second[70000];

/* Writes an unmasked server frame header with the minimal length encoding. */
static size_t put_header(unsigned char *out, unsigned int first, unsigned long length)
{
    out[0] = (unsigned char)first;
    if (length < 126UL) {
        out[1] = (unsigned char)length;
        return 2U;
    }
    if (length < 65536UL) {
        out[1] = 126U;
        out[2] = (unsigned char)((length >> 8) & 0xffU);
        out[3] = (unsigned char)(length & 0xffU);
        return 4U;
    }
    out[1] = 127U;
    out[2] = 0U; out[3] = 0U; out[4] = 0U; out[5] = 0U;
    out[6] = (unsigned char)((length >> 24) & 0xffU);
    out[7] = (unsigned char)((length >> 16) & 0xffU);
    out[8] = (unsigned char)((length >> 8) & 0xffU);
    out[9] = (unsigned char)(length & 0xffU);
    return 10U;
}

static unsigned char pattern_byte(unsigned long i)
{
    return (unsigned char)((i * 7UL + 3UL) & 0xffU);
}

static int pattern_matches(const unsigned char *bytes, size_t length)
{
    size_t i;
    for (i = 0U; i < length; i++) {
        if (bytes[i] != pattern_byte((unsigned long)i)) return 0;
    }
    return 1;
}

/*
 * Decodes exactly one complete frame with a fresh reader. Control frames come
 * back as-is; a data message is exposed as a frame over storage.
 */
static int read_frame(const unsigned char *input, size_t length, unsigned char *storage, size_t capacity, oc_ws_frame *frame)
{
    oc_ws_reader reader;
    oc_ws_reader_event event;
    size_t consumed;
    oc_ws_reader_init(&reader, storage, capacity);
    if (oc_ws_reader_next(&reader, input, length, &consumed, &event, frame) != OC_WS_OK || consumed != length) return 0;
    if (event == OC_WS_READER_CONTROL) return 1;
    if (event != OC_WS_READER_MESSAGE) return 0;
    frame->opcode = reader.message_opcode;
    frame->payload = reader.message;
    frame->payload_length = reader.message_length;
    frame->frame_length = consumed;
    return 1;
}

/* Result of one reader call on a fresh reader. */
static oc_ws_result read_fresh(const unsigned char *input, size_t length, size_t capacity, oc_ws_reader_event *event, size_t *consumed)
{
    oc_ws_reader reader;
    oc_ws_frame control;
    oc_ws_reader_init(&reader, big_storage, capacity);
    return oc_ws_reader_next(&reader, input, length, consumed, event, &control);
}

static void test_json(void)
{
    const char *json;
    oc_json_token tokens[16];
    unsigned int count;
    unsigned int value;
    char output[16];

    json = "{\"a\":\"x\\ny\",\"n\":42}";
    expect_true(oc_json_parse(json, strlen(json), tokens, 16U, 4U, &count) == OC_JSON_OK, "JSON parses");
    expect_true(oc_json_object_get(json, tokens, count, 0U, "a", &value) == OC_JSON_OK, "JSON field lookup");
    expect_true(oc_json_copy_string(json, &tokens[value], output, sizeof(output)) == OC_JSON_OK, "JSON string decodes");
    expect_true(strcmp(output, "x\ny") == 0, "JSON escape value");
    expect_true(oc_json_parse("{", 1U, tokens, 16U, 4U, &count) == OC_JSON_INVALID, "truncated JSON rejected");
    expect_true(oc_json_parse("{\"a\" 1}", 7U, tokens, 16U, 4U, &count) == OC_JSON_INVALID, "missing colon rejected");
    expect_true(oc_json_parse("[1 2]", 5U, tokens, 16U, 4U, &count) == OC_JSON_INVALID, "missing comma rejected");
    expect_true(oc_json_parse("{}{}", 4U, tokens, 16U, 4U, &count) == OC_JSON_INVALID, "multiple roots rejected");
    expect_true(oc_json_parse("[[[]]]", 6U, tokens, 16U, 2U, &count) == OC_JSON_TOO_DEEP, "JSON depth bounded");
    expect_true(oc_json_parse("[1,2,3]", 7U, tokens, 2U, 4U, &count) == OC_JSON_TOO_MANY_TOKENS, "JSON token count bounded");
}

/* \\u escapes decode to UTF-8; prefix copies never split a character. */
static void test_json_unicode(void)
{
    oc_json_token tokens[8];
    unsigned int count;
    char output[16];
    int truncated;
    const char *json;
    json = "[\"\\u00e4\\ud83d\\ude00\\udc00x\",\"\xc3\xa4\xc3\xa4\xc3\xa4\"]";
    expect_true(oc_json_parse(json, strlen(json), tokens, 8U, 4U, &count) == OC_JSON_OK, "unicode JSON parses");
    expect_true(oc_json_copy_string(json, &tokens[1], output, sizeof(output)) == OC_JSON_OK &&
        strcmp(output, "\xc3\xa4\xf0\x9f\x98\x80\xef\xbf\xbdx") == 0,
        "BMP escape, surrogate pair, and lone surrogate decode to UTF-8");
    expect_true(oc_json_copy_string_prefix(json, &tokens[2], output, 6U, &truncated) == OC_JSON_OK &&
        truncated && strcmp(output, "\xc3\xa4\xc3\xa4") == 0, "prefix copy stops on a character boundary");
    expect_true(oc_json_copy_string(json, &tokens[2], output, 6U) == OC_JSON_BUFFER_TOO_SMALL &&
        output[0] == '\0', "exact copy still refuses a short buffer");
    expect_true(oc_json_copy_string_prefix(json, &tokens[2], output, sizeof(output), &truncated) == OC_JSON_OK &&
        !truncated && strlen(output) == 6U, "prefix copy reports a complete string");
}

static void test_gateway_frames(void)
{
    const char *challenge;
    const char *response;
    oc_gateway_frame frame;

    challenge = "{\"type\":\"event\",\"event\":\"connect.challenge\",\"seq\":7,\"payload\":{\"nonce\":\"abc\",\"ts\":\"1712345678901\"}}";
    expect_true(oc_decode_gateway_frame(challenge, strlen(challenge), &frame) == OC_OK, "challenge decodes");
    expect_true(frame.kind == OC_GATEWAY_FRAME_EVENT, "challenge is event");
    expect_true(strcmp(frame.event, "connect.challenge") == 0, "challenge name");
    expect_true(strcmp(frame.nonce, "abc") == 0, "challenge nonce");
    expect_true(strcmp(frame.timestamp_ms, "1712345678901") == 0, "challenge timestamp remains 64-bit text");
    expect_true(frame.has_sequence && frame.sequence == 7UL, "challenge sequence");

    response = "{\"type\":\"res\",\"id\":\"connect-1\",\"ok\":true,\"payload\":{\"type\":\"hello-ok\"}}";
    expect_true(oc_decode_gateway_frame(response, strlen(response), &frame) == OC_OK, "response decodes");
    expect_true(frame.kind == OC_GATEWAY_FRAME_RESPONSE && frame.response_ok, "response status");
    expect_true(strcmp(frame.id, "connect-1") == 0, "response id");
    expect_true(oc_decode_gateway_frame("{\"type\":\"event\"}", 16U, &frame) == OC_INVALID_ARGUMENT, "missing event rejected");
}

static void test_websocket(void)
{
    const unsigned char mask[4] = { 0x37U, 0xfaU, 0x21U, 0x3dU };
    const unsigned char hello[5] = { 'H', 'e', 'l', 'l', 'o' };
    const unsigned char expected[11] = { 0x81U, 0x85U, 0x37U, 0xfaU, 0x21U, 0x3dU, 0x7fU, 0x9fU, 0x4dU, 0x51U, 0x58U };
    unsigned char output[160];
    unsigned char large[126];
    unsigned char server[130];
    unsigned char storage[128];
    size_t output_length;
    size_t consumed;
    oc_ws_reader reader;
    oc_ws_reader_event event;
    oc_ws_frame frame;
    unsigned int i;

    expect_true(oc_ws_build_client_frame(OC_WS_OPCODE_TEXT, hello, 5U, mask, output, sizeof(output), &output_length) == OC_WS_OK, "client text frame builds");
    expect_true(output_length == sizeof(expected) && memcmp(output, expected, sizeof(expected)) == 0, "client mask matches RFC example");
    for (i = 0U; i < 126U; i++) large[i] = (unsigned char)i;
    expect_true(oc_ws_build_client_frame(OC_WS_OPCODE_BINARY, large, sizeof(large), mask, output, sizeof(output), &output_length) == OC_WS_OK, "16-bit client frame builds");
    expect_true(output[1] == 0xfeU && output[2] == 0U && output[3] == 126U, "16-bit client length encoded");

    oc_ws_reader_init(&reader, storage, sizeof(storage));
    server[0] = 0x89U; server[1] = 2U; server[2] = 'O'; server[3] = 'K';
    expect_true(oc_ws_reader_next(&reader, server, 4U, &consumed, &event, &frame) == OC_WS_OK, "server ping decodes");
    expect_true(event == OC_WS_READER_CONTROL && consumed == 4U, "server ping is one control event");
    expect_true(frame.opcode == OC_WS_OPCODE_PING && frame.payload_length == 2U && frame.payload == server + 2 && frame.frame_length == 4U, "server ping metadata");
    expect_true(oc_ws_reader_next(&reader, server, 3U, &consumed, &event, &frame) == OC_WS_NEED_MORE, "partial control frame requests more data");
    expect_true(consumed == 0U && event == OC_WS_READER_NONE, "partial control frame is not consumed");
    expect_true(oc_ws_reader_next(&reader, server, 1U, &consumed, &event, &frame) == OC_WS_NEED_MORE && consumed == 0U, "partial header is not consumed");

    server[0] = 0x09U;
    expect_true(read_fresh(server, 4U, 128U, &event, &consumed) == OC_WS_INVALID, "fragmented control frame rejected");
    server[0] = 0x81U; server[1] = 0x80U;
    expect_true(read_fresh(server, 4U, 128U, &event, &consumed) == OC_WS_INVALID, "masked server frame rejected");
    server[1] = 0U;
    for (i = 0U; i < 3U; i++) {
        server[0] = (unsigned char)(0x81U | (0x10U << i));
        expect_true(read_fresh(server, 2U, 128U, &event, &consumed) == OC_WS_INVALID, "RSV bit rejected");
    }
    for (i = 3U; i < 16U; i++) {
        if (i >= 8U && i <= 10U) continue;
        server[0] = (unsigned char)(0x80U | i);
        expect_true(read_fresh(server, 2U, 128U, &event, &consumed) == OC_WS_INVALID, "reserved opcode rejected");
    }
    server[0] = 0x89U; server[1] = 126U; server[2] = 0U; server[3] = 126U;
    expect_true(read_fresh(server, sizeof(server), 128U, &event, &consumed) == OC_WS_INVALID, "16-bit control length rejected");
    server[1] = 127U;
    expect_true(read_fresh(server, sizeof(server), 128U, &event, &consumed) == OC_WS_INVALID, "64-bit control length rejected");

    server[0] = 0x82U; server[1] = 126U; server[2] = 0U; server[3] = 126U;
    memset(server + 4, 'x', 126U);
    oc_ws_reader_init(&reader, storage, 125U);
    expect_true(oc_ws_reader_next(&reader, server, sizeof(server), &consumed, &event, &frame) == OC_WS_OK, "over-limit message completes");
    expect_true(event == OC_WS_READER_OVERSIZED && consumed == sizeof(server), "server payload limit reported as oversized");
    expect_true(reader.discarded_length == 126UL && reader.message_length == 0U, "oversized message length recorded, contents dropped");

    expect_true(oc_ws_reader_next(NULL, server, 2U, &consumed, &event, &frame) == OC_WS_INVALID, "null reader rejected");
    expect_true(oc_ws_reader_next(&reader, server, 2U, NULL, &event, &frame) == OC_WS_INVALID, "null consumed rejected");
    expect_true(oc_ws_reader_next(&reader, server, 2U, &consumed, NULL, &frame) == OC_WS_INVALID, "null event rejected");
    expect_true(oc_ws_reader_next(&reader, server, 2U, &consumed, &event, NULL) == OC_WS_INVALID, "null control rejected");
    expect_true(oc_ws_reader_next(&reader, NULL, 1U, &consumed, &event, &frame) == OC_WS_INVALID, "null input with length rejected");
    expect_true(oc_ws_reader_next(&reader, NULL, 0U, &consumed, &event, &frame) == OC_WS_NEED_MORE && consumed == 0U, "empty input needs more");
}

static void test_reader_fragments(void)
{
    static const unsigned char three[] = {
        0x01U, 3U, 'H', 'e', 'l',
        0x00U, 3U, 'l', 'o', ',',
        0x80U, 4U, ' ', 'y', 'o', 'u'
    };
    static const unsigned char interleaved[] = {
        0x01U, 3U, 'a', 'b', 'c',
        0x89U, 1U, 'p',
        0x80U, 3U, 'd', 'e', 'f'
    };
    static const unsigned char empty_final[] = { 0x02U, 2U, 'h', 'i', 0x80U, 0U };
    static const unsigned char no_start[] = { 0x80U, 1U, 'x' };
    static const unsigned char restart_text[] = { 0x01U, 1U, 'a', 0x81U, 1U, 'b' };
    static const unsigned char restart_binary[] = { 0x01U, 1U, 'a', 0x02U, 1U, 'b' };
    static const unsigned char empty_message[] = { 0x81U, 0U };
    unsigned char storage[32];
    oc_ws_reader reader;
    oc_ws_reader_event event;
    oc_ws_frame control;
    size_t consumed;

    oc_ws_reader_init(&reader, storage, sizeof(storage));
    expect_true(oc_ws_reader_next(&reader, three, sizeof(three), &consumed, &event, &control) == OC_WS_OK, "three fragments decode");
    expect_true(event == OC_WS_READER_MESSAGE && consumed == sizeof(three), "three fragments form one message");
    expect_true(reader.message_opcode == OC_WS_OPCODE_TEXT && reader.message_length == 10U && memcmp(storage, "Hello, you", 10U) == 0, "fragmented text reassembled");

    oc_ws_reader_init(&reader, storage, sizeof(storage));
    expect_true(oc_ws_reader_next(&reader, interleaved, sizeof(interleaved), &consumed, &event, &control) == OC_WS_OK, "interleaved ping decodes");
    expect_true(event == OC_WS_READER_CONTROL && consumed == 8U, "ping between fragments surfaces first");
    expect_true(control.opcode == OC_WS_OPCODE_PING && control.payload_length == 1U && control.payload == interleaved + 7, "interleaved ping payload");
    expect_true(reader.in_message && reader.message_length == 3U, "ping leaves message assembly intact");
    expect_true(oc_ws_reader_next(&reader, interleaved + consumed, sizeof(interleaved) - 8U, &consumed, &event, &control) == OC_WS_OK, "message after ping decodes");
    expect_true(event == OC_WS_READER_MESSAGE && consumed == 5U && reader.message_length == 6U && memcmp(storage, "abcdef", 6U) == 0, "message around ping intact");

    oc_ws_reader_init(&reader, storage, sizeof(storage));
    expect_true(oc_ws_reader_next(&reader, empty_final, sizeof(empty_final), &consumed, &event, &control) == OC_WS_OK, "empty final continuation decodes");
    expect_true(event == OC_WS_READER_MESSAGE && consumed == sizeof(empty_final), "empty final continuation completes message");
    expect_true(reader.message_opcode == OC_WS_OPCODE_BINARY && reader.message_length == 2U && memcmp(storage, "hi", 2U) == 0, "empty final continuation keeps payload");

    oc_ws_reader_init(&reader, NULL, 0U);
    expect_true(oc_ws_reader_next(&reader, empty_message, sizeof(empty_message), &consumed, &event, &control) == OC_WS_OK, "empty message decodes");
    expect_true(event == OC_WS_READER_MESSAGE && reader.message_length == 0U, "empty message fits zero capacity");

    expect_true(read_fresh(no_start, sizeof(no_start), 32U, &event, &consumed) == OC_WS_INVALID, "continuation without start rejected");
    expect_true(read_fresh(restart_text, sizeof(restart_text), 32U, &event, &consumed) == OC_WS_INVALID, "text inside fragmented message rejected");
    expect_true(read_fresh(restart_binary, sizeof(restart_binary), 32U, &event, &consumed) == OC_WS_INVALID, "binary inside fragmented message rejected");
}

static void test_reader_lengths(void)
{
    unsigned char frame[16];
    oc_ws_reader reader;
    oc_ws_reader_event event;
    oc_ws_frame control;
    size_t consumed;
    size_t header;
    unsigned long i;

    header = put_header(big_wire, 0x82U, 256UL);
    for (i = 0UL; i < 256UL; i++) big_wire[header + i] = pattern_byte(i);
    oc_ws_reader_init(&reader, big_storage, sizeof(big_storage));
    expect_true(header == 4U, "16-bit length encoded");
    expect_true(oc_ws_reader_next(&reader, big_wire, header + 256U, &consumed, &event, &control) == OC_WS_OK, "16-bit length frame decodes");
    expect_true(event == OC_WS_READER_MESSAGE && consumed == 260U && reader.message_opcode == OC_WS_OPCODE_BINARY, "16-bit frame is one binary message");
    expect_true(reader.message_length == 256U && pattern_matches(big_storage, 256U), "16-bit payload intact");

    header = put_header(big_wire, 0x81U, 70000UL);
    for (i = 0UL; i < 70000UL; i++) big_wire[header + i] = pattern_byte(i);
    expect_true(header == 10U && big_wire[6] == 0x00U && big_wire[7] == 0x01U && big_wire[8] == 0x11U && big_wire[9] == 0x70U, "64-bit length encoded");
    oc_ws_reader_init(&reader, big_storage, sizeof(big_storage));
    expect_true(oc_ws_reader_next(&reader, big_wire, header + 70000U, &consumed, &event, &control) == OC_WS_OK, "64-bit length frame decodes");
    expect_true(event == OC_WS_READER_MESSAGE && consumed == 70010U, "64-bit frame is one message");
    expect_true(reader.message_length == 70000U && pattern_matches(big_storage, 70000U), "64-bit payload intact");

    /* A data frame larger than the input streams: payload bytes are consumed as they arrive. */
    oc_ws_reader_init(&reader, big_storage, sizeof(big_storage));
    expect_true(oc_ws_reader_next(&reader, big_wire, 100U, &consumed, &event, &control) == OC_WS_NEED_MORE, "partial large frame needs more");
    expect_true(consumed == 100U && event == OC_WS_READER_NONE && reader.message_length == 90U, "partial payload consumed and copied");
    expect_true(oc_ws_reader_next(&reader, big_wire + 100, 69910U, &consumed, &event, &control) == OC_WS_OK, "rest of large frame decodes");
    expect_true(event == OC_WS_READER_MESSAGE && consumed == 69910U && reader.message_length == 70000U && pattern_matches(big_storage, 70000U), "streamed payload intact");

    oc_ws_reader_init(&reader, big_storage, sizeof(big_storage));
    expect_true(oc_ws_reader_next(&reader, big_wire, 9U, &consumed, &event, &control) == OC_WS_NEED_MORE && consumed == 0U, "partial 64-bit header not consumed");
    expect_true(oc_ws_reader_next(&reader, big_wire, 10U, &consumed, &event, &control) == OC_WS_NEED_MORE && consumed == 10U, "complete 64-bit header consumed");
    header = put_header(frame, 0x81U, 300UL);
    oc_ws_reader_init(&reader, big_storage, sizeof(big_storage));
    expect_true(oc_ws_reader_next(&reader, frame, 3U, &consumed, &event, &control) == OC_WS_NEED_MORE && consumed == 0U, "partial 16-bit header not consumed");

    memset(frame, 0, sizeof(frame));
    frame[0] = 0x81U; frame[1] = 126U; frame[2] = 0U; frame[3] = 125U;
    expect_true(read_fresh(frame, sizeof(frame), 64U, &event, &consumed) == OC_WS_INVALID, "non-minimal 16-bit length rejected");
    frame[1] = 127U; frame[2] = 0U; frame[3] = 0U; frame[4] = 0U; frame[5] = 0U; frame[6] = 0U; frame[7] = 0U; frame[8] = 0xffU; frame[9] = 0xffU;
    expect_true(read_fresh(frame, sizeof(frame), 64U, &event, &consumed) == OC_WS_INVALID, "non-minimal 64-bit length rejected");
    frame[8] = 0U; frame[9] = 5U;
    expect_true(read_fresh(frame, sizeof(frame), 64U, &event, &consumed) == OC_WS_INVALID, "tiny 64-bit length rejected");
    frame[2] = 0x80U; frame[7] = 0x01U; frame[8] = 0U; frame[9] = 0U;
    expect_true(read_fresh(frame, sizeof(frame), 64U, &event, &consumed) == OC_WS_INVALID, "64-bit length with MSB set rejected");
    frame[2] = 0U; frame[5] = 1U;
    expect_true(read_fresh(frame, sizeof(frame), 64U, &event, &consumed) == OC_WS_TOO_LARGE, "64-bit length beyond 32 bits too large");
    frame[5] = 0U; frame[2] = 0x7fU;
    expect_true(read_fresh(frame, sizeof(frame), 64U, &event, &consumed) == OC_WS_TOO_LARGE, "64-bit length high byte too large");
}

static void test_reader_oversized(void)
{
    static const unsigned char single[] = {
        0x81U, 10U, '0', '1', '2', '3', '4', '5', '6', '7', '8', '9',
        0x81U, 2U, 'o', 'k'
    };
    static const unsigned char fragmented[] = {
        0x01U, 5U, 'a', 'b', 'c', 'd', 'e',
        0x89U, 0U,
        0x80U, 5U, 'f', 'g', 'h', 'i', 'j',
        0x82U, 8U, '1', '2', '3', '4', '5', '6', '7', '8'
    };
    unsigned char storage[8];
    oc_ws_reader reader;
    oc_ws_reader_event event;
    oc_ws_frame control;
    size_t consumed;
    size_t offset;

    oc_ws_reader_init(&reader, storage, sizeof(storage));
    expect_true(oc_ws_reader_next(&reader, single, sizeof(single), &consumed, &event, &control) == OC_WS_OK, "oversized message completes");
    expect_true(event == OC_WS_READER_OVERSIZED && consumed == 12U, "oversized message reported");
    expect_true(reader.discarded_length == 10UL && reader.message_length == 0U && !reader.in_message, "oversized message discarded");
    expect_true(oc_ws_reader_next(&reader, single + 12, sizeof(single) - 12U, &consumed, &event, &control) == OC_WS_OK, "message after oversized decodes");
    expect_true(event == OC_WS_READER_MESSAGE && consumed == 4U && reader.message_length == 2U && memcmp(storage, "ok", 2U) == 0, "message after oversized intact");
    expect_true(reader.discarded_length == 10UL, "discarded length survives the next message");

    oc_ws_reader_init(&reader, storage, sizeof(storage));
    offset = 0U;
    expect_true(oc_ws_reader_next(&reader, fragmented, sizeof(fragmented), &consumed, &event, &control) == OC_WS_OK, "ping inside oversized message decodes");
    expect_true(event == OC_WS_READER_CONTROL && control.opcode == OC_WS_OPCODE_PING && consumed == 9U, "ping inside oversized message surfaces");
    offset += consumed;
    expect_true(oc_ws_reader_next(&reader, fragmented + offset, sizeof(fragmented) - offset, &consumed, &event, &control) == OC_WS_OK, "fragmented oversized completes");
    expect_true(event == OC_WS_READER_OVERSIZED && reader.discarded_length == 10UL, "fragmented oversized counts all fragments");
    offset += consumed;
    expect_true(oc_ws_reader_next(&reader, fragmented + offset, sizeof(fragmented) - offset, &consumed, &event, &control) == OC_WS_OK, "exact-capacity message decodes");
    expect_true(event == OC_WS_READER_MESSAGE && reader.message_opcode == OC_WS_OPCODE_BINARY && reader.message_length == 8U && memcmp(storage, "12345678", 8U) == 0, "exact-capacity message intact");
    expect_true(offset + consumed == sizeof(fragmented), "fragmented oversized input fully consumed");
}

/* Feeds a fragmented large message one byte at a time through a small caller buffer. */
static void test_reader_byte_by_byte(void)
{
    unsigned char pending[16];
    size_t pending_length;
    size_t max_pending;
    size_t wire_length;
    size_t total;
    size_t consumed;
    size_t i;
    unsigned long n;
    unsigned long payload;
    unsigned int messages;
    unsigned int pings;
    int failed;
    oc_ws_reader reader;
    oc_ws_reader_event event;
    oc_ws_frame control;
    oc_ws_result result;

    payload = 0UL;
    wire_length = put_header(big_wire, 0x01U, 200UL);
    for (n = 0UL; n < 200UL; n++) big_wire[wire_length++] = pattern_byte(payload++);
    wire_length += put_header(big_wire + wire_length, 0x89U, 2UL);
    big_wire[wire_length++] = 'z'; big_wire[wire_length++] = 'z';
    wire_length += put_header(big_wire + wire_length, 0x00U, 65536UL);
    for (n = 0UL; n < 65536UL; n++) big_wire[wire_length++] = pattern_byte(payload++);
    wire_length += put_header(big_wire + wire_length, 0x80U, 0UL);
    total = (size_t)payload;

    oc_ws_reader_init(&reader, big_second, sizeof(big_second));
    pending_length = 0U;
    max_pending = 0U;
    messages = 0U;
    pings = 0U;
    failed = 0;
    for (i = 0U; i < wire_length && !failed; i++) {
        pending[pending_length++] = big_wire[i];
        if (pending_length > max_pending) max_pending = pending_length;
        for (;;) {
            result = oc_ws_reader_next(&reader, pending, pending_length, &consumed, &event, &control);
            if (result == OC_WS_OK) {
                if (event == OC_WS_READER_MESSAGE) messages++;
                else if (event == OC_WS_READER_CONTROL && control.opcode == OC_WS_OPCODE_PING &&
                    control.payload_length == 2U && memcmp(control.payload, "zz", 2U) == 0) pings++;
                else failed = 1;
            } else if (result != OC_WS_NEED_MORE) {
                failed = 1;
            }
            memmove(pending, pending + consumed, pending_length - consumed);
            pending_length -= consumed;
            if (result != OC_WS_OK || failed) break;
        }
    }
    expect_true(!failed && pending_length == 0U, "byte-by-byte feed decodes cleanly");
    expect_true(messages == 1U && pings == 1U, "byte-by-byte feed yields one message and one ping");
    expect_true(max_pending <= 10U, "byte-by-byte feed never buffers more than a frame header");
    expect_true(reader.message_length == total && reader.message_opcode == OC_WS_OPCODE_TEXT && pattern_matches(big_second, total), "byte-by-byte message intact");

    oc_ws_reader_init(&reader, big_storage, sizeof(big_storage));
    result = oc_ws_reader_next(&reader, big_wire, wire_length, &consumed, &event, &control);
    expect_true(result == OC_WS_OK && event == OC_WS_READER_CONTROL, "whole-buffer feed surfaces ping first");
    result = oc_ws_reader_next(&reader, big_wire + consumed, wire_length - consumed, &consumed, &event, &control);
    expect_true(result == OC_WS_OK && event == OC_WS_READER_MESSAGE && reader.message_length == total, "whole-buffer feed yields the message");
    expect_true(memcmp(big_storage, big_second, total) == 0, "byte-by-byte and whole-buffer messages identical");
}

static void test_random_source(void)
{
    oc_random_source source;
    unsigned int counter = 0U;
    unsigned char bytes[8];

    oc_random_source_init(&source, counter_fill, &counter);
    memset(bytes, 0xaa, sizeof(bytes));
    expect_true(oc_random_fill(&source, bytes, 4U) == OC_RANDOM_OK, "random fill succeeds");
    expect_true(bytes[0] == 0U && bytes[3] == 3U && bytes[4] == 0xaaU, "random fill writes exactly the requested bytes");
    expect_true(oc_random_fill(&source, bytes, 4U) == OC_RANDOM_OK && bytes[0] == 4U, "random fill advances the source");
    expect_true(oc_random_fill(&source, NULL, 0U) == OC_RANDOM_OK, "zero-length fill is a no-op");
    expect_true(oc_random_fill(&source, NULL, 1U) == OC_RANDOM_INVALID_ARGUMENT, "null output rejected");
    expect_true(oc_random_fill(NULL, bytes, 1U) == OC_RANDOM_INVALID_ARGUMENT, "null source rejected");
    oc_random_source_init(&source, NULL, NULL);
    expect_true(oc_random_fill(&source, bytes, 1U) == OC_RANDOM_INVALID_ARGUMENT, "missing callback rejected");
    oc_random_source_init(&source, failing_fill, NULL);
    expect_true(oc_random_fill(&source, bytes, 1U) == OC_RANDOM_SOURCE_FAILED, "callback failure surfaces");
}

static void test_websocket_key(void)
{
    oc_random_source source;
    unsigned int counter = 0U;
    char key[OC_HTTP_WEBSOCKET_KEY_CAPACITY];
    char second[OC_HTTP_WEBSOCKET_KEY_CAPACITY];
    char accept[64];
    char nonce[16];

    oc_random_source_init(&source, counter_fill, &counter);
    memset(key, 'x', sizeof(key));
    expect_true(oc_http_generate_websocket_key(&source, key, sizeof(key)) == OC_HTTP_OK, "websocket key generates");
    expect_true(strlen(key) == 24U, "websocket key is 24 characters");
    expect_true(strcmp(key, "AAECAwQFBgcICQoLDA0ODw==") == 0, "websocket key encodes 16 bytes as padded Base64");
    expect_true(counter == 16U, "websocket key consumed exactly 16 random bytes");
    expect_true(oc_http_generate_websocket_key(&source, second, sizeof(second)) == OC_HTTP_OK, "second websocket key generates");
    expect_true(strcmp(second, "EBESExQVFhcYGRobHB0eHw==") == 0, "second websocket key differs with fresh entropy");
    expect_true(strcmp(key, second) != 0, "successive websocket keys differ");
    expect_true(base64_alphabet(second, 22U) && second[22] == '=' && second[23] == '=', "websocket key uses standard alphabet with padding");

    counter = 0xf0U;
    expect_true(oc_http_generate_websocket_key(&source, key, sizeof(key)) == OC_HTTP_OK, "high-byte websocket key generates");
    expect_true(strcmp(key, "8PHy8/T19vf4+fr7/P3+/w==") == 0, "websocket key encodes '+' and '/' symbols");

    memcpy(nonce, "the sample nonce", 16U);
    oc_random_source_init(&source, text_fill, nonce);
    expect_true(oc_http_generate_websocket_key(&source, key, sizeof(key)) == OC_HTTP_OK, "RFC sample key generates");
    expect_true(strcmp(key, "dGhlIHNhbXBsZSBub25jZQ==") == 0, "RFC 6455 sample key reproduced");
    expect_true(oc_http_websocket_accept(key, accept, sizeof(accept)) == OC_HTTP_OK &&
        strcmp(accept, "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") == 0, "generated key feeds the accept computation");

    expect_true(oc_http_generate_websocket_key(&source, key, 24U) == OC_HTTP_BUFFER_TOO_SMALL, "websocket key needs room for terminator");
    expect_true(oc_http_generate_websocket_key(&source, NULL, sizeof(key)) == OC_HTTP_INVALID_ARGUMENT, "websocket key null output rejected");
    expect_true(oc_http_generate_websocket_key(NULL, key, sizeof(key)) == OC_HTTP_INVALID_ARGUMENT, "websocket key null source rejected");
    oc_random_source_init(&source, failing_fill, NULL);
    expect_true(oc_http_generate_websocket_key(&source, key, sizeof(key)) == OC_HTTP_RANDOM_FAILED, "websocket key reports entropy failure");
}

static void test_websocket_mask(void)
{
    oc_random_source source;
    unsigned int counter = 0x40U;
    unsigned char mask[4];
    unsigned char second[4];

    oc_random_source_init(&source, counter_fill, &counter);
    expect_true(oc_ws_generate_mask(&source, mask) == OC_WS_OK, "client mask generates");
    expect_true(mask[0] == 0x40U && mask[1] == 0x41U && mask[2] == 0x42U && mask[3] == 0x43U, "client mask takes 4 fresh bytes");
    expect_true(oc_ws_generate_mask(&source, second) == OC_WS_OK && memcmp(mask, second, 4U) != 0, "successive masks differ");
    expect_true(second[0] == 0x44U, "mask generation consumes exactly 4 bytes");
    expect_true(oc_ws_generate_mask(&source, NULL) == OC_WS_INVALID, "null mask rejected");
    expect_true(oc_ws_generate_mask(NULL, mask) == OC_WS_INVALID, "null mask source rejected");
    oc_random_source_init(&source, failing_fill, NULL);
    expect_true(oc_ws_generate_mask(&source, mask) == OC_WS_RANDOM_FAILED, "mask reports entropy failure");
}

static void test_session_ping_pong(void)
{
    oc_random_source source;
    oc_ws_session session;
    oc_ws_frame frame;
    unsigned int counter = 0x10U;
    unsigned char server[128];
    unsigned char storage[128];
    unsigned char output[160];
    unsigned char full[125];
    size_t output_length;
    unsigned int i;

    oc_random_source_init(&source, counter_fill, &counter);
    oc_ws_session_init(&session, &source);
    expect_true(!oc_ws_session_closed(&session) && session.pong_count == 0UL, "fresh session is open");

    server[0] = 0x89U; server[1] = 3U; server[2] = 'a'; server[3] = 'b'; server[4] = 'c';
    expect_true(read_frame(server, 5U, storage, sizeof(storage), &frame), "ping parses for session");
    output_length = 99U;
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_OK, "ping produces reply");
    expect_true(output_length == 9U, "pong reply length");
    expect_true(output[0] == 0x8aU && output[1] == 0x83U, "pong is final, masked, opcode 10");
    expect_true(output[2] == 0x10U && output[3] == 0x11U && output[4] == 0x12U && output[5] == 0x13U, "pong uses a fresh mask from the source");
    expect_true(output[6] == ('a' ^ 0x10U) && output[7] == ('b' ^ 0x11U) && output[8] == ('c' ^ 0x12U), "pong payload is masked ping payload");
    expect_true(client_frame_matches(output, output_length, OC_WS_OPCODE_PONG, server + 2, 3U), "pong echoes ping payload exactly");
    expect_true(!oc_ws_session_closed(&session), "ping does not close");

    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_OK, "second ping produces reply");
    expect_true(output[2] == 0x14U && output[3] == 0x15U, "second pong uses a different mask");
    expect_true(client_frame_matches(output, output_length, OC_WS_OPCODE_PONG, server + 2, 3U), "second pong still echoes payload");

    server[1] = 0U;
    expect_true(read_frame(server, 2U, storage, sizeof(storage), &frame), "empty ping parses");
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_OK && output_length == 6U, "empty ping yields empty pong");
    expect_true(output[0] == 0x8aU && output[1] == 0x80U, "empty pong header");

    for (i = 0U; i < 125U; i++) full[i] = (unsigned char)(0xffU - i);
    server[1] = 125U; memcpy(server + 2, full, 125U);
    expect_true(read_frame(server, 127U, storage, sizeof(storage), &frame), "maximum ping parses");
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_OK, "maximum ping produces reply");
    expect_true(client_frame_matches(output, output_length, OC_WS_OPCODE_PONG, full, 125U), "maximum pong echoes all 125 bytes");

    expect_true(oc_ws_session_handle_frame(&session, &frame, output, 10U, &output_length) == OC_WS_BUFFER_TOO_SMALL && output_length == 0U, "pong needs output room");

    frame.opcode = OC_WS_OPCODE_PING; frame.payload = full; frame.payload_length = 126U;
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_INVALID, "oversized control payload rejected by session");
    frame.opcode = 3U; frame.payload_length = 0U;
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_INVALID, "reserved opcode rejected by session");

    server[0] = 0x8aU; server[1] = 2U; server[2] = 'h'; server[3] = 'i';
    expect_true(read_frame(server, 4U, storage, sizeof(storage), &frame), "pong parses");
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_OK && output_length == 0U, "pong produces no reply");
    expect_true(session.pong_count == 1UL && session.pong_length == 2U && memcmp(session.pong_payload, "hi", 2U) == 0, "pong is recorded");
    server[1] = 0U;
    expect_true(read_frame(server, 2U, storage, sizeof(storage), &frame), "empty pong parses");
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_OK, "empty pong accepted");
    expect_true(session.pong_count == 2UL && session.pong_length == 0U, "empty pong recorded");

    server[0] = 0x81U; server[1] = 2U; server[2] = 'o'; server[3] = 'k';
    expect_true(read_frame(server, 4U, storage, sizeof(storage), &frame), "text parses");
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_OK && output_length == 0U, "text frame passes through");
    expect_true(session.pong_count == 2UL && !oc_ws_session_closed(&session), "text frame leaves state alone");

    oc_random_source_init(&source, failing_fill, NULL);
    oc_ws_session_init(&session, &source);
    server[0] = 0x89U; server[1] = 1U; server[2] = 'p';
    expect_true(read_frame(server, 3U, storage, sizeof(storage), &frame), "ping parses for failing source");
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_RANDOM_FAILED && output_length == 0U, "pong reports entropy failure");
}

static void test_session_close(void)
{
    oc_random_source source;
    oc_ws_session session;
    oc_ws_frame frame;
    unsigned int counter = 0x20U;
    unsigned char server[128];
    unsigned char storage[128];
    unsigned char output[160];
    const unsigned char code_1000[2] = { 0x03U, 0xe8U };
    const unsigned char code_4000[2] = { 0x0fU, 0xa0U };
    size_t output_length;

    oc_random_source_init(&source, counter_fill, &counter);

    /* Server-initiated close with code and reason: reply echoes the code only. */
    oc_ws_session_init(&session, &source);
    server[0] = 0x88U; server[1] = 5U; server[2] = 0x03U; server[3] = 0xe8U; server[4] = 'b'; server[5] = 'y'; server[6] = 'e';
    expect_true(read_frame(server, 7U, storage, sizeof(storage), &frame), "close parses");
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_OK, "close produces reply");
    expect_true(output_length == 8U && output[0] == 0x88U && output[1] == 0x82U, "close reply is final, masked, 2 bytes");
    expect_true(output[2] == 0x20U && output[3] == 0x21U, "close reply uses fresh mask");
    expect_true(client_frame_matches(output, output_length, OC_WS_OPCODE_CLOSE, code_1000, 2U), "close reply echoes status code");
    expect_true(oc_ws_session_closed(&session) && session.close_code == 1000U, "close marks session closed with code");

    output_length = 77U;
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_CLOSED, "second close produces no reply");
    expect_true(output_length == 0U, "second close output length is zero");
    server[0] = 0x89U; server[1] = 0U;
    expect_true(read_frame(server, 2U, storage, sizeof(storage), &frame), "ping after close parses");
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_CLOSED && output_length == 0U, "ping after close is not answered");
    server[0] = 0x81U; server[1] = 1U; server[2] = 'x';
    expect_true(read_frame(server, 3U, storage, sizeof(storage), &frame), "text after close parses");
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_CLOSED, "text after close reports closed");
    expect_true(oc_ws_session_close(&session, 1000U, output, sizeof(output), &output_length) == OC_WS_CLOSED && output_length == 0U, "client close after peer close is suppressed");

    /* Server close without status: reply carries an empty payload. */
    oc_ws_session_init(&session, &source);
    server[0] = 0x88U; server[1] = 0U;
    expect_true(read_frame(server, 2U, storage, sizeof(storage), &frame), "empty close parses");
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_OK, "empty close produces reply");
    expect_true(output_length == 6U && output[0] == 0x88U && output[1] == 0x80U, "empty close reply has no payload");
    expect_true(oc_ws_session_closed(&session) && session.close_code == OC_WS_CLOSE_NO_STATUS, "empty close recorded as no-status");

    /* Code-only close with a private-range code. */
    oc_ws_session_init(&session, &source);
    server[1] = 2U; server[2] = 0x0fU; server[3] = 0xa0U;
    expect_true(read_frame(server, 4U, storage, sizeof(storage), &frame), "4000 close parses");
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_OK, "4000 close accepted");
    expect_true(client_frame_matches(output, output_length, OC_WS_OPCODE_CLOSE, code_4000, 2U) && session.close_code == 4000U, "4000 close echoed");

    /* Invalid close payloads leave the session open so the caller can fail the connection. */
    oc_ws_session_init(&session, &source);
    server[1] = 1U; server[2] = 0x03U;
    expect_true(read_frame(server, 3U, storage, sizeof(storage), &frame), "1-byte close parses");
    output_length = 55U;
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_INVALID, "1-byte close payload rejected");
    expect_true(output_length == 0U && !oc_ws_session_closed(&session), "invalid close produces nothing and stays open");
    {
        static const unsigned int bad_codes[] = { 0U, 999U, 1004U, 1005U, 1006U, 1015U, 1016U, 2999U, 5000U, 65535U };
        static const unsigned int good_codes[] = { 1000U, 1001U, 1003U, 1007U, 1011U, 1014U, 3000U, 4999U };
        unsigned int i;
        for (i = 0U; i < sizeof(bad_codes) / sizeof(bad_codes[0]); i++) {
            oc_ws_session_init(&session, &source);
            server[1] = 2U;
            server[2] = (unsigned char)(bad_codes[i] >> 8);
            server[3] = (unsigned char)(bad_codes[i] & 0xffU);
            expect_true(read_frame(server, 4U, storage, sizeof(storage), &frame), "bad-code close parses");
            expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_INVALID, "invalid close code rejected");
            expect_true(!oc_ws_session_closed(&session), "invalid close code keeps session open");
        }
        for (i = 0U; i < sizeof(good_codes) / sizeof(good_codes[0]); i++) {
            oc_ws_session_init(&session, &source);
            server[1] = 2U;
            server[2] = (unsigned char)(good_codes[i] >> 8);
            server[3] = (unsigned char)(good_codes[i] & 0xffU);
            expect_true(read_frame(server, 4U, storage, sizeof(storage), &frame), "good-code close parses");
            expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_OK, "valid close code accepted");
            expect_true(oc_ws_session_closed(&session) && session.close_code == good_codes[i], "valid close code recorded");
        }
    }

    /* Oversized close is rejected even when handed directly to the session. */
    oc_ws_session_init(&session, &source);
    frame.opcode = OC_WS_OPCODE_CLOSE; frame.payload = server; frame.payload_length = 126U;
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_INVALID, "oversized close rejected");

    /* A too-small reply buffer does not consume the close; the retry succeeds once. */
    oc_ws_session_init(&session, &source);
    server[1] = 2U; server[2] = 0x03U; server[3] = 0xe8U;
    expect_true(read_frame(server, 4U, storage, sizeof(storage), &frame), "retry close parses");
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, 7U, &output_length) == OC_WS_BUFFER_TOO_SMALL, "close reply needs output room");
    expect_true(output_length == 0U && !oc_ws_session_closed(&session), "failed close reply leaves session open");
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_OK && output_length == 8U, "close reply retry succeeds");
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_CLOSED, "close reply still sent only once");

    /* Client-initiated close: the peer's answering close is consumed without a second reply. */
    oc_ws_session_init(&session, &source);
    expect_true(oc_ws_session_close(&session, 1001U, output, sizeof(output), &output_length) == OC_WS_OK, "client close builds");
    expect_true(output_length == 8U && output[0] == 0x88U && output[1] == 0x82U, "client close is masked with 2-byte payload");
    expect_true((unsigned char)(output[6] ^ output[2]) == 0x03U && (unsigned char)(output[7] ^ output[3]) == 0xe9U, "client close carries code 1001");
    expect_true(oc_ws_session_closed(&session) && session.close_code == 1001U, "client close marks session closed");
    expect_true(oc_ws_session_close(&session, 1000U, output, sizeof(output), &output_length) == OC_WS_CLOSED && output_length == 0U, "client close sent at most once");
    server[2] = 0x03U; server[3] = 0xe9U;
    expect_true(read_frame(server, 4U, storage, sizeof(storage), &frame), "answering close parses");
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_CLOSED && output_length == 0U, "answering close gets no reply");

    oc_ws_session_init(&session, &source);
    expect_true(oc_ws_session_close(&session, 1005U, output, sizeof(output), &output_length) == OC_WS_INVALID && !oc_ws_session_closed(&session), "client close rejects reserved code");
    expect_true(oc_ws_session_close(&session, 1000U, output, 5U, &output_length) == OC_WS_BUFFER_TOO_SMALL && !oc_ws_session_closed(&session), "client close needs output room");
    expect_true(oc_ws_session_close(NULL, 1000U, output, sizeof(output), &output_length) == OC_WS_INVALID, "client close null session rejected");
    expect_true(oc_ws_session_handle_frame(&session, NULL, output, sizeof(output), &output_length) == OC_WS_INVALID, "null frame rejected");
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), NULL) == OC_WS_INVALID, "null output length rejected");

    oc_random_source_init(&source, failing_fill, NULL);
    oc_ws_session_init(&session, &source);
    expect_true(oc_ws_session_close(&session, 1000U, output, sizeof(output), &output_length) == OC_WS_RANDOM_FAILED && !oc_ws_session_closed(&session), "client close reports entropy failure");
    expect_true(oc_ws_session_handle_frame(&session, &frame, output, sizeof(output), &output_length) == OC_WS_RANDOM_FAILED && !oc_ws_session_closed(&session), "close reply reports entropy failure");
}

int main(void)
{
    test_json();
    test_json_unicode();
    test_gateway_frames();
    test_websocket();
    test_reader_fragments();
    test_reader_lengths();
    test_reader_oversized();
    test_reader_byte_by_byte();
    test_random_source();
    test_websocket_key();
    test_websocket_mask();
    test_session_ping_pong();
    test_session_close();
    if (failures != 0) {
        fprintf(stderr, "%d test(s) failed\n", failures);
        return 1;
    }
    printf("all JSON and WebSocket tests passed\n");
    return 0;
}
