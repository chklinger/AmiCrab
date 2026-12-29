/*
 * The terminal on the wire (1.0.17):
 *   - builders: terminal.open/input/resize/close and the live scope
 *     upgrade; every request is one valid JSON document; input escapes
 *     every control character, keeps UTF-8 and replaces invalid bytes;
 *     bad arguments and short buffers write nothing;
 *   - decoding: terminal.data (escapes, surrogate pairs, decoded in
 *     place), terminal.exit, responses with payloads and errors, the
 *     scope upgrade's answer; hello-ok analysed without tokenising its
 *     snapshot; display text from UTF-8;
 *   - the link: open, data, input once, resize, close; refusal; a window
 *     closed while its open was unanswered (the session is closed when
 *     it arrives); a new window in the same slot; the lost connection
 *     (nothing is sent again); the pending table bound; UTF-8 kept whole
 *     across input requests;
 *   - the grant marker: only for the exact Gateway and token, no secret
 *     in the file, removed and replaced.
 *   - the owner (1.0.18): the agent of a chat session key read like the
 *     Gateway reads it, never guessed; terminal.open names it; windows of
 *     different agents run side by side on one connection, each open
 *     with its own agentId; a PTY reported for another agent is closed
 *     and refused, never used.
 *   With DUMP=dir (argv[1]) every built request is also written there for
 *   scripts/check-term-wire.mjs (the installed Gateway's validators).
 */
#include <stdio.h>
#include <string.h>

#include "openclaw/oc_json.h"
#include "openclaw/oc_term_grant.h"
#include "openclaw/oc_term_link.h"
#include "openclaw/oc_term_proto.h"

#if defined(__VBCC__) || defined(AMIGA)
#define TEST_HOST 0
#else
#define TEST_HOST 1
#include <stdlib.h>
#include <unistd.h>
#endif

static unsigned int failures;
static unsigned int checks;
static const char *dump_dir;
static unsigned int dump_count;

#define CHECK(condition) check((condition) != 0, #condition, __LINE__)

static void check(int ok, const char *text, int line)
{
    checks++;
    if (ok) return;
    failures++;
    printf("FAIL line %d: %s\n", line, text);
}

static oc_json_token tokens[512];

static void dump(const char *kind, const char *json, size_t length)
{
    char path[512];
    FILE *file;
    char number[8];
    unsigned int n = dump_count++;
    if (dump_dir == NULL) return;
    number[0] = (char)('0' + (n / 100U) % 10U);
    number[1] = (char)('0' + (n / 10U) % 10U);
    number[2] = (char)('0' + n % 10U);
    number[3] = '\0';
    strcpy(path, dump_dir);
    strcat(path, "/");
    strcat(path, number);
    strcat(path, "-");
    strcat(path, kind);
    strcat(path, ".json");
    file = fopen(path, "wb");
    if (file == NULL) return;
    fwrite(json, 1U, length, file);
    fclose(file);
}

static int valid_json(const char *json, size_t length)
{
    unsigned int count;
    return oc_json_parse(json, length, tokens, 512U, 16U, &count) == OC_JSON_OK && count > 0U &&
        tokens[0].type == OC_JSON_OBJECT;
}

static void test_builders(void)
{
    char out[2048];
    size_t n;
    static const unsigned char keys[] = { 'l', 's', '\r', 0x03, 0x04, 0x1B, '[', 'A', '"', '\\', 0x00, 0x7F, 0xC3, 0xA4, 0xFF, 0xE2, 0x82 };
    n = oc_term_build_open(out, sizeof(out), "t1", NULL, 80U, 24U);
    CHECK(n > 0U && strcmp(out, "{\"type\":\"req\",\"id\":\"t1\",\"method\":\"terminal.open\",\"params\":{\"cols\":80,\"rows\":24}}") == 0);
    dump("open", out, n);
    n = oc_term_build_open(out, sizeof(out), "t1", "", 80U, 24U);
    CHECK(n > 0U && strcmp(out, "{\"type\":\"req\",\"id\":\"t1\",\"method\":\"terminal.open\",\"params\":{\"cols\":80,\"rows\":24}}") == 0);
    /* 1.0.18: the chat's agent is named explicitly. */
    n = oc_term_build_open(out, sizeof(out), "t1", "ops", 80U, 24U);
    CHECK(n > 0U && strcmp(out, "{\"type\":\"req\",\"id\":\"t1\",\"method\":\"terminal.open\",\"params\":{\"agentId\":\"ops\",\"cols\":80,\"rows\":24}}") == 0);
    dump("open-agent-ops", out, n);
    n = oc_term_build_open(out, sizeof(out), "t1", "main", 132U, 50U);
    CHECK(n > 0U && strstr(out, "\"params\":{\"agentId\":\"main\",\"cols\":132,\"rows\":50}") != NULL);
    dump("open-agent-main", out, n);
    n = oc_term_build_open(out, sizeof(out), "t1",
        "a234567890123456789012345678901234567890123456789012345678901_-", 80U, 24U);
    CHECK(n > 0U && valid_json(out, n));
    dump("open-agent-long", out, n);
    CHECK(oc_term_build_open(out, sizeof(out), "t1", "bad id", 80U, 24U) == 0U);
    CHECK(oc_term_build_open(out, sizeof(out), "t1", "-ops", 80U, 24U) == 0U);
    CHECK(oc_term_build_open(out, sizeof(out), "t1", "o\"ps", 80U, 24U) == 0U);
    CHECK(oc_term_build_open(out, sizeof(out), "t1",
        "a2345678901234567890123456789012345678901234567890123456789012345", 80U, 24U) == 0U);
    CHECK(oc_term_build_open(out, 40U, "t1", "ops", 80U, 24U) == 0U);
    CHECK(oc_term_build_open(out, sizeof(out), "t1", NULL, 0U, 24U) == 0U);
    CHECK(oc_term_build_open(out, sizeof(out), "t1", NULL, 80U, 2001U) == 0U);
    CHECK(oc_term_build_open(out, 20U, "t1", NULL, 80U, 24U) == 0U);
    n = oc_term_build_input(out, sizeof(out), "t2", "sess-1", keys, sizeof(keys));
    CHECK(n > 0U && valid_json(out, n));
    CHECK(strstr(out, "\"data\":\"ls\\u000d\\u0003\\u0004\\u001b[A\\\"\\\\\\u0000\\u007f\xC3\xA4\\ufffd\\ufffd\\ufffd\"") != NULL);
    dump("input", out, n);
    n = oc_term_build_input(out, sizeof(out), "t3", "sess-1", keys, 0U);
    CHECK(n > 0U && strstr(out, "\"data\":\"\"") != NULL);
    CHECK(oc_term_build_input(out, sizeof(out), "t3", "", keys, 1U) == 0U);
    CHECK(oc_term_build_input(out, 40U, "t3", "sess-1", keys, sizeof(keys)) == 0U);
    n = oc_term_build_resize(out, sizeof(out), "t4", "sess-1", 132U, 50U);
    CHECK(n > 0U && strcmp(out, "{\"type\":\"req\",\"id\":\"t4\",\"method\":\"terminal.resize\",\"params\":{\"sessionId\":\"sess-1\",\"cols\":132,\"rows\":50}}") == 0);
    dump("resize", out, n);
    n = oc_term_build_close(out, sizeof(out), "t5", "sess-\"1");
    CHECK(n > 0U && valid_json(out, n) && strstr(out, "\"sessionId\":\"sess-\\\"1\"") != NULL);
    dump("close", out, n);
    n = oc_term_build_scope_request(out, sizeof(out), "t6");
    CHECK(n > 0U && strcmp(out, "{\"type\":\"req\",\"id\":\"t6\",\"method\":\"device.scopes.requestUpgrade\",\"params\":{\"scopes\":[\"operator.read\",\"operator.write\",\"operator.admin\"]}}") == 0);
    dump("upgrade-request", out, n);
    n = oc_term_build_scope_wait(out, sizeof(out), "t7", "req-123");
    CHECK(n > 0U && strcmp(out, "{\"type\":\"req\",\"id\":\"t7\",\"method\":\"device.scopes.waitUpgrade\",\"params\":{\"requestId\":\"req-123\"}}") == 0);
    dump("upgrade-wait", out, n);
    CHECK(oc_term_build_scope_wait(out, sizeof(out), "t7", "") == 0U);
}

static int agent_is(const char *key, oc_term_agent_result expected, const char *agent)
{
    char out[OC_TERM_AGENT_CAPACITY];
    oc_term_agent_result result = oc_term_agent_of_session(key, out, sizeof(out));
    return result == expected && strcmp(out, agent) == 0;
}

/* The chat key's agent, as parseAgentSessionKey + normalizeAgentIdStrict
 * of the installed Gateway read it; nothing is ever guessed. */
static void test_agent_of_session(void)
{
    char small[8];
    CHECK(agent_is("agent:main:main", OC_TERM_AGENT_FOUND, "main"));
    CHECK(agent_is("agent:ops:ios-amiga-0123456789abcdef0123456789abcdef", OC_TERM_AGENT_FOUND, "ops"));
    CHECK(agent_is("agent:Research_2:dashboard:x", OC_TERM_AGENT_FOUND, "research_2"));
    CHECK(agent_is("AGENT:Ops:main", OC_TERM_AGENT_FOUND, "ops"));
    CHECK(agent_is("  agent: ops :main", OC_TERM_AGENT_FOUND, "ops"));
    CHECK(agent_is("agent:a-b:node-x:y", OC_TERM_AGENT_FOUND, "a-b"));
    /* No agent: the Gateway decides (and refuses if it cannot). */
    CHECK(agent_is("main", OC_TERM_AGENT_NONE, ""));
    CHECK(agent_is("amiga-0123", OC_TERM_AGENT_NONE, ""));
    CHECK(agent_is("global", OC_TERM_AGENT_NONE, ""));
    CHECK(agent_is("", OC_TERM_AGENT_NONE, ""));
    CHECK(agent_is("agent:ops", OC_TERM_AGENT_NONE, ""));
    CHECK(agent_is("agents:ops:main", OC_TERM_AGENT_NONE, ""));
    /* Malformed agent part: refused, no main, no default. */
    CHECK(agent_is("agent::main", OC_TERM_AGENT_INVALID, ""));
    CHECK(agent_is("agent:ops:", OC_TERM_AGENT_INVALID, ""));
    CHECK(agent_is("agent:ops::x", OC_TERM_AGENT_INVALID, ""));
    CHECK(agent_is("agent:op s:main", OC_TERM_AGENT_INVALID, ""));
    CHECK(agent_is("agent:-ops:main", OC_TERM_AGENT_INVALID, ""));
    CHECK(agent_is("agent:\xC3\xA4gent:main", OC_TERM_AGENT_INVALID, ""));
    CHECK(agent_is("agent:a2345678901234567890123456789012345678901234567890123456789012345:main",
        OC_TERM_AGENT_INVALID, ""));
    CHECK(agent_is("agent:a234567890123456789012345678901234567890123456789012345678901234:main",
        OC_TERM_AGENT_FOUND, "a234567890123456789012345678901234567890123456789012345678901234"));
    CHECK(oc_term_agent_of_session("agent:ops:main", small, sizeof(small)) == OC_TERM_AGENT_INVALID &&
        small[0] == '\0');
    CHECK(oc_term_agent_of_session(NULL, small, OC_TERM_AGENT_CAPACITY) == OC_TERM_AGENT_INVALID);
    CHECK(oc_term_agent_id_valid("ops") && oc_term_agent_id_valid("0") && !oc_term_agent_id_valid("") &&
        !oc_term_agent_id_valid("_x") && !oc_term_agent_id_valid(NULL));
}

static void test_unescape(void)
{
    char text[64];
    size_t n;
    strcpy(text, "a\\u001b[1mb\\n\\\"\\\\\\ud83d\\ude00\\ud83dx\\u00e4\\/");
    n = oc_term_json_unescape(text, strlen(text));
    CHECK(n == 1U + 1U + 3U + 1U + 1U + 1U + 1U + 4U + 3U + 1U + 2U + 1U);
    CHECK(memcmp(text, "a\033[1mb\n\"\\\xF0\x9F\x98\x80\xEF\xBF\xBDx\xC3\xA4/", n) == 0);
    strcpy(text, "\\uZZZZ\\");
    n = oc_term_json_unescape(text, strlen(text));
    CHECK(n <= 7U);
}

static void test_decode(void)
{
    char message[1024];
    oc_term_frame frame;
    strcpy(message, "{\"type\":\"event\",\"event\":\"terminal.data\",\"payload\":{\"sessionId\":\"s1\",\"seq\":12,\"data\":\"$ \\u001b[32mok\\u001b[0m\\r\\n\"},\"seq\":5}");
    CHECK(oc_term_decode(message, strlen(message), tokens, 64U, &frame));
    CHECK(frame.kind == OC_TERM_FRAME_DATA && strcmp(frame.session_id, "s1") == 0);
    CHECK(frame.data_length == 15U && memcmp(message + frame.data_start, "$ \033[32mok\033[0m\r\n", 15U) == 0);
    strcpy(message, "{\"type\":\"event\",\"event\":\"terminal.exit\",\"payload\":{\"sessionId\":\"s1\",\"exitCode\":3,\"signal\":null,\"reason\":\"process_exit\"}}");
    CHECK(oc_term_decode(message, strlen(message), tokens, 64U, &frame));
    CHECK(frame.kind == OC_TERM_FRAME_EXIT && frame.has_exit_code && frame.exit_code == 3L &&
        strcmp(frame.reason, "process_exit") == 0);
    strcpy(message, "{\"type\":\"event\",\"event\":\"terminal.exit\",\"payload\":{\"sessionId\":\"s1\",\"exitCode\":null,\"reason\":\"error\",\"error\":\"spawn failed\"}}");
    CHECK(oc_term_decode(message, strlen(message), tokens, 64U, &frame));
    CHECK(frame.kind == OC_TERM_FRAME_EXIT && !frame.has_exit_code && strcmp(frame.error_message, "spawn failed") == 0);
    strcpy(message, "{\"type\":\"res\",\"id\":\"t1\",\"ok\":true,\"payload\":{\"sessionId\":\"abc\",\"agentId\":\"main\",\"shell\":\"/bin/zsh\",\"cwd\":\"/w\",\"confined\":false}}");
    CHECK(oc_term_decode(message, strlen(message), tokens, 64U, &frame));
    CHECK(frame.kind == OC_TERM_FRAME_RESPONSE && frame.ok && strcmp(frame.id, "t1") == 0 &&
        strcmp(frame.session_id, "abc") == 0 && strcmp(frame.shell, "/bin/zsh") == 0);
    strcpy(message, "{\"type\":\"res\",\"id\":\"t2\",\"ok\":false,\"error\":{\"code\":\"INVALID_REQUEST\",\"message\":\"missing scope: operator.admin\",\"details\":{\"code\":\"SCOPE\"}}}");
    CHECK(oc_term_decode(message, strlen(message), tokens, 64U, &frame));
    CHECK(!frame.ok && strcmp(frame.error_code, "INVALID_REQUEST") == 0 &&
        strcmp(frame.error_message, "missing scope: operator.admin") == 0 && strcmp(frame.detail_code, "SCOPE") == 0);
    strcpy(message, "{\"type\":\"res\",\"id\":\"t3\",\"ok\":true,\"payload\":{\"status\":\"approved\",\"requestId\":\"r1\",\"deviceToken\":\"new-token\",\"scopes\":[\"operator.read\",\"operator.write\",\"operator.admin\"]}}");
    CHECK(oc_term_decode(message, strlen(message), tokens, 64U, &frame));
    CHECK(strcmp(frame.status, "approved") == 0 && frame.has_device_token &&
        strcmp(frame.device_token, "new-token") == 0 && frame.scopes_admin);
    strcpy(message, "{\"type\":\"res\",\"id\":\"t4\",\"ok\":true,\"payload\":{\"ok\":false}}");
    CHECK(oc_term_decode(message, strlen(message), tokens, 64U, &frame));
    CHECK(frame.has_payload_ok && !frame.payload_ok);
    strcpy(message, "{\"type\":\"event\",\"event\":\"tick\",\"payload\":{\"ts\":1}}");
    CHECK(oc_term_decode(message, strlen(message), tokens, 64U, &frame) && frame.kind == OC_TERM_FRAME_OTHER);
    strcpy(message, "{\"type\":\"event\",");
    CHECK(!oc_term_decode(message, strlen(message), tokens, 64U, &frame));
    /* More tokens than the workspace: not decoded (the caller skips it). */
    strcpy(message, "{\"type\":\"res\",\"id\":\"t9\",\"ok\":true,\"payload\":{\"a\":[1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20]}}");
    CHECK(!oc_term_decode(message, strlen(message), tokens, 16U, &frame));
}

static void test_hello(void)
{
    static char message[8192];
    oc_term_hello hello;
    unsigned int i;
    strcpy(message, "{\"type\":\"res\",\"id\":\"1\",\"ok\":true,\"payload\":{\"type\":\"hello-ok\",\"protocol\":4,"
        "\"server\":{\"version\":\"2026.12.12\",\"connId\":\"c1\"},\"features\":{\"methods\":[\"health\"");
    for (i = 0U; i < 200U; i++) strcat(message, ",\"x.method\"");
    strcat(message, ",\"terminal.open\",\"terminal.input\",\"terminal.resize\",\"terminal.close\","
        "\"device.scopes.requestUpgrade\",\"device.scopes.waitUpgrade\"],\"events\":[\"terminal.data\"]},"
        "\"snapshot\":{\"presence\":[");
    for (i = 0U; i < 100U; i++) strcat(message, i ? ",{\"a\":1}" : "{\"a\":1}");
    strcat(message, "]},\"auth\":{\"role\":\"operator\",\"scopes\":[\"operator.read\",\"operator.write\",\"operator.admin\"]},"
        "\"policy\":{\"maxPayload\":1}}}");
    CHECK(oc_term_hello_decode(message, strlen(message), "1", tokens, 64U, &hello));
    CHECK(hello.ok && hello.scopes_admin && hello.has_terminal && hello.has_upgrade);
    CHECK(!oc_term_hello_decode(message, strlen(message), "2", tokens, 64U, &hello));
    strcpy(message, "{\"type\":\"res\",\"id\":\"1\",\"ok\":true,\"payload\":{\"type\":\"hello-ok\",\"features\":"
        "{\"methods\":[\"health\",\"x\\\"terminal.open\"]},\"auth\":{\"role\":\"operator\",\"scopes\":[\"operator.read\",\"operator.write\"]}}}");
    CHECK(oc_term_hello_decode(message, strlen(message), "1", tokens, 64U, &hello));
    CHECK(hello.ok && !hello.scopes_admin && !hello.has_terminal && !hello.has_upgrade);
    strcpy(message, "{\"type\":\"res\",\"id\":\"1\",\"ok\":false,\"error\":{\"code\":\"NOT_PAIRED\",\"message\":\"pairing required\","
        "\"details\":{\"code\":\"PAIRING_REQUIRED\",\"requestId\":\"r\"}}}");
    CHECK(oc_term_hello_decode(message, strlen(message), "1", tokens, 64U, &hello));
    CHECK(!hello.ok && strcmp(hello.error_code, "NOT_PAIRED") == 0 && strcmp(hello.detail_code, "PAIRING_REQUIRED") == 0);
}

static void test_display(void)
{
    char out[32];
    CHECK(oc_term_text_for_display("caf\xC3\xA9 \xE2\x80\x94 ok\n\x01!", out, sizeof(out)) == 10U &&
        strcmp(out, "caf\xE9 - ok!") == 0);
    CHECK(oc_term_text_for_display("\xFF" "a", out, sizeof(out)) == 2U && strcmp(out, "?a") == 0);
    CHECK(oc_term_text_for_display("abcdef", out, 4U) == 3U && strcmp(out, "abc") == 0);
}

/* --- Link -------------------------------------------------------------- */

static oc_term_link term_link;
static oc_term_want want[OC_TERM_SLOTS];
static const unsigned char *input[OC_TERM_SLOTS];
static size_t input_length[OC_TERM_SLOTS];
static size_t taken[OC_TERM_SLOTS];
static char request[8192];

static size_t step(void)
{
    return oc_term_link_next(&term_link, want, input, input_length, taken, request, sizeof(request));
}

/* The id of the last request ("t<n>"). */
static void request_id(char *id)
{
    const char *p = strstr(request, "\"id\":\"");
    size_t n = 0U;
    id[0] = '\0';
    if (p == NULL) return;
    p += 6;
    while (*p != '"' && n + 1U < OC_TERM_ID_CAPACITY) id[n++] = *p++;
    id[n] = '\0';
}

static int answer(const char *json, oc_term_event *event)
{
    static char message[2048];
    oc_term_frame frame;
    strcpy(message, json);
    if (!oc_term_decode(message, strlen(message), tokens, 128U, &frame)) return -1;
    return oc_term_link_handle(&term_link, message, &frame, event);
}

static int answer_open(const char *id, const char *session, oc_term_event *event)
{
    char json[512];
    strcpy(json, "{\"type\":\"res\",\"id\":\"");
    strcat(json, id);
    strcat(json, "\",\"ok\":true,\"payload\":{\"sessionId\":\"");
    strcat(json, session);
    strcat(json, "\",\"agentId\":\"main\",\"shell\":\"/bin/sh\",\"cwd\":\"/\",\"confined\":false}}");
    return answer(json, event);
}

static int answer_ok(const char *id, oc_term_event *event)
{
    char json[256];
    strcpy(json, "{\"type\":\"res\",\"id\":\"");
    strcat(json, id);
    strcat(json, "\",\"ok\":true,\"payload\":{\"ok\":true}}");
    return answer(json, event);
}

static int answer_open_for(const char *id, const char *session, const char *agent, oc_term_event *event)
{
    char json[512];
    strcpy(json, "{\"type\":\"res\",\"id\":\"");
    strcat(json, id);
    strcat(json, "\",\"ok\":true,\"payload\":{\"sessionId\":\"");
    strcat(json, session);
    strcat(json, "\",\"agentId\":\"");
    strcat(json, agent);
    strcat(json, "\",\"shell\":\"/bin/sh\",\"cwd\":\"/\",\"confined\":false}}");
    return answer(json, event);
}

/* "s<n>" for orphan sessions. */
static void numbered_session(char *output, unsigned int n)
{
    char digits[12];
    unsigned int count = 0U;
    size_t length = 1U;
    output[0] = 's';
    do {
        digits[count++] = (char)('0' + n % 10U);
        n /= 10U;
    } while (n != 0U);
    while (count > 0U) output[length++] = digits[--count];
    output[length] = '\0';
}

static void test_link_lifecycle(void)
{
    oc_term_event event;
    char id[OC_TERM_ID_CAPACITY];
    char open_id[OC_TERM_ID_CAPACITY];
    static const unsigned char typed[] = "echo hi\r";
    oc_term_link_init(&term_link);
    memset(want, 0, sizeof(want));
    memset(input_length, 0, sizeof(input_length));
    CHECK(step() == 0U);
    want[0].in_use = 1;
    want[0].generation = 1UL;
    want[0].cols = 80U;
    want[0].rows = 24U;
    CHECK(step() > 0U && strstr(request, "\"method\":\"terminal.open\"") != NULL &&
        strstr(request, "\"cols\":80,\"rows\":24") != NULL);
    request_id(open_id);
    CHECK(step() == 0U);
    CHECK(oc_term_link_busy(&term_link) && !oc_term_link_open(&term_link, 0U, 1UL));
    /* Typed before the session opened: nothing is sent yet. */
    input[0] = typed;
    input_length[0] = sizeof(typed) - 1U;
    CHECK(step() == 0U && taken[0] == 0U);
    CHECK(answer_open(open_id, "sess-A", &event) == 1 && event.kind == OC_TERM_EVENT_OPENED &&
        event.slot == 0U && strcmp(event.shell, "/bin/sh") == 0);
    CHECK(oc_term_link_open(&term_link, 0U, 1UL));
    CHECK(step() > 0U && strstr(request, "\"method\":\"terminal.input\"") != NULL &&
        strstr(request, "\"sessionId\":\"sess-A\",\"data\":\"echo hi\\u000d\"") != NULL && taken[0] == input_length[0]);
    request_id(id);
    input_length[0] = 0U;
    CHECK(step() == 0U);
    CHECK(answer_ok(id, &event) == 0);
    CHECK(answer("{\"type\":\"event\",\"event\":\"terminal.data\",\"payload\":{\"sessionId\":\"sess-A\",\"seq\":3,\"data\":\"hi\\r\\n\"}}", &event) == 1);
    CHECK(event.kind == OC_TERM_EVENT_DATA && event.length == 4U && memcmp(event.data, "hi\r\n", 4U) == 0);
    /* Output of another session never reaches this window. */
    CHECK(answer("{\"type\":\"event\",\"event\":\"terminal.data\",\"payload\":{\"sessionId\":\"other\",\"seq\":1,\"data\":\"x\"}}", &event) == 0);
    want[0].cols = 100U;
    CHECK(step() > 0U && strstr(request, "\"method\":\"terminal.resize\"") != NULL &&
        strstr(request, "\"sessionId\":\"sess-A\",\"cols\":100,\"rows\":24") != NULL);
    CHECK(step() == 0U);
    /* The window closes. */
    want[0].in_use = 0;
    CHECK(step() > 0U && strstr(request, "\"method\":\"terminal.close\"") != NULL &&
        strstr(request, "\"sessionId\":\"sess-A\"") != NULL);
    CHECK(!oc_term_link_open(&term_link, 0U, 1UL));
    CHECK(step() == 0U);
    CHECK(answer("{\"type\":\"event\",\"event\":\"terminal.data\",\"payload\":{\"sessionId\":\"sess-A\",\"seq\":4,\"data\":\"late\"}}", &event) == 0);
    CHECK(term_link.opens_sent == 1UL && term_link.inputs_sent == 1UL && term_link.input_bytes_sent == 8UL &&
        term_link.resizes_sent == 1UL && term_link.closes_sent == 1UL);
}

static void test_link_refusal_and_exit(void)
{
    oc_term_event event;
    char id[OC_TERM_ID_CAPACITY];
    char json[512];
    oc_term_link_init(&term_link);
    memset(want, 0, sizeof(want));
    memset(input_length, 0, sizeof(input_length));
    want[1].in_use = 1;
    want[1].generation = 7UL;
    want[1].cols = 40U;
    want[1].rows = 10U;
    CHECK(step() > 0U);
    request_id(id);
    strcpy(json, "{\"type\":\"res\",\"id\":\"");
    strcat(json, id);
    strcat(json, "\",\"ok\":false,\"error\":{\"code\":\"UNAVAILABLE\",\"message\":\"terminal is disabled\"}}");
    CHECK(answer(json, &event) == 1 && event.kind == OC_TERM_EVENT_REFUSED && event.slot == 1U &&
        strcmp(event.code, "UNAVAILABLE") == 0 && strcmp(event.message, "terminal is disabled") == 0);
    /* The same window does not try again by itself. */
    CHECK(step() == 0U && !oc_term_link_busy(&term_link));
    /* A new window in that slot does. */
    want[1].generation = 8UL;
    CHECK(step() > 0U);
    request_id(id);
    CHECK(answer_open(id, "sess-B", &event) == 1 && event.kind == OC_TERM_EVENT_OPENED);
    CHECK(answer("{\"type\":\"event\",\"event\":\"terminal.exit\",\"payload\":{\"sessionId\":\"sess-B\",\"exitCode\":0,\"signal\":null,\"reason\":\"process_exit\"}}", &event) == 1);
    CHECK(event.kind == OC_TERM_EVENT_EXITED && event.has_exit_code && event.exit_code == 0L && event.slot == 1U);
    /* An exited session is not closed again. */
    want[1].in_use = 0;
    CHECK(step() == 0U && term_link.closes_sent == 0UL);
}

static void test_link_orphans_and_generations(void)
{
    oc_term_event event;
    char first[OC_TERM_ID_CAPACITY];
    char second[OC_TERM_ID_CAPACITY];
    oc_term_link_init(&term_link);
    memset(want, 0, sizeof(want));
    memset(input_length, 0, sizeof(input_length));
    want[2].in_use = 1;
    want[2].generation = 1UL;
    want[2].cols = 80U;
    want[2].rows = 24U;
    CHECK(step() > 0U);
    request_id(first);
    /* Closed before the answer, and a new window opens in the slot. */
    want[2].generation = 2UL;
    CHECK(step() > 0U && strstr(request, "terminal.open") != NULL);
    request_id(second);
    CHECK(strcmp(first, second) != 0);
    /* The first answer arrives: its session is closed, no window sees it. */
    CHECK(answer_open(first, "orphan", &event) == 0);
    CHECK(step() > 0U && strstr(request, "\"method\":\"terminal.close\"") != NULL &&
        strstr(request, "\"sessionId\":\"orphan\"") != NULL && term_link.orphans_closed == 1UL);
    CHECK(answer_open(second, "current", &event) == 1 && event.generation == 2UL);
    CHECK(answer("{\"type\":\"event\",\"event\":\"terminal.data\",\"payload\":{\"sessionId\":\"orphan\",\"seq\":1,\"data\":\"x\"}}", &event) == 0);
    /* Replacing an open window closes its session first, then opens. */
    want[2].generation = 3UL;
    CHECK(step() > 0U && strstr(request, "terminal.close") != NULL && strstr(request, "\"current\"") != NULL);
    CHECK(step() > 0U && strstr(request, "terminal.open") != NULL);
    /* Independent windows: two slots, two sessions. */
    want[3].in_use = 1;
    want[3].generation = 1UL;
    want[3].cols = 20U;
    want[3].rows = 5U;
    request_id(first);
    CHECK(step() > 0U);
    request_id(second);
    CHECK(answer_open(first, "two", &event) == 1 && event.slot == 2U);
    CHECK(answer_open(second, "three", &event) == 1 && event.slot == 3U);
    CHECK(answer("{\"type\":\"event\",\"event\":\"terminal.data\",\"payload\":{\"sessionId\":\"three\",\"seq\":1,\"data\":\"3\"}}", &event) == 1 &&
        event.slot == 3U);
    CHECK(answer("{\"type\":\"event\",\"event\":\"terminal.data\",\"payload\":{\"sessionId\":\"two\",\"seq\":1,\"data\":\"2\"}}", &event) == 1 &&
        event.slot == 2U);
}

static void test_link_lost_and_bounds(void)
{
    oc_term_event event;
    char id[OC_TERM_ID_CAPACITY];
    static unsigned char big[3000];
    unsigned int i;
    unsigned int lost;
    oc_term_link_init(&term_link);
    memset(want, 0, sizeof(want));
    memset(input_length, 0, sizeof(input_length));
    for (i = 0U; i < 2U; i++) {
        want[i].in_use = 1;
        want[i].generation = 1UL;
        want[i].cols = 80U;
        want[i].rows = 24U;
    }
    CHECK(step() > 0U);
    request_id(id);
    CHECK(answer_open(id, "s0", &event) == 1);
    CHECK(step() > 0U);
    /* Slot 1 is still opening, slot 0 open: both are lost. */
    lost = 0U;
    while (oc_term_link_lost(&term_link, &event)) {
        CHECK(event.kind == OC_TERM_EVENT_LOST);
        lost++;
    }
    CHECK(lost == 2U && !oc_term_link_busy(&term_link));
    /* Nothing is opened or sent again for those windows. */
    big[0] = 'x';
    input[0] = big;
    input_length[0] = 1U;
    CHECK(step() == 0U && taken[0] == 0U);
    /* The late answer of the old connection is unknown now. */
    CHECK(answer_open(id, "s0", &event) == 0);
    /* Large input goes out in chunks, UTF-8 never split, at most four in flight. */
    oc_term_link_init(&term_link);
    want[1].in_use = 0;
    want[0].generation = 2UL;
    CHECK(step() > 0U);
    request_id(id);
    CHECK(answer_open(id, "s1", &event) == 1);
    for (i = 0U; i < sizeof(big); i += 2U) {
        big[i] = 0xC3;
        big[i + 1U] = 0xA4;
    }
    input_length[0] = sizeof(big);
    CHECK(step() > 0U && taken[0] == 1024U);
    CHECK(step() > 0U && taken[0] == 1024U);
    CHECK(step() > 0U && taken[0] == 1024U);
    CHECK(step() > 0U && taken[0] == 1024U);
    CHECK(step() == 0U);
    big[1023] = 0xC3;
    input_length[0] = 1025U;
    oc_term_link_init(&term_link);
    want[0].generation = 3UL;
    CHECK(step() > 0U);
    request_id(id);
    CHECK(answer_open(id, "s2", &event) == 1);
    big[1022] = 'a';
    big[1023] = 0xC3;
    big[1024] = 0xA4;
    CHECK(step() > 0U && taken[0] == 1023U);
    CHECK(valid_json(request, strlen(request)));
}

/* B-W14: unanswered requests time out, error answers to input and
 * resize are never dropped, and closes of orphans are never lost. */
static void test_link_answers_bounded(void)
{
    oc_term_event event;
    char id[OC_TERM_ID_CAPACITY];
    char ids[OC_TERM_PENDING][OC_TERM_ID_CAPACITY];
    static const unsigned char typed[] = "ls\r";
    unsigned int i;
    char session[16];
    /* A request carries its time; one left unanswered is overdue. */
    oc_term_link_init(&term_link);
    memset(want, 0, sizeof(want));
    memset(input_length, 0, sizeof(input_length));
    oc_term_link_clock(&term_link, 100UL);
    want[0].in_use = 1;
    want[0].generation = 1UL;
    want[0].cols = 80U;
    want[0].rows = 24U;
    CHECK(step() > 0U);
    request_id(id);
    CHECK(!oc_term_link_overdue(&term_link, 100UL, 60UL));
    CHECK(!oc_term_link_overdue(&term_link, 160UL, 60UL));
    CHECK(oc_term_link_overdue(&term_link, 161UL, 60UL));
    CHECK(answer_open(id, "sess-E", &event) == 1 && event.kind == OC_TERM_EVENT_OPENED);
    CHECK(!oc_term_link_overdue(&term_link, 100000UL, 60UL));
    /* One resize at a time; the newest size follows the answer. */
    oc_term_link_clock(&term_link, 200UL);
    want[0].cols = 90U;
    CHECK(step() > 0U && strstr(request, "terminal.resize") != NULL && strstr(request, "\"cols\":90") != NULL);
    request_id(id);
    want[0].cols = 100U;
    CHECK(step() == 0U);
    CHECK(oc_term_link_overdue(&term_link, 261UL, 60UL));
    /* A refused resize is counted; the session goes on. */
    strcpy(request, "{\"type\":\"res\",\"id\":\"");
    strcat(request, id);
    strcat(request, "\",\"ok\":false,\"error\":{\"code\":\"INVALID_REQUEST\",\"message\":\"cols out of range\"}}");
    {
        char json[256];
        strcpy(json, request);
        CHECK(answer(json, &event) == 0);
    }
    CHECK(term_link.resizes_failed == 1UL && oc_term_link_open(&term_link, 0U, 1UL));
    CHECK(step() > 0U && strstr(request, "terminal.resize") != NULL && strstr(request, "\"cols\":100") != NULL);
    request_id(id);
    CHECK(answer_ok(id, &event) == 0 && !oc_term_link_overdue(&term_link, 100000UL, 60UL));
    /* A refused input ends the session and closes its PTY. */
    input[0] = typed;
    input_length[0] = sizeof(typed) - 1U;
    CHECK(step() > 0U && strstr(request, "terminal.input") != NULL && taken[0] == 3U);
    request_id(id);
    {
        char json[256];
        strcpy(json, "{\"type\":\"res\",\"id\":\"");
        strcat(json, id);
        strcat(json, "\",\"ok\":false,\"error\":{\"code\":\"NOT_FOUND\",\"message\":\"unknown session\"}}");
        CHECK(answer(json, &event) == 1);
    }
    CHECK(event.kind == OC_TERM_EVENT_FAILED && event.slot == 0U && event.generation == 1UL &&
        strcmp(event.code, "NOT_FOUND") == 0 && strcmp(event.message, "unknown session") == 0);
    CHECK(term_link.inputs_failed == 1UL && !oc_term_link_open(&term_link, 0U, 1UL));
    CHECK(step() > 0U && strstr(request, "terminal.close") != NULL && strstr(request, "\"sess-E\"") != NULL);
    /* Nothing more is sent for that window. */
    CHECK(step() == 0U && taken[0] == 0U);
    input_length[0] = 0U;
    /* Every unanswered open of a window that went away is closed once its
     * answer comes, also beyond the old limit of eight. */
    oc_term_link_init(&term_link);
    memset(want, 0, sizeof(want));
    want[0].in_use = 1;
    want[0].cols = 80U;
    want[0].rows = 24U;
    for (i = 0U; i < OC_TERM_PENDING; i++) {
        want[0].generation = 10UL + i;
        CHECK(step() > 0U && strstr(request, "terminal.open") != NULL);
        request_id(ids[i]);
    }
    want[0].generation = 100UL;
    CHECK(step() == 0U);
    for (i = 0U; i < OC_TERM_PENDING; i++) {
        numbered_session(session, i);
        CHECK(answer_open(ids[i], session, &event) == 0);
    }
    CHECK(term_link.close_count == OC_TERM_PENDING && !oc_term_link_failed(&term_link));
    for (i = 0U; i < OC_TERM_PENDING; i++)
        CHECK(step() > 0U && strstr(request, "terminal.close") != NULL);
    CHECK(term_link.orphans_closed == OC_TERM_PENDING && term_link.close_count == 0U);
    /* A close that finds no room is reported, never dropped silently. */
    oc_term_link_init(&term_link);
    want[0].generation = 1UL;
    CHECK(step() > 0U);
    request_id(id);
    want[0].generation = 2UL;
    CHECK(step() > 0U && strstr(request, "terminal.open") != NULL);
    term_link.close_count = OC_TERM_CLOSE_QUEUE;
    CHECK(answer_open(id, "late", &event) == 0 && oc_term_link_failed(&term_link));
    while (oc_term_link_lost(&term_link, &event)) {
    }
    CHECK(!oc_term_link_failed(&term_link) && term_link.close_count == 0U);
}

/* --- Grant ------------------------------------------------------------- */

/* Multi-agent Gateway (the real refusal of 1.0.17): two windows from
 * chats of different agents and one from a chat without an agent, on the
 * one connection; each open names its own owner, each keeps its own
 * session. */
/* M2: the worker's clock over DateStamp ticks (1/50 s) never goes back,
 * adds at most one step for a clock set forward and survives the raw
 * value wrapping; M1: the request clock skips the time the link did not
 * read the socket. TICK_STEP and the 60 s limit as in oc_term_amiga.c. */
#define TICK_STEP 250UL
#define LIMIT_TICKS (60UL * 50UL)

static oc_term_clock mono;
static oc_term_clock request_clock;
static unsigned long raw_ticks;

/* One pass of the worker's loop: both clocks read, the request stamped
 * and checked like run_sessions does. stalled: this pass did not read. */
static int worker_pass(unsigned long advance, int stalled)
{
    unsigned long active;
    raw_ticks += advance;
    active = oc_term_clock_read(&request_clock, oc_term_clock_read(&mono, raw_ticks, TICK_STEP), ~0UL);
    oc_term_link_clock(&term_link, active);
    oc_term_clock_pause(&request_clock, stalled);
    return oc_term_link_overdue(&term_link, active, LIMIT_TICKS);
}

static void clock_start(unsigned long raw)
{
    raw_ticks = raw;
    oc_term_clock_init(&mono, 50UL);
    oc_term_clock_init(&request_clock, 0UL);
    (void)worker_pass(0UL, 0);
}

/* A terminal.open in flight for slot 0. */
static void open_in_flight(char *id)
{
    oc_term_link_init(&term_link);
    memset(want, 0, sizeof(want));
    memset(input_length, 0, sizeof(input_length));
    want[0].in_use = 1;
    want[0].generation = 1UL;
    want[0].cols = 80U;
    want[0].rows = 24U;
    CHECK(step() > 0U && strstr(request, "terminal.open") != NULL);
    request_id(id);
}

static void test_clock_and_stalls(void)
{
    oc_term_clock c;
    oc_term_event event;
    char id[OC_TERM_ID_CAPACITY];
    unsigned long i;
    /* The clock itself. */
    oc_term_clock_init(&c, 50UL);
    CHECK(oc_term_clock_read(&c, 1000UL, TICK_STEP) == 50UL);
    CHECK(oc_term_clock_read(&c, 1002UL, TICK_STEP) == 52UL);
    /* Set back an hour: nothing added, and from there on normal steps. */
    CHECK(oc_term_clock_read(&c, 1002UL - 180000UL, TICK_STEP) == 52UL);
    CHECK(oc_term_clock_read(&c, 1002UL - 180000UL + 10UL, TICK_STEP) == 62UL);
    /* Set forward a day: one step at most. */
    CHECK(oc_term_clock_read(&c, 1012UL - 180000UL + 4320000UL, TICK_STEP) == 62UL + TICK_STEP);
    /* The raw value wraps (2^32): a small step forward. */
    oc_term_clock_init(&c, 0UL);
    CHECK(oc_term_clock_read(&c, 0xFFFFFFF0UL, TICK_STEP) == 0UL);
    CHECK(oc_term_clock_read(&c, 0x00000010UL, TICK_STEP) == 0x20UL);
    /* Paused: the steps up to the next reading are skipped, then counted. */
    oc_term_clock_pause(&c, 1);
    CHECK(oc_term_clock_read(&c, 0x00000100UL, TICK_STEP) == 0x20UL);
    oc_term_clock_pause(&c, 0);
    CHECK(oc_term_clock_read(&c, 0x00000102UL, TICK_STEP) == 0x22UL);
    oc_term_clock_read(NULL, 1UL, 1UL);
    oc_term_clock_init(NULL, 0UL);
    oc_term_clock_pause(NULL, 1);

    /* M1: the window does not catch up for 90 s (no reading; the answer
     * waits in the socket), then the link reads again: never overdue, and
     * the queued answer is taken. */
    clock_start(5000UL);
    open_in_flight(id);
    for (i = 0UL; i < 25UL; i++) CHECK(!worker_pass(2UL, 0));            /* 1 s reading */
    for (i = 0UL; i < 2250UL; i++) CHECK(!worker_pass(2UL, 1));          /* 90 s stalled */
    CHECK(!worker_pass(2UL, 0));                                         /* resume */
    for (i = 0UL; i < 10UL; i++) CHECK(!worker_pass(2UL, 0));
    CHECK(answer_open(id, "sess-S", &event) == 1 && event.kind == OC_TERM_EVENT_OPENED);
    /* Several stalls of 59 s each, reading a moment between them. */
    want[0].cols = 81U;
    CHECK(step() > 0U && strstr(request, "terminal.resize") != NULL);
    request_id(id);
    for (i = 0UL; i < 3UL; i++) {
        unsigned long j;
        for (j = 0UL; j < 1475UL; j++) CHECK(!worker_pass(2UL, 1));
        for (j = 0UL; j < 5UL; j++) CHECK(!worker_pass(2UL, 0));
    }
    CHECK(answer_ok(id, &event) == 0 && !worker_pass(2UL, 0));

    /* A genuine timeout stays: reading all along, no answer within 60 s. */
    clock_start(77UL);
    open_in_flight(id);
    for (i = 0UL; i < 1500UL; i++) CHECK(!worker_pass(2UL, 0));          /* 60 s */
    CHECK(worker_pass(2UL, 0));                                          /* 60.04 s */
    /* Also with a stall in between: the reading time adds up. */
    clock_start(77UL);
    open_in_flight(id);
    for (i = 0UL; i < 1000UL; i++) CHECK(!worker_pass(2UL, 0));          /* 40 s reading */
    for (i = 0UL; i < 5000UL; i++) CHECK(!worker_pass(2UL, 1));          /* 200 s stalled */
    for (i = 0UL; i < 500UL; i++) CHECK(!worker_pass(2UL, 0));           /* 20 s reading */
    CHECK(worker_pass(2UL, 0));

    /* M2: the clock set back by a day right after the request was sent:
     * no false timeout (formerly the difference wrapped to a huge one). */
    clock_start(10000000UL);
    open_in_flight(id);
    CHECK(!worker_pass(2UL, 0));
    CHECK(!worker_pass(0UL - 4320000UL, 0));
    for (i = 0UL; i < 1400UL; i++) CHECK(!worker_pass(2UL, 0));          /* 56 s more */
    /* The timeout still comes, on time from the reading time. */
    for (i = 0UL; i < 200UL && !worker_pass(2UL, 0); i++) ;
    CHECK(i > 0UL && i < 200UL);
    /* Set forward a week while waiting: at most one step (5 s) counted. */
    clock_start(123456UL);
    open_in_flight(id);
    CHECK(!worker_pass(2UL, 0));
    CHECK(!worker_pass(7UL * 4320000UL, 0));
    for (i = 0UL; i < 1300UL; i++) CHECK(!worker_pass(2UL, 0));          /* 52 s more: 57 s */
    for (i = 0UL; i < 200UL && !worker_pass(2UL, 0); i++) ;
    CHECK(i > 0UL && i < 200UL);
}

static void test_link_multi_agent(void)
{
    oc_term_event event;
    char ops_id[OC_TERM_ID_CAPACITY];
    char main_id[OC_TERM_ID_CAPACITY];
    char none_id[OC_TERM_ID_CAPACITY];
    char json[512];
    oc_term_link_init(&term_link);
    memset(want, 0, sizeof(want));
    memset(input_length, 0, sizeof(input_length));
    want[0].in_use = 1;
    want[0].generation = 1UL;
    want[0].cols = 80U;
    want[0].rows = 24U;
    strcpy(want[0].agent_id, "ops");
    want[1].in_use = 1;
    want[1].generation = 2UL;
    want[1].cols = 80U;
    want[1].rows = 24U;
    strcpy(want[1].agent_id, "main");
    want[2].in_use = 1;
    want[2].generation = 3UL;
    want[2].cols = 80U;
    want[2].rows = 24U;
    CHECK(step() > 0U && strstr(request, "\"params\":{\"agentId\":\"ops\",\"cols\":80,\"rows\":24}") != NULL);
    request_id(ops_id);
    CHECK(step() > 0U && strstr(request, "\"params\":{\"agentId\":\"main\",\"cols\":80,\"rows\":24}") != NULL);
    request_id(main_id);
    CHECK(step() > 0U && strstr(request, "\"params\":{\"cols\":80,\"rows\":24}") != NULL &&
        strstr(request, "agentId") == NULL);
    request_id(none_id);
    CHECK(step() == 0U && term_link.opens_sent == 3UL);
    /* Answers in another order; each lands in its own window. */
    CHECK(answer_open_for(main_id, "sess-main", "main", &event) == 1 && event.kind == OC_TERM_EVENT_OPENED &&
        event.slot == 1U && strcmp(event.agent_id, "main") == 0);
    CHECK(answer_open_for(ops_id, "sess-ops", "OPS", &event) == 1 && event.kind == OC_TERM_EVENT_OPENED &&
        event.slot == 0U && strcmp(event.agent_id, "OPS") == 0);
    /* The Gateway's real refusal for the window without an agent. */
    strcpy(json, "{\"type\":\"res\",\"id\":\"");
    strcat(json, none_id);
    strcat(json, "\",\"ok\":false,\"error\":{\"code\":\"INVALID_REQUEST\",\"message\":"
        "\"Multiple agents are configured, but this operation has no explicit owner. Select an agent explicitly; "
        "CLI callers can pass --agent <id>, channels can add a binding, and ambient services can set their agentId target.\"}}");
    CHECK(answer(json, &event) == 1 && event.kind == OC_TERM_EVENT_REFUSED && event.slot == 2U &&
        strstr(event.message, "has no explicit owner") != NULL);
    CHECK(oc_term_link_open(&term_link, 0U, 1UL) && oc_term_link_open(&term_link, 1U, 2UL) &&
        !oc_term_link_open(&term_link, 2U, 3UL));
    /* Input and resize go to the right session only. */
    input[0] = (const unsigned char *)"a";
    input_length[0] = 1U;
    CHECK(step() > 0U && strstr(request, "\"sessionId\":\"sess-ops\",\"data\":\"a\"") != NULL);
    input_length[0] = 0U;
    want[1].cols = 100U;
    CHECK(step() > 0U && strstr(request, "\"sessionId\":\"sess-main\",\"cols\":100") != NULL);
    CHECK(answer("{\"type\":\"event\",\"event\":\"terminal.data\",\"payload\":{\"sessionId\":\"sess-main\",\"seq\":1,\"data\":\"m\"}}", &event) == 1 &&
        event.slot == 1U);
    /* A new window in slot 0 from a chat of main: a new open names main. */
    want[0].generation = 4UL;
    strcpy(want[0].agent_id, "main");
    CHECK(step() > 0U && strstr(request, "terminal.close") != NULL && strstr(request, "sess-ops") != NULL);
    CHECK(step() > 0U && strstr(request, "\"params\":{\"agentId\":\"main\"") != NULL);
    CHECK(oc_term_link_open(&term_link, 1U, 2UL));
}

/* An opened PTY of another agent is closed at once and refused. */
static void test_link_wrong_agent(void)
{
    oc_term_event event;
    char id[OC_TERM_ID_CAPACITY];
    oc_term_link_init(&term_link);
    memset(want, 0, sizeof(want));
    memset(input_length, 0, sizeof(input_length));
    want[3].in_use = 1;
    want[3].generation = 9UL;
    want[3].cols = 80U;
    want[3].rows = 24U;
    strcpy(want[3].agent_id, "ops");
    CHECK(step() > 0U);
    request_id(id);
    CHECK(answer_open_for(id, "sess-x", "main", &event) == 1 && event.kind == OC_TERM_EVENT_REFUSED &&
        event.slot == 3U && strcmp(event.code, OC_TERM_CODE_WRONG_AGENT) == 0 &&
        strcmp(event.agent_id, "main") == 0);
    CHECK(!oc_term_link_open(&term_link, 3U, 9UL));
    input[3] = (const unsigned char *)"x";
    input_length[3] = 1U;
    CHECK(step() > 0U && strstr(request, "\"method\":\"terminal.close\"") != NULL &&
        strstr(request, "\"sessionId\":\"sess-x\"") != NULL);
    /* Nothing typed reaches it, and the window does not retry. */
    CHECK(step() == 0U && term_link.inputs_sent == 0UL && term_link.opens_sent == 1UL);
    input_length[3] = 0U;
    /* A Gateway answer without agentId is taken as it is. */
    want[3].generation = 10UL;
    CHECK(step() > 0U);
    request_id(id);
    CHECK(answer("{\"type\":\"res\",\"id\":\"t0\",\"ok\":true,\"payload\":{}}", &event) == 0);
    {
        char json[256];
        strcpy(json, "{\"type\":\"res\",\"id\":\"");
        strcat(json, id);
        strcat(json, "\",\"ok\":true,\"payload\":{\"sessionId\":\"sess-y\",\"shell\":\"/bin/sh\"}}");
        CHECK(answer(json, &event) == 1 && event.kind == OC_TERM_EVENT_OPENED && event.agent_id[0] == '\0');
    }
}

static void test_grant(void)
{
    char path[OC_TERM_GRANT_PATH_CAPACITY];
    char base[256];
    char content[512];
    FILE *file;
    size_t n;
#if TEST_HOST
    char dir[200];
    const char *tmp = getenv("TMPDIR");
    /* Never a fixed /tmp: the caller's $TMPDIR (the build's scratch). */
    CHECK(tmp != NULL && tmp[0] != '\0' && strlen(tmp) + 24U < sizeof(dir));
    if (tmp == NULL || tmp[0] == '\0' || strlen(tmp) + 24U >= sizeof(dir)) return;
    strcpy(dir, tmp);
    if (dir[strlen(dir) - 1U] != '/') strcat(dir, "/");
    strcat(dir, "oc-term-grant-XXXXXX");
    CHECK(mkdtemp(dir) != NULL);
    strcpy(base, dir);
    strcat(base, "/OpenClawChat.credentials");
#else
    strcpy(base, "T:oc-term-grant.credentials");
#endif
    CHECK(oc_term_grant_path(base, path, sizeof(path)));
    CHECK(strlen(path) == strlen(base) + strlen(".terminal") && strstr(path, ".credentials.terminal") != NULL);
    CHECK(!oc_term_grant_path(base, path, 10U));
    CHECK(!oc_term_grant_valid(path, "gw", "token-1"));
    CHECK(oc_term_grant_save(path, "gw", "token-1"));
    CHECK(oc_term_grant_valid(path, "gw", "token-1"));
    CHECK(!oc_term_grant_valid(path, "gw", "token-2"));
    CHECK(!oc_term_grant_valid(path, "other", "token-1"));
    file = fopen(path, "rb");
    CHECK(file != NULL);
    if (file != NULL) {
        n = fread(content, 1U, sizeof(content) - 1U, file);
        content[n] = '\0';
        fclose(file);
        CHECK(strstr(content, "token-1") == NULL && strstr(content, "AmiCrab terminal grant 1\ngw\n") == content);
    }
    CHECK(oc_term_grant_save(path, "gw", "token-2"));
    CHECK(!oc_term_grant_valid(path, "gw", "token-1") && oc_term_grant_valid(path, "gw", "token-2"));
    /* A changed file is void. */
    file = fopen(path, "ab");
    if (file != NULL) {
        fputs("x", file);
        fclose(file);
    }
    CHECK(!oc_term_grant_valid(path, "gw", "token-2"));
    oc_term_grant_remove(path);
    CHECK(!oc_term_grant_valid(path, "gw", "token-2"));
    CHECK(!oc_term_grant_save(path, "gw", "bad\ntoken"));
    CHECK(!oc_term_grant_save(path, "", "token"));
#if TEST_HOST
    rmdir(dir);
#endif
}

/* #6 (B-3): one terminal connection serves every window; a window for
 * another Gateway must not join it. */
static void test_same_gateway(void)
{
    static oc_chat_amiga_config a;
    static oc_chat_amiga_config b;
    memset(&a, 0, sizeof(a));
    strcpy(a.host, "gw-a.lan");
    a.port = 18789U;
    strcpy(a.gateway_id, "gw-a.lan:18789");
    strcpy(a.identity_path, "PROGDIR:OpenClaw.identity");
    strcpy(a.credential_path, "PROGDIR:OpenClawChat.credentials");
    strcpy(a.session_key, "agent:main:main");
    b = a;
    CHECK(oc_term_same_gateway(&a, &b));
    /* Another chat or token file on the same Gateway is the same. */
    strcpy(b.session_key, "agent:main:other");
    strcpy(b.token_path, "PROGDIR:OpenClaw.token");
    b.history_limit = 7U;
    CHECK(oc_term_same_gateway(&a, &b));
    /* Profile switch A to B: every login-relevant field counts. */
    b = a;
    strcpy(b.host, "gw-b.lan");
    CHECK(!oc_term_same_gateway(&a, &b));
    b = a;
    b.port = 18790U;
    CHECK(!oc_term_same_gateway(&a, &b));
    b = a;
    b.secure = 1;
    CHECK(!oc_term_same_gateway(&a, &b));
    b = a;
    strcpy(b.tls_fingerprint, "00");
    CHECK(!oc_term_same_gateway(&a, &b));
    b = a;
    strcpy(b.gateway_id, "gw-a.lan:1");
    CHECK(!oc_term_same_gateway(&a, &b));
    b = a;
    strcpy(b.credential_path, "PROGDIR:OpenClawChat.credentials.2");
    CHECK(!oc_term_same_gateway(&a, &b));
    b = a;
    strcpy(b.identity_path, "S:other.identity");
    CHECK(!oc_term_same_gateway(&a, &b));
    /* secure is a flag, not a number. */
    b = a;
    a.secure = 1;
    b.secure = 2;
    CHECK(oc_term_same_gateway(&a, &b));
    CHECK(!oc_term_same_gateway(NULL, &b) && !oc_term_same_gateway(&a, NULL));
}

/* #61: the answer timeout counts from the request, not from the last
 * message; the keepalive from the last traffic. */
static void test_wait_check(void)
{
    /* Events every few seconds keep `quiet` fresh, the answer still times out. */
    CHECK(oc_term_wait_check(100UL, 100UL, 100UL, 60UL, 25UL, 0) == OC_TERM_WAIT_GO_ON);
    CHECK(oc_term_wait_check(160UL, 100UL, 158UL, 60UL, 25UL, 0) == OC_TERM_WAIT_GO_ON);
    CHECK(oc_term_wait_check(161UL, 100UL, 160UL, 60UL, 25UL, 0) == OC_TERM_WAIT_GIVE_UP);
    /* A quiet line wants a PING; with one out it is given up. */
    CHECK(oc_term_wait_check(126UL, 100UL, 100UL, 60UL, 25UL, 0) == OC_TERM_WAIT_PING);
    CHECK(oc_term_wait_check(126UL, 100UL, 100UL, 60UL, 25UL, 1) == OC_TERM_WAIT_GIVE_UP);
    CHECK(oc_term_wait_check(125UL, 100UL, 100UL, 60UL, 25UL, 1) == OC_TERM_WAIT_GO_ON);
    /* Without an answer timeout (the approval wait) only the keepalive. */
    CHECK(oc_term_wait_check(100000UL, 100UL, 99990UL, 0UL, 25UL, 0) == OC_TERM_WAIT_GO_ON);
    CHECK(oc_term_wait_check(100000UL, 100UL, 99970UL, 0UL, 25UL, 0) == OC_TERM_WAIT_PING);
}

/* B-W16 (1.0.20): a refusal is told by its code; the fixed protocol text
 * of the installed Gateway (2026.12.14) only counts with the code it comes
 * with, and anything else shows the Gateway's own text. */
static void test_refusal_by_code(void)
{
    CHECK(oc_term_link_refusal(OC_TERM_CODE_WRONG_AGENT, "", "") == OC_TERM_REFUSAL_WRONG_AGENT);
    /* The Gateway's real answers (respondLaunchBlocked). */
    CHECK(oc_term_link_refusal("UNAVAILABLE", "", "terminal is disabled") == OC_TERM_REFUSAL_DISABLED);
    CHECK(oc_term_link_refusal("UNAVAILABLE", "", "terminal is disabled; see gateway.terminal") ==
        OC_TERM_REFUSAL_DISABLED);
    CHECK(oc_term_link_refusal("INVALID_REQUEST", "",
        "Multiple agents are configured, but this operation has no explicit owner. Select an agent "
        "explicitly; CLI callers can pass --agent <id>") == OC_TERM_REFUSAL_OWNER_REQUIRED);
    /* The Gateway's code for a missing owner, as code or details code. */
    CHECK(oc_term_link_refusal("AGENT_SELECTION_REQUIRED", "", "anything") == OC_TERM_REFUSAL_OWNER_REQUIRED);
    CHECK(oc_term_link_refusal("INVALID_REQUEST", "AGENT_SELECTION_REQUIRED", "") ==
        OC_TERM_REFUSAL_OWNER_REQUIRED);
    /* The same words under another code are not taken for it. */
    CHECK(oc_term_link_refusal("INVALID_REQUEST", "", "terminal is disabled") == OC_TERM_REFUSAL_OTHER);
    CHECK(oc_term_link_refusal("UNAVAILABLE", "", "this operation has no explicit owner") ==
        OC_TERM_REFUSAL_OTHER);
    /* Other refusals that merely contain the words. */
    CHECK(oc_term_link_refusal("UNAVAILABLE", "", "terminal is disabled for agent x") == OC_TERM_REFUSAL_OTHER);
    CHECK(oc_term_link_refusal("UNAVAILABLE", "", "the local terminal is disabled") == OC_TERM_REFUSAL_OTHER);
    CHECK(oc_term_link_refusal("UNAVAILABLE", "", "terminal is not available") == OC_TERM_REFUSAL_OTHER);
    CHECK(oc_term_link_refusal("INVALID_REQUEST", "", "unknown agent \"ops\"") == OC_TERM_REFUSAL_OTHER);
    CHECK(oc_term_link_refusal("", "", "") == OC_TERM_REFUSAL_OTHER);
    CHECK(oc_term_link_refusal(NULL, NULL, NULL) == OC_TERM_REFUSAL_OTHER);
}

int main(int argc, char **argv)
{
    if (argc > 1) dump_dir = argv[1];
    test_builders();
    test_agent_of_session();
    test_refusal_by_code();
    test_unescape();
    test_decode();
    test_hello();
    test_display();
    test_link_lifecycle();
    test_link_refusal_and_exit();
    test_link_orphans_and_generations();
    test_link_lost_and_bounds();
    test_link_multi_agent();
    test_link_wrong_agent();
    test_link_answers_bounded();
    test_clock_and_stalls();
    test_grant();
    test_same_gateway();
    test_wait_check();
    if (failures != 0U) {
        printf("oc_term_proto: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("oc_term_proto tests passed (%u checks)\n", checks);
    return 0;
}
