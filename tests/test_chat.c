#include <stdio.h>
#include <string.h>

#include "openclaw/oc_chat.h"

static unsigned int failures;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        printf("FAIL: %s\n", name);
        failures++;
    }
}

static oc_json_token tokens[16384];
static char big_json[180000];
static oc_chat_event big_event;

static void append_text(char **end, const char *text)
{
    size_t length;
    length = strlen(text);
    memcpy(*end, text, length);
    *end += length;
    **end = '\0';
}

static void append_uint(char **end, unsigned int value)
{
    char digits[10];
    unsigned int count;
    count = 0U;
    do {
        digits[count++] = (char)('0' + value % 10U);
        value /= 10U;
    } while (value != 0U);
    while (count != 0U) *(*end)++ = digits[--count];
    **end = '\0';
}

/* A final reply larger than the event buffer is cut and flagged, never empty. */
static void test_truncation(void)
{
    size_t used;
    size_t i;
    strcpy(big_json, "{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"r\",\"sessionKey\":\"agent:main:main\",\"seq\":5,\"state\":\"final\",\"message\":{\"role\":\"assistant\",\"content\":[{\"type\":\"text\",\"text\":\"");
    used = strlen(big_json);
    for (i = 0U; i < 34000U; i += 2U) {
        /* U+00E4 as raw UTF-8, so a byte cut could split a character. */
        big_json[used++] = (char)0xc3;
        big_json[used++] = (char)0xa4;
    }
    big_json[used] = '\0';
    strcat(big_json, "\"}]}}}");
    expect_true(oc_chat_decode_event(big_json, strlen(big_json), "agent:main:main", &big_event) == OC_OK,
        "oversized final reply decodes");
    used = strlen(big_event.text);
    expect_true(big_event.truncated && used > 30000U && used < OC_CHAT_TEXT_CAPACITY,
        "oversized final reply is cut and flagged");
    expect_true(used % 2U == 0U && (unsigned char)big_event.text[used - 1U] == 0xa4U,
        "cut ends on a UTF-8 character boundary");
}

static void test_history(void)
{
    char output[512];
    char small[64];
    char message[64];
    unsigned int included;
    int truncated;
    const char *history;
    const char *failed;
    char *has_more;
    /* C89 caps string literals at 509 bytes, so the fixture is assembled. */
    strcpy(big_json, "{\"type\":\"res\",\"id\":\"h1\",\"ok\":true,\"payload\":{\"sessionKey\":\"agent:main:main\",\"messages\":[");
    strcat(big_json, "{\"role\":\"user\",\"content\":\"Erste Frage\",\"timestamp\":1},");
    strcat(big_json, "{\"role\":\"assistant\",\"content\":[{\"type\":\"thinking\",\"thinking\":\"geheim\"},");
    strcat(big_json, "{\"type\":\"toolCall\",\"id\":\"t\",\"name\":\"x\",\"arguments\":{\"a\":{\"b\":[1,2]}}},");
    strcat(big_json, "{\"type\":\"text\",\"text\":\"Erste Antwort\"}]},");
    strcat(big_json, "{\"role\":\"toolResult\",\"content\":[{\"type\":\"text\",\"text\":\"tool output\"}]},");
    strcat(big_json, "{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":\"Zweite \\u00e4\"}]},");
    strcat(big_json, "{\"role\":\"assistant\",\"content\":[{\"type\":\"output_text\",\"text\":\"Zweite Antwort\"}],");
    strcat(big_json, "\"__openclaw\":{\"id\":\"m5\",\"seq\":5}}],\"hasMore\":false}}");
    history = big_json;
    expect_true(oc_chat_format_history(history, strlen(history), "h1", tokens, 512U,
        "Du", "Assistent", output, sizeof(output), &included, &truncated) == OC_OK, "history formats");
    expect_true(included == 4U && !truncated &&
        strcmp(output, "Du:\nErste Frage\n\nAssistent:\nErste Antwort\n\nDu:\nZweite \xc3\xa4\n\nAssistent:\nZweite Antwort\n\n") == 0,
        "history keeps user/assistant text, skips thinking, tools, tool results");
    has_more = strstr(big_json, "\"hasMore\":false");
    expect_true(has_more != NULL, "history fixture has pagination marker");
    if (has_more != NULL) {
        memcpy(has_more + strlen("\"hasMore\":"), "true ", 5U);
        expect_true(oc_chat_format_history(history, strlen(history), "h1", tokens, 512U,
            "Du", "Assistent", output, sizeof(output), &included, &truncated) == OC_OK && truncated,
            "history marks an older server page as incomplete");
        memcpy(has_more + strlen("\"hasMore\":"), "false", 5U);
    }
    expect_true(oc_chat_format_history(history, strlen(history), "h1", tokens, 512U,
        "Du", "Assistent", small, sizeof(small), &included, &truncated) == OC_OK &&
        truncated && included == 2U && strncmp(small, "Du:\nZweite", 10U) == 0 &&
        strstr(small, "Zweite Antwort") != NULL, "small buffer keeps the newest messages");
    expect_true(oc_chat_format_history(history, strlen(history), "other", tokens, 512U,
        "Du", "Assistent", output, sizeof(output), &included, &truncated) == OC_INVALID_ARGUMENT,
        "history checks the request id");
    expect_true(oc_chat_format_history(history, strlen(history), "h1", tokens, 8U,
        "Du", "Assistent", output, sizeof(output), &included, &truncated) == OC_BUFFER_TOO_SMALL,
        "history reports an exhausted token workspace");
    failed = "{\"type\":\"res\",\"id\":\"h1\",\"ok\":false,\"error\":{\"code\":\"FORBIDDEN\",\"message\":\"missing scope\"}}";
    expect_true(oc_chat_format_history(failed, strlen(failed), "h1", tokens, 512U,
        "Du", "Assistent", output, sizeof(output), &included, &truncated) == OC_INVALID_ARGUMENT,
        "failed history is not formatted");
    expect_true(oc_chat_decode_response_error(failed, strlen(failed), "h1", message, sizeof(message)) == OC_OK &&
        strcmp(message, "missing scope") == 0, "response error message decodes");
    expect_true(oc_chat_decode_response_error(history, strlen(history), "h1", message, sizeof(message)) ==
        OC_INVALID_ARGUMENT, "ok response is not an error");
}

static void test_sessions_paging(void)
{
    char output[320];
    oc_chat_session_entry entries[4];
    oc_chat_sessions_page page;
    unsigned int count;
    expect_true(oc_build_sessions_list_page_request(output, sizeof(output), "s4", 64U, 128UL) == OC_OK &&
        strcmp(output, "{\"type\":\"req\",\"id\":\"s4\",\"method\":\"sessions.list\",\"params\":"
            "{\"includeGlobal\":true,\"includeUnknown\":true,\"rowMode\":\"compact\","
            "\"includeDerivedTitles\":true,\"limit\":64,\"offset\":128}}") == 0,
        "sessions.list page request carries the offset");
    expect_true(oc_build_sessions_list_page_request(output, sizeof(output), "s9", 64U, 0UL) == OC_OK &&
        strstr(output, "offset") == NULL, "first sessions page sends no offset");
    strcpy(big_json, "{\"type\":\"res\",\"id\":\"p1\",\"ok\":true,\"payload\":{\"count\":2,"
        "\"totalCount\":135,\"limitApplied\":2,\"offset\":64,\"nextOffset\":66,\"hasMore\":true,"
        "\"sessions\":[{\"key\":\"agent:main:a\"},{\"key\":\"agent:main:b\"}]}}");
    expect_true(oc_chat_decode_sessions_page(big_json, strlen(big_json), "p1", tokens, 512U,
            entries, 4U, &count, &page) == OC_OK && count == 2U &&
        page.has_more && page.next_offset == 66UL && page.total == 135UL,
        "sessions page decodes hasMore, nextOffset and totalCount");
    strcpy(big_json, "{\"type\":\"res\",\"id\":\"p2\",\"ok\":true,\"payload\":{\"count\":1,"
        "\"totalCount\":135,\"nextOffset\":null,\"hasMore\":false,"
        "\"sessions\":[{\"key\":\"agent:main:z\"}]}}");
    expect_true(oc_chat_decode_sessions_page(big_json, strlen(big_json), "p2", tokens, 512U,
            entries, 4U, &count, &page) == OC_OK && count == 1U && !page.has_more,
        "last sessions page reports no more rows");
    strcpy(big_json, "{\"type\":\"res\",\"id\":\"p3\",\"ok\":true,\"payload\":{"
        "\"hasMore\":true,\"sessions\":[]}}");
    expect_true(oc_chat_decode_sessions_page(big_json, strlen(big_json), "p3", tokens, 512U,
            entries, 4U, &count, &page) == OC_OK && count == 0U && !page.has_more && page.total == 0UL,
        "hasMore without nextOffset is not followed (older Gateways)");
}

static void test_sessions(void)
{
    char output[256];
    oc_chat_session_entry entries[2];
    unsigned int count;
    const char *list;
    expect_true(oc_build_sessions_list_request(output, sizeof(output), "s9", 64U) == OC_OK &&
        strcmp(output, "{\"type\":\"req\",\"id\":\"s9\",\"method\":\"sessions.list\",\"params\":"
            "{\"includeGlobal\":true,\"includeUnknown\":true,\"rowMode\":\"compact\","
            "\"includeDerivedTitles\":true,\"limit\":64}}") == 0,
        "sessions.list requests the bounded Mac Sessions roster");
    expect_true(oc_build_sessions_list_request(output, sizeof(output), "s9", 0U) == OC_INVALID_ARGUMENT,
        "sessions.list rejects zero limit");
    strcpy(big_json, "{\"type\":\"res\",\"id\":\"s9\",\"ok\":true,\"payload\":{\"count\":3,\"sessions\":[");
    strcat(big_json, "{\"key\":\"agent:main:main\",\"displayName\":\"Main\",\"derivedTitle\":\"Plan\",\"updatedAt\":5},");
    strcat(big_json, "{\"key\":\"agent:main:telegram:direct:1\",\"updatedAt\":null},");
    strcat(big_json, "{\"key\":\"agent:main:third\",\"label\":\"Dritte\"}]}}");
    list = big_json;
    expect_true(oc_chat_decode_sessions(list, strlen(list), "s9", tokens, 512U, entries, 2U, &count) == OC_OK &&
        count == 2U, "sessions decode up to capacity");
    expect_true(strcmp(entries[0].key, "agent:main:main") == 0 && strcmp(entries[0].label, "Main") == 0,
        "session label prefers displayName over derived title");
    expect_true(strcmp(entries[1].label, "agent:main:telegram:direct:1") == 0 &&
        (entries[1].flags & OC_CHAT_SESSION_TITLED) == 0U,
        "session without label falls back to its key, untitled");
    expect_true((entries[0].flags & OC_CHAT_SESSION_TITLED) != 0U && entries[0].parent[0] == '\0',
        "titled root session");
}

/* A real busy Gateway returned 61 compact rows and 10,371 JSON tokens. The
 * old 8,192-token workspace made the entire roster appear empty even though
 * the byte buffer was large enough. Keep a dense 64-row response decodable. */
static void test_dense_sessions(void)
{
    static oc_chat_session_entry entries[64];
    char *end;
    unsigned int count;
    unsigned int row;
    unsigned int value;
    end = big_json;
    big_json[0] = '\0';
    append_text(&end, "{\"type\":\"res\",\"id\":\"dense\",\"ok\":true,\"payload\":{\"sessions\":[");
    for (row = 0U; row < 64U; row++) {
        if (row != 0U) append_text(&end, ",");
        append_text(&end, "{\"key\":\"agent:main:dense-");
        append_uint(&end, row);
        append_text(&end, "\",\"derivedTitle\":\"Dense\",\"metrics\":[");
        for (value = 0U; value < 160U; value++) {
            if (value != 0U) append_text(&end, ",");
            append_text(&end, "0");
        }
        append_text(&end, "]}");
    }
    append_text(&end, "]}}");
    expect_true(oc_chat_decode_sessions(big_json, strlen(big_json), "dense", tokens,
        16384U, entries, 64U, &count) == OC_OK && count == 64U,
        "dense 64-row sessions response fits production token workspace");
}

static void test_session_navigation_fields(void)
{
    oc_chat_session_entry entries[4];
    unsigned int count;
    strcpy(big_json, "{\"type\":\"res\",\"id\":\"n1\",\"ok\":true,\"payload\":{\"sessions\":[");
    strcat(big_json, "{\"key\":\"agent:main:a\",\"label\":\"agent:main:a\",\"derivedTitle\":\" Plan \",");
    strcat(big_json, "\"pinned\":true,\"category\":\"Arbeit\",\"kind\":\"group\",\"worktree\":{\"branch\":\"x\"}},");
    strcat(big_json, "{\"key\":\"agent:main:b\",\"parentSessionKey\":\"agent:main:a\",\"spawnedBy\":\"agent:main:z\",");
    strcat(big_json, "\"createdVia\":\"operator\",\"repository\":null,\"pinned\":false},");
    strcat(big_json, "{\"key\":\"agent:main:c\",\"spawnedBy\":\"agent:main:b\",\"execNode\":\"n\"}]}}");
    expect_true(oc_chat_decode_sessions(big_json, strlen(big_json), "n1", tokens, 512U, entries, 4U, &count) ==
        OC_OK && count == 3U, "navigation rows decode");
    expect_true(strcmp(entries[0].label, "Plan") == 0 && (entries[0].flags & OC_CHAT_SESSION_TITLED) != 0U,
        "a label equal to the key is skipped and titles are trimmed");
    expect_true((entries[0].flags & ~(OC_CHAT_SESSION_IDLE | OC_CHAT_SESSION_RUNNING)) == (OC_CHAT_SESSION_TITLED | OC_CHAT_SESSION_PINNED |
        OC_CHAT_SESSION_GROUP_KIND | OC_CHAT_SESSION_CODING) && strcmp(entries[0].category, "Arbeit") == 0,
        "pinned, category, group kind, and coding facts decode");
    expect_true(strcmp(entries[1].parent, "agent:main:a") == 0 &&
        (entries[1].flags & ~(OC_CHAT_SESSION_IDLE | OC_CHAT_SESSION_RUNNING)) == (OC_CHAT_SESSION_SPAWNED | OC_CHAT_SESSION_OPERATOR),
        "parentSessionKey wins over spawnedBy; null repository is not coding");
    expect_true(strcmp(entries[2].parent, "agent:main:b") == 0 &&
        (entries[2].flags & ~(OC_CHAT_SESSION_IDLE | OC_CHAT_SESSION_RUNNING)) == (OC_CHAT_SESSION_SPAWNED | OC_CHAT_SESSION_CODING),
        "spawnedBy is the parent link when no parentSessionKey exists");
    /* Activity facts: none of these rows reports a run, so all are idle. */
    expect_true((entries[0].flags & entries[1].flags & entries[2].flags & OC_CHAT_SESSION_IDLE) != 0U &&
        ((entries[0].flags | entries[1].flags | entries[2].flags) & OC_CHAT_SESSION_RUNNING) == 0U,
        "rows without a run are idle, never running");
}

/* childSessions links children from the parent's side (macOS sidebarChildKeys). */
static void test_child_sessions(void)
{
    oc_chat_session_entry entries[6];
    unsigned int count;
    strcpy(big_json, "{\"type\":\"res\",\"id\":\"c1\",\"ok\":true,\"payload\":{\"sessions\":[");
    strcat(big_json, "{\"key\":\"agent:main:main\",\"childSessions\":[\"agent:main:a\",\" agent:main:b \",");
    strcat(big_json, "\"agent:main:gone\",\"agent:main:main\",7]},");
    strcat(big_json, "{\"key\":\"agent:main:a\"},");
    strcat(big_json, "{\"key\":\"agent:main:b\",\"parentSessionKey\":\"agent:main:x\"},");
    strcat(big_json, "{\"key\":\"agent:main:x\",\"childSessions\":[\"agent:main:c\"]},");
    strcat(big_json, "{\"key\":\"agent:main:c\"}]}}");
    expect_true(oc_chat_decode_sessions(big_json, strlen(big_json), "c1", tokens, 512U, entries, 6U, &count) ==
        OC_OK && count == 5U, "childSessions roster decodes");
    expect_true(strcmp(entries[1].parent, "agent:main:main") == 0 &&
        (entries[1].flags & OC_CHAT_SESSION_LISTED_CHILD) != 0U, "listed child gains its parent");
    expect_true(strcmp(entries[2].parent, "agent:main:x") == 0 &&
        (entries[2].flags & OC_CHAT_SESSION_LISTED_CHILD) == 0U, "a child's own parent link wins");
    expect_true(entries[0].parent[0] == '\0', "self and unknown children are ignored");
    expect_true(strcmp(entries[4].parent, "agent:main:x") == 0, "a later row can list an earlier-unlinked child");
    expect_true(oc_chat_decode_sessions(big_json, strlen(big_json), "c1", tokens, 512U, entries, 2U, &count) ==
        OC_OK && count == 2U && strcmp(entries[1].parent, "agent:main:main") == 0,
        "links stay within the decoded capacity");
}

static void test_create_session(void)
{
    char output[256];
    char key[OC_CHAT_SESSION_CAPACITY];
    const char *created;
    const char *failed;
    expect_true(oc_build_sessions_create_request(output, sizeof(output), "2", "agent:main:amiga-0a1b",
        "agent:main:main") == OC_OK && strcmp(output, "{\"type\":\"req\",\"id\":\"2\",\"method\":"
        "\"sessions.create\",\"params\":{\"key\":\"agent:main:amiga-0a1b\",\"parentSessionKey\":"
        "\"agent:main:main\"}}") == 0, "sessions.create matches the macOS New Thread request");
    expect_true(oc_build_sessions_create_request(output, sizeof(output), "2", "k", "") == OC_OK &&
        strstr(output, "parentSessionKey") == NULL, "no parent without a current session");
    expect_true(oc_build_sessions_create_request(output, sizeof(output), "2", "", "p") == OC_INVALID_ARGUMENT,
        "sessions.create needs a key");
    expect_true(oc_build_sessions_create_request(output, 40U, "2", "agent:main:amiga-0a1b", "p") ==
        OC_BUFFER_TOO_SMALL, "short buffer rejected");
    {
        unsigned char random[16];
        unsigned int i;
        for (i = 0U; i < 16U; i++) random[i] = (unsigned char)(i * 17U);
        expect_true(oc_chat_new_session_key(key, sizeof(key), "agent:ops:telegram:direct:1", random) == OC_OK &&
            strcmp(key, "agent:ops:ios-amiga-00112233445566778899aabbccddeeff") == 0, "new key keeps the agent");
        expect_true(oc_chat_new_session_key(key, sizeof(key), "main", random) == OC_OK &&
            strcmp(key, "ios-amiga-00112233445566778899aabbccddeeff") == 0, "bare key without an agent");
        expect_true(oc_chat_new_session_key(key, 20U, "agent:main:main", random) == OC_BUFFER_TOO_SMALL,
            "new key rejects a short buffer");
    }
    created = "{\"type\":\"res\",\"id\":\"2\",\"ok\":true,\"payload\":{\"ok\":true,"
        "\"key\":\"agent:main:amiga-0a1b\",\"sessionId\":\"s-1\"}}";
    expect_true(oc_chat_decode_create_response(created, strlen(created), "2", tokens, 512U, key, sizeof(key)) ==
        OC_OK && strcmp(key, "agent:main:amiga-0a1b") == 0, "created key decodes");
    expect_true(oc_chat_decode_create_response(created, strlen(created), "3", tokens, 512U, key, sizeof(key)) ==
        OC_INVALID_ARGUMENT, "create response checks the request id");
    expect_true(oc_chat_decode_create_response(created, strlen(created), "2", tokens, 512U, key, 8U) ==
        OC_INVALID_ARGUMENT, "oversized key is rejected, never cut");
    failed = "{\"type\":\"res\",\"id\":\"2\",\"ok\":true,\"payload\":{\"ok\":true}}";
    expect_true(oc_chat_decode_create_response(failed, strlen(failed), "2", tokens, 512U, key, sizeof(key)) ==
        OC_INVALID_ARGUMENT, "create response without key is rejected");
}

static void test_rename_session(void)
{
    char output[384];
    const char *patched;
    expect_true(oc_build_sessions_rename_request(output, sizeof(output), "7",
        "agent:main:dashboard:abc", "Neuer \"Name\"") == OC_OK &&
        strcmp(output, "{\"type\":\"req\",\"id\":\"7\",\"method\":\"sessions.patch\","
            "\"params\":{\"key\":\"agent:main:dashboard:abc\",\"label\":\"Neuer \\\"Name\\\"\"}}") == 0,
        "sessions.patch rename matches the macOS label mutation");
    expect_true(oc_build_sessions_rename_request(output, sizeof(output), "7", "main", "") ==
        OC_INVALID_ARGUMENT, "rename rejects an empty label");
    patched = "{\"type\":\"res\",\"id\":\"7\",\"ok\":true,\"payload\":{\"ok\":true,"
        "\"entry\":{\"key\":\"agent:main:dashboard:abc\",\"label\":\"Neuer Name\"}}}";
    expect_true(oc_chat_decode_success_response(patched, strlen(patched), "7", tokens, 512U) == OC_OK,
        "rename success response decodes");
    expect_true(oc_chat_decode_success_response(patched, strlen(patched), "8", tokens, 512U) ==
        OC_INVALID_ARGUMENT, "rename response checks the request id");
}

/* The persistent session moves its live subscription between sessions and
 * keeps gap detection current for frames it does not decode. */
static void test_subscription_and_sequence(void)
{
    char output[256];
    unsigned long sequence;
    const char *event;
    const char *response;
    expect_true(oc_build_sessions_messages_subscribe_request(output, sizeof(output), "12",
        "agent:main:main") == OC_OK &&
        strcmp(output, "{\"type\":\"req\",\"id\":\"12\",\"method\":\"sessions.messages.subscribe\","
            "\"params\":{\"key\":\"agent:main:main\"}}") == 0, "subscribe shape unchanged");
    expect_true(oc_build_sessions_messages_unsubscribe_request(output, sizeof(output), "13",
        "agent:main:amiga") == OC_OK &&
        strcmp(output, "{\"type\":\"req\",\"id\":\"13\",\"method\":\"sessions.messages.unsubscribe\","
            "\"params\":{\"key\":\"agent:main:amiga\"}}") == 0, "unsubscribe shape");
    expect_true(oc_build_sessions_messages_unsubscribe_request(output, sizeof(output), "13", "") ==
        OC_INVALID_ARGUMENT, "unsubscribe needs a key");
    expect_true(oc_build_sessions_messages_unsubscribe_request(output, 20U, "13", "agent:main:amiga") ==
        OC_BUFFER_TOO_SMALL, "unsubscribe respects the buffer");
    event = "{\"type\":\"event\",\"event\":\"agent\",\"payload\":{\"text\":\",\\\"seq\\\":9\"},\"seq\":42}";
    sequence = 0UL;
    expect_true(oc_chat_event_sequence(event, strlen(event), &sequence) && sequence == 42UL,
        "outer event seq without tokens");
    response = "{\"type\":\"res\",\"id\":\"5\",\"ok\":true,\"payload\":{}}";
    expect_true(!oc_chat_event_sequence(response, strlen(response), &sequence),
        "responses carry no event seq");
    event = "{\"type\":\"event\",\"event\":\"tick\",\"payload\":{}}";
    expect_true(!oc_chat_event_sequence(event, strlen(event), &sequence), "event without seq");
    /* Review A-01: targeted frames carry no outer seq; the payload's seq
     * (chat, agent, session.message "__openclaw") is something else. */
    event = "{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"r\","
        "\"sessionKey\":\"agent:main:main\",\"seq\":77,\"state\":\"delta\"}}";
    expect_true(!oc_chat_event_sequence(event, strlen(event), &sequence),
        "chat payload seq is not the outer seq");
    event = "{\"type\":\"event\",\"event\":\"session.message\",\"payload\":{\"sessionKey\":"
        "\"agent:main:main\",\"message\":{\"__openclaw\":{\"id\":\"m1\",\"seq\":512}}}}";
    expect_true(!oc_chat_event_sequence(event, strlen(event), &sequence),
        "session.message __openclaw seq is not the outer seq");
    event = "{\"type\":\"event\",\"event\":\"agent\",\"payload\":{\"seq\":3,\"data\":[{\"seq\":4}]},"
        "\"seq\":43,\"stateVersion\":{\"presence\":2,\"seq\":8},\"recipientProfileId\":\"p\"}";
    sequence = 0UL;
    expect_true(oc_chat_event_sequence(event, strlen(event), &sequence) && sequence == 43UL,
        "outer seq before stateVersion and recipient");
    event = "{\"type\":\"event\",\"event\":\"agent\",\"payload\":{\"text\":\"}\\\"seq\\\":5\"},"
        "\"seq\" : 44 }";
    sequence = 0UL;
    expect_true(oc_chat_event_sequence(event, strlen(event), &sequence) && sequence == 44UL,
        "brace and seq inside a string do not end the payload");
    event = "{\"type\":\"event\",\"event\":\"agent\",\"payload\":{},\"seq\":\"45\"}";
    expect_true(!oc_chat_event_sequence(event, strlen(event), &sequence), "non-numeric outer seq");
    event = "{\"type\":\"event\",\"event\":\"agent\",\"payload\":{\"seq\":3";
    expect_true(!oc_chat_event_sequence(event, strlen(event), &sequence), "cut frame has no seq");
}

/* Review A-03: a waiting request tells its own answer from other frames. */
static void test_response_identity(void)
{
    const char *frame;
    frame = "{\"type\":\"res\",\"id\":\"12\",\"ok\":true,\"payload\":{}}";
    expect_true(oc_chat_is_response_to(frame, strlen(frame), "12"), "own response recognised");
    expect_true(!oc_chat_is_response_to(frame, strlen(frame), "1") &&
        !oc_chat_is_response_to(frame, strlen(frame), "123"), "id compares whole");
    frame = "{\"ok\":false,\"id\":\"12\",\"error\":{\"message\":\"x\"},\"type\":\"res\"}";
    expect_true(oc_chat_is_response_to(frame, strlen(frame), "12"), "member order does not matter");
    frame = "{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"type\":\"res\",\"id\":\"12\"},\"seq\":3}";
    expect_true(!oc_chat_is_response_to(frame, strlen(frame), "12"),
        "an event whose payload holds the id is foreign");
    frame = "{\"type\":\"res\",\"id\":\"7\",\"ok\":true,\"payload\":{\"id\":\"12\"}}";
    expect_true(!oc_chat_is_response_to(frame, strlen(frame), "12"),
        "another response whose payload holds the id is foreign");
    expect_true(!oc_chat_is_response_to(frame, strlen(frame), "") &&
        !oc_chat_is_response_to(NULL, 0U, "12"), "invalid arguments");
}

/* Review A-05: a run's final with a large message ends the run when the
 * caller's large workspace is used. */
static void test_large_final(void)
{
    char *end;
    unsigned int i;
    oc_chat_event event;
    end = big_json;
    *end = '\0';
    append_text(&end, "{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"run-9\","
        "\"sessionKey\":\"agent:main:main\",\"seq\":12,\"state\":\"final\","
        "\"message\":{\"role\":\"assistant\",\"content\":[");
    for (i = 0U; i < 200U; i++) {
        if (i != 0U) append_text(&end, ",");
        append_text(&end, "{\"type\":\"text\",\"text\":\"Teil ");
        append_uint(&end, i);
        append_text(&end, " \"}");
    }
    append_text(&end, "]}}}");
    expect_true(oc_chat_decode_event_any(big_json, strlen(big_json), &event) != OC_OK,
        "large final exceeds the small workspace");
    expect_true(oc_chat_decode_event_any_tokens(big_json, strlen(big_json), tokens, 16384U,
        &event) == OC_OK && event.state == OC_CHAT_STATE_FINAL &&
        strcmp(event.run_id, "run-9") == 0 && strcmp(event.session_key, "agent:main:main") == 0 &&
        strncmp(event.text, "Teil 0 ", 7U) == 0, "large final decodes in the large workspace");
    expect_true(oc_chat_decode_event_any_tokens(big_json, strlen(big_json), tokens, 64U,
        &event) == OC_BUFFER_TOO_SMALL, "too small workspace is reported as such");
    expect_true(oc_chat_decode_event_any_tokens("{\"type\":\"event\",\"event\":\"tick\",\"payload\":{}}",
        44U, tokens, 16384U, &event) == OC_INVALID_ARGUMENT, "other events are no chat event");
}

/*
 * #25 (review A-06): one classification of a chat or agent frame gives
 * every reading the worker's frame readers need, each equal to its own
 * decoder with the same workspace, for one parse.
 */
static oc_chat_stream_frame stream_frame;
static oc_chat_event reference_event;
static oc_chat_progress_event reference_progress;

/* "name: what" into label, cut to its capacity (C89 has no snprintf). */
static void make_label(char *label, size_t capacity, const char *name, const char *what)
{
    label[0] = '\0';
    strncat(label, name, capacity - 1U);
    strncat(label, what, capacity - 1U - strlen(label));
}

static void expect_same_readings(const char *json, size_t length, unsigned int capacity,
    const char *key, const char *name)
{
    oc_chat_run_signal run;
    oc_chat_signal signal;
    oc_result result;
    unsigned long sequence;
    int has_sequence;
    char label[160];
    make_label(label, sizeof(label), name, ": is a stream frame");
    expect_true(oc_chat_classify_stream_frame(json, length, key, tokens, capacity,
        &stream_frame) == OC_OK && stream_frame.parses == 1U, label);
    sequence = 0UL;
    has_sequence = oc_chat_event_sequence(json, length, &sequence);
    make_label(label, sizeof(label), name, ": outer seq");
    expect_true(stream_frame.has_sequence == has_sequence &&
        (!has_sequence || stream_frame.sequence == sequence), label);
    if (stream_frame.chat_frame) {
        result = oc_chat_decode_event_any_tokens(json, length, tokens, capacity, &reference_event);
        make_label(label, sizeof(label), name, ": chat event");
        expect_true(stream_frame.chat_result == result && (result != OC_OK ||
            memcmp(&stream_frame.event, &reference_event, sizeof(reference_event)) == 0), label);
        make_label(label, sizeof(label), name, ": no agent item");
        expect_true(stream_frame.progress_result == OC_INVALID_ARGUMENT, label);
    } else {
        /* That decoder has its own 256-token workspace; the worker's is
         * larger, so only an equal or larger one must give the same item. */
        result = capacity >= 256U
            ? oc_chat_decode_progress_event_any(json, length, &reference_progress)
            : OC_INVALID_ARGUMENT;
        make_label(label, sizeof(label), name, ": agent item");
        expect_true(stream_frame.progress_result == result && (result != OC_OK ||
            memcmp(&stream_frame.progress, &reference_progress, sizeof(reference_progress)) == 0),
            label);
        make_label(label, sizeof(label), name, ": no chat event");
        expect_true(stream_frame.chat_result == OC_INVALID_ARGUMENT, label);
    }
    result = oc_chat_decode_run_signal(json, length, tokens, capacity, &run);
    make_label(label, sizeof(label), name, ": run signal");
    expect_true(stream_frame.run_result == result &&
        memcmp(&stream_frame.run, &run, sizeof(run)) == 0, label);
    result = oc_chat_decode_session_signal(json, length, key, tokens, capacity, &signal);
    make_label(label, sizeof(label), name, ": session signal");
    expect_true(stream_frame.session_result == result && (result == OC_INVALID_ARGUMENT ||
        memcmp(&stream_frame.session, &signal, sizeof(signal)) == 0), label);
}

static void test_stream_frame(void)
{
    static const char *const frames[] = {
        ("{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"r1\",\"sessionKey\":"
            "\"agent:main:main\",\"seq\":2,\"state\":\"delta\",\"deltaText\":\"Hallo\"},\"seq\":41}"),
        ("{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"r1\",\"sessionKey\":"
            "\"agent:main:main\",\"seq\":3,\"state\":\"final\",\"message\":{\"role\":\"assistant\","
            "\"content\":[{\"type\":\"text\",\"text\":\"Fertig\"}]}},\"seq\":42}"),
        ("{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"r1\",\"sessionKey\":"
            "\"agent:main:main\",\"seq\":3,\"state\":\"aborted\"}}"),
        ("{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"r1\",\"sessionKey\":"
            "\"agent:main:main\",\"seq\":3,\"state\":\"error\",\"errorMessage\":\"kaputt\"}}"),
        ("{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"r2\",\"sessionKey\":"
            "\"agent:main:other\",\"seq\":5,\"state\":\"delta\",\"deltaText\":\"x\"},\"seq\":43}"),
        ("{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"r1\",\"sessionKey\":"
            "\"agent:main:main\",\"seq\":3,\"state\":\"thinking\"}}"),
        "{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"sessionKey\":\"agent:main:main\"}}",
        ("{\"type\":\"event\",\"event\":\"agent\",\"payload\":{\"runId\":\"r1\",\"sessionKey\":"
            "\"agent:main:main\",\"stream\":\"item\",\"seq\":7,\"data\":{\"kind\":\"preamble\","
            "\"itemId\":\"i1\",\"progressText\":\"Ich schaue nach\"}},\"seq\":44}"),
        ("{\"type\":\"event\",\"event\":\"agent\",\"payload\":{\"runId\":\"r1\",\"sessionKey\":"
            "\"agent:main:main\",\"stream\":\"lifecycle\",\"seq\":1,\"data\":{\"phase\":\"start\"}}}"),
        ("{\"type\":\"event\",\"event\":\"agent\",\"payload\":{\"runId\":\"r1\",\"sessionKey\":"
            "\"agent:main:main\",\"stream\":\"lifecycle\",\"seq\":9,\"data\":{\"phase\":\"end\"}}}"),
        ("{\"type\":\"event\",\"event\":\"agent\",\"payload\":{\"runId\":\"r3\",\"sessionKey\":"
            "\"agent:main:other\",\"stream\":\"tool\",\"seq\":4,\"data\":{\"name\":\"exec\"}},\"seq\":45}"),
        ("{\"type\":\"event\",\"event\":\"agent\",\"payload\":{\"runId\":\"r1\",\"sessionKey\":"
            "\"agent:main:main\",\"stream\":\"error\",\"seq\":4}}")
    };
    static const char *const others[] = {
        "{\"type\":\"event\",\"event\":\"tick\",\"payload\":{\"ts\":1},\"seq\":46}",
        ("{\"type\":\"event\",\"event\":\"session.message\",\"payload\":{\"sessionKey\":"
            "\"agent:main:main\",\"messageSeq\":8}}"),
        "{\"type\":\"res\",\"id\":\"5\",\"ok\":true,\"payload\":{\"runId\":\"r1\"}}",
        "{\"event\":\"chat\",\"type\":\"event\",\"payload\":{}}"
    };
    unsigned int i;
    char *end;
    for (i = 0U; i < sizeof(frames) / sizeof(frames[0]); i++) {
        char name[48];
        char *at;
        char *number;
        at = name;
        *at = '\0';
        append_text(&at, "stream frame ");
        append_uint(&at, i);
        number = at;
        expect_same_readings(frames[i], strlen(frames[i]), 16384U, "agent:main:main", name);
        append_text(&at, " without key");
        expect_same_readings(frames[i], strlen(frames[i]), 16384U, "", name);
        at = number;
        append_text(&at, " small workspace");
        expect_same_readings(frames[i], strlen(frames[i]), 6U, "agent:main:main", name);
    }
    for (i = 0U; i < sizeof(others) / sizeof(others[0]); i++) {
        memset(&stream_frame, 0x5a, sizeof(stream_frame));
        expect_true(oc_chat_classify_stream_frame(others[i], strlen(others[i]), "agent:main:main",
            tokens, 16384U, &stream_frame) == OC_INVALID_ARGUMENT && stream_frame.parses == 0U,
            "other frames are left to their decoders, unparsed");
    }
    /* A too large chat frame: unknown end unless plainly a delta. */
    expect_true(oc_chat_classify_stream_frame(frames[1], strlen(frames[1]), "agent:main:main",
        tokens, 6U, &stream_frame) == OC_OK && stream_frame.chat_result == OC_BUFFER_TOO_SMALL &&
        stream_frame.run_result == OC_BUFFER_TOO_SMALL &&
        stream_frame.session_result == OC_BUFFER_TOO_SMALL && stream_frame.session.has_sequence &&
        stream_frame.session.sequence == 42UL, "too large final stays a possible run end");
    expect_true(oc_chat_classify_stream_frame(frames[0], strlen(frames[0]), "agent:main:main",
        tokens, 6U, &stream_frame) == OC_OK && stream_frame.session_result == OC_OK &&
        stream_frame.session.kind == OC_CHAT_SIGNAL_NONE, "too large delta only loses its display");
    /* The large final of review A-05 in one parse. */
    end = big_json;
    *end = '\0';
    append_text(&end, "{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"run-9\","
        "\"sessionKey\":\"agent:main:main\",\"seq\":12,\"state\":\"final\","
        "\"message\":{\"role\":\"assistant\",\"content\":[");
    for (i = 0U; i < 200U; i++) {
        if (i != 0U) append_text(&end, ",");
        append_text(&end, "{\"type\":\"text\",\"text\":\"Teil ");
        append_uint(&end, i);
        append_text(&end, " \"}");
    }
    append_text(&end, "]}},\"seq\":99}");
    expect_same_readings(big_json, strlen(big_json), 16384U, "agent:main:main", "large final");
    expect_true(stream_frame.chat_result == OC_OK && stream_frame.event.state == OC_CHAT_STATE_FINAL &&
        stream_frame.run.kind == OC_CHAT_RUN_SIGNAL_END &&
        stream_frame.session.kind == OC_CHAT_SIGNAL_RUN_END && stream_frame.sequence == 99UL,
        "large final ends the run in every reading");
    /* An agent item beyond the small decoder's workspace is read from the
     * shared large parse (the small decoder alone could not). */
    end = big_json;
    *end = '\0';
    append_text(&end, "{\"type\":\"event\",\"event\":\"agent\",\"payload\":{\"runId\":\"r1\","
        "\"sessionKey\":\"agent:main:main\",\"stream\":\"item\",\"seq\":7,\"data\":{\"kind\":"
        "\"answer_candidate\",\"itemId\":\"i9\",\"progressText\":\"Liste\",\"meta\":[");
    for (i = 0U; i < 300U; i++) {
        if (i != 0U) append_text(&end, ",");
        append_uint(&end, i);
    }
    append_text(&end, "]}}}");
    expect_true(oc_chat_decode_progress_event_any(big_json, strlen(big_json), &reference_progress) !=
        OC_OK, "large agent item exceeds the small workspace");
    expect_true(oc_chat_classify_stream_frame(big_json, strlen(big_json), "agent:main:main", tokens,
        16384U, &stream_frame) == OC_OK && stream_frame.progress_result == OC_OK &&
        strcmp(stream_frame.progress.item_id, "i9") == 0 &&
        strcmp(stream_frame.progress.text, "Liste") == 0 &&
        stream_frame.run.kind == OC_CHAT_RUN_SIGNAL_ACTIVE, "large agent item read once");
    expect_true(oc_chat_classify_stream_frame(NULL, 0U, "k", tokens, 16384U, &stream_frame) ==
        OC_INVALID_ARGUMENT && oc_chat_classify_stream_frame(frames[0], strlen(frames[0]), "k",
        tokens, 0U, &stream_frame) == OC_INVALID_ARGUMENT, "invalid arguments");
}

static void test_restore_session(void)
{
    char request[256];
    oc_json_token tokens[64];
    int available;
    const char *samples[] = {
        "{\"type\":\"res\",\"id\":\"d1\",\"ok\":true,\"payload\":{\"session\":{\"key\":\"agent:main:child\"}}}",
        "{\"type\":\"res\",\"id\":\"d1\",\"ok\":true,\"payload\":{\"session\":{\"key\":\"agent:main:child\",\"archived\":true}}}",
        "{\"type\":\"res\",\"id\":\"d1\",\"ok\":true,\"payload\":{\"session\":null}}",
        "{\"type\":\"res\",\"id\":\"d1\",\"ok\":true,\"payload\":{\"session\":{\"key\":\"agent:main:other\"}}}",
        "{\"type\":\"res\",\"id\":\"d1\",\"ok\":false,\"error\":{\"message\":\"offline\"}}",
        "{\"type\":\"res\",\"id\":\"d2\",\"ok\":true,\"payload\":{\"session\":null}}"
    };
    unsigned int i;
    expect_true(oc_build_sessions_describe_request(request, sizeof(request), "d1",
        "agent:main:child") == OC_OK &&
        strcmp(request, "{\"type\":\"req\",\"id\":\"d1\",\"method\":\"sessions.describe\",\"params\":{\"key\":\"agent:main:child\"}}") == 0,
        "restore describes exact key");
    for (i = 0U; i < sizeof(samples) / sizeof(samples[0]); i++) {
        oc_result result;
        available = -1;
        result = oc_chat_decode_session_available(samples[i], strlen(samples[i]), "d1",
            tokens, 64U, "agent:main:child", &available);
        expect_true(i < 3U ? result == OC_OK && available == (i == 0U)
            : result != OC_OK, "restore distinguishes missing from invalid reply");
    }
    /* Review A-03: the Gateway answers with the canonical key. */
    {
        const char *canonical;
        oc_result result;
        canonical = "{\"type\":\"res\",\"id\":\"d1\",\"ok\":true,\"payload\":{\"session\":"
            "{\"key\":\"agent:main:main\"}}}";
        available = -1;
        result = oc_chat_decode_session_available(canonical, strlen(canonical), "d1",
            tokens, 64U, "main", &available);
        expect_true(result == OC_OK && available == 1, "describe answer to the alias main");
        available = -1;
        result = oc_chat_decode_session_available(canonical, strlen(canonical), "d1",
            tokens, 64U, " Agent:Main:Main ", &available);
        expect_true(result == OC_OK && available == 1, "describe answer to another spelling");
        result = oc_chat_decode_session_available(canonical, strlen(canonical), "d1",
            tokens, 64U, "agent:main:other", &available);
        expect_true(result == OC_INVALID_ARGUMENT, "describe answer for another chat stays invalid");
        expect_true(oc_chat_is_response_to(canonical, strlen(canonical), "d1"),
            "undecodable own answer is recognised as own");
    }
}

int main(void)
{
    char output[512];
    char run_id[96];
    oc_chat_event event;
    oc_chat_progress_event progress;
    const char *send_response;
    const char *unknown_state;
    const char *delta;
    const char *final;
    const char *final_with_message;
    const char *commentary;
    test_subscription_and_sequence();
    test_stream_frame();
    expect_true(oc_build_chat_history_request(output, sizeof(output), "h1",
        "agent:main:main", 25U, 196608U) == OC_OK, "history builds");
    expect_true(strstr(output, "\"method\":\"chat.history\"") != NULL &&
        strstr(output, "\"limit\":25") != NULL &&
        strstr(output, "\"maxBytes\":196608") != NULL, "history shape");
    expect_true(oc_build_chat_history_request(output, sizeof(output), "h1",
        "agent:main:main", 0U, 196608U) == OC_INVALID_ARGUMENT, "history rejects zero");
    expect_true(oc_build_chat_history_request(output, sizeof(output), "h1",
        "agent:main:main", 25U, 1023U) == OC_INVALID_ARGUMENT,
        "history rejects a Gateway-invalid byte limit");
    expect_true(oc_build_chat_abort_request(output, sizeof(output), "a1",
        "agent:main:main", "run-1") == OC_OK, "abort builds");
    expect_true(strstr(output, "\"runId\":\"run-1\"") != NULL, "abort run id");
    send_response = "{\"type\":\"res\",\"id\":\"s1\",\"ok\":true,\"payload\":{\"runId\":\"run-1\",\"status\":\"started\"}}";
    expect_true(oc_chat_decode_send_response(send_response, strlen(send_response),
        "s1", run_id, sizeof(run_id)) == OC_OK && strcmp(run_id, "run-1") == 0,
        "send response");
    delta = "{\"type\":\"event\",\"event\":\"chat\",\"seq\":9,\"payload\":{\"runId\":\"run-1\",\"sessionKey\":\"agent:main:main\",\"seq\":2,\"state\":\"delta\",\"deltaText\":\"Hallo \\\"Amiga\\\"!\\n\",\"replace\":true}}";
    expect_true(oc_chat_decode_event(delta, strlen(delta), "agent:main:main", &event) == OC_OK,
        "delta decodes");
    expect_true(event.state == OC_CHAT_STATE_DELTA && event.sequence == 2UL && event.replace &&
        strcmp(event.text, "Hallo \"Amiga\"!\n") == 0, "delta fields");
    final = "{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"run-1\",\"sessionKey\":\"agent:main:main\",\"seq\":3,\"state\":\"final\"}}";
    expect_true(oc_chat_decode_event(final, strlen(final), "agent:main:main", &event) == OC_OK &&
        event.state == OC_CHAT_STATE_FINAL, "final decodes");
    final_with_message = "{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"run-1\",\"sessionKey\":\"agent:main:main\",\"seq\":4,\"state\":\"final\",\"message\":{\"role\":\"assistant\",\"content\":[{\"type\":\"text\",\"text\":\"Finale Antwort\"}]}}}";
    expect_true(oc_chat_decode_event(final_with_message, strlen(final_with_message),
        "agent:main:main", &event) == OC_OK && event.state == OC_CHAT_STATE_FINAL &&
        event.replace && strcmp(event.text, "Finale Antwort") == 0,
        "final message text decodes as authoritative replacement");
    expect_true(oc_chat_decode_event(delta, strlen(delta), "agent:other:x", &event) == OC_INVALID_ARGUMENT,
        "wrong session rejected");
    commentary = "{\"type\":\"event\",\"event\":\"agent\",\"payload\":{"
        "\"runId\":\"run-1\",\"sessionKey\":\"agent:main:main\",\"seq\":7,"
        "\"stream\":\"item\",\"data\":{\"kind\":\"preamble\",\"itemId\":\"note-1\","
        "\"phase\":\"update\",\"progressText\":\"Pruefe die Verbindung.\"}}}";
    expect_true(oc_chat_decode_progress_event(commentary, strlen(commentary),
        "agent:main:main", &progress) == OC_OK && progress.sequence == 7UL &&
        strcmp(progress.run_id, "run-1") == 0 && strcmp(progress.item_id, "note-1") == 0 &&
        strcmp(progress.text, "Pruefe die Verbindung.") == 0,
        "agent commentary progress decodes");
    expect_true(oc_chat_decode_progress_event(commentary, strlen(commentary),
        "agent:other:x", &progress) == OC_INVALID_ARGUMENT,
        "agent commentary checks the session");
    unknown_state = "{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"r\",\"sessionKey\":\"agent:main:main\",\"seq\":1,\"state\":\"mystery\"}}";
    expect_true(oc_chat_decode_event(unknown_state, strlen(unknown_state),
        "agent:main:main", &event) == OC_INVALID_ARGUMENT, "unknown state rejected");
    test_truncation();
    test_history();
    test_sessions();
    test_sessions_paging();
    test_dense_sessions();
    test_session_navigation_fields();
    test_child_sessions();
    test_create_session();
    test_rename_session();
    test_restore_session();
    test_response_identity();
    test_large_final();
    if (failures != 0U) return 1;
    printf("chat tests passed\n");
    return 0;
}
