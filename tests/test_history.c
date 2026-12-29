#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_chat.h"
#include "openclaw/oc_history.h"

/* Allocation failures are injected by compiling the module with counting
 * allocators; stdlib.h is already included, so only its calls are renamed. */
static long fail_after = -1L;
static long allocations;

static void *test_malloc(size_t size)
{
    if (fail_after >= 0L && allocations++ >= fail_after) return NULL;
    return malloc(size);
}

static void *test_realloc(void *block, size_t size)
{
    if (fail_after >= 0L && allocations++ >= fail_after) return NULL;
    return realloc(block, size);
}

#define malloc test_malloc
#define realloc test_realloc
#include "../src/oc_history.c"
#undef malloc
#undef realloc

/* Keep the former production boundary here: the history tests deliberately
 * exercise paging and placeholder fallback at the tighter legacy limit. */
#define TOKENS 8192U
#define TOTAL 200UL

static unsigned int failures;
static oc_json_token tokens[TOKENS];
static char json[262144];
static char text[262144];
static char expected[262144];
static char rendered[262144];
static char message[65536];
static oc_chat_history_page page;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        printf("FAIL: %s\n", name);
        failures++;
    }
}

/* Appends with a cached length: the fixtures are large and the native
 * 68020 run cannot afford quadratic strcat chains. */
static char *put_end;

static void put_start(char *output)
{
    output[0] = '\0';
    put_end = output;
}

static void put(const char *text)
{
    size_t length;
    length = strlen(text);
    memcpy(put_end, text, length + 1U);
    put_end += length;
}

static void put_number(unsigned long value)
{
    char digits[12];
    unsigned int used;
    used = 0U;
    do {
        digits[used++] = (char)('0' + (int)(value % 10UL));
        value /= 10UL;
    } while (value != 0UL);
    while (used != 0U) *put_end++ = digits[--used];
    *put_end = '\0';
}

/* Visible text of a displayable synthetic message, as the Amiga formats it. */
static void expected_block(unsigned long seq)
{
    unsigned int i;
    if (seq % 4UL == 0UL) {
        put("Du:\nFrage ");
        put_number(seq);
        put(" nach dem Stand der Dinge");
    } else {
        put("Assistent:\nAntwort ");
        put_number(seq);
        for (i = 0U; i < 28U; i++) put(" - eine Zeile Erlaeuterung mit Inhalt");
    }
    put("\n\n");
}

static int displayable(unsigned long seq)
{
    return seq % 4UL == 0UL || seq % 4UL == 3UL;
}

/*
 * Tool-heavy messages shaped like the real Gateway's: tool calls with
 * argument arrays, tool results, usage objects, and __openclaw metadata.
 * giant_seq gets a content array far beyond the token workspace.
 */
static void build_message(char *output, unsigned long seq, unsigned long giant_seq)
{
    unsigned int i;
    put_start(output);
    if (seq == giant_seq) {
        put("{\"role\":\"assistant\",\"content\":[");
        for (i = 0U; i < 3200U; i++) put(i == 0U ? "{\"type\":\"x\"}" : ",{\"type\":\"x\"}");
        put("]");
    } else if (seq % 4UL == 0UL) {
        put("{\"role\":\"user\",\"content\":\"Frage ");
        put_number(seq);
        put(" nach dem Stand der Dinge\",\"timestamp\":");
        put_number(seq);
    } else if (seq % 4UL == 1UL) {
        put("{\"role\":\"assistant\",\"content\":[{\"type\":\"toolCall\",\"id\":\"c");
        put_number(seq);
        put("\",\"name\":\"exec\",\"arguments\":{\"command\":\"ls\",\"list\":[");
        for (i = 0U; i < 48U; i++) put(i == 0U ? "1" : ",1");
        put("]}}],\"usage\":{\"input\":1,\"output\":2,\"cacheRead\":3,\"cacheWrite\":4,"
            "\"totalTokens\":10},\"stopReason\":\"toolUse\"");
    } else if (seq % 4UL == 2UL) {
        put("{\"role\":\"toolResult\",\"toolCallId\":\"c");
        put_number(seq - 1UL);
        put("\",\"toolName\":\"exec\",\"isError\":false,"
            "\"content\":[{\"type\":\"text\",\"text\":\"tool output\"}]");
    } else {
        put("{\"role\":\"assistant\",\"content\":[{\"type\":\"text\",\"text\":\"Antwort ");
        put_number(seq);
        for (i = 0U; i < 28U; i++) put(" - eine Zeile Erlaeuterung mit Inhalt");
        put("\"}],\"usage\":{\"input\":1,\"output\":2,\"totalTokens\":3},\"stopReason\":\"stop\"");
    }
    put(",\"__openclaw\":{\"id\":\"m");
    put_number(seq);
    put("\",\"transcriptPosition\":{\"source\":\"s\",\"rawSeq\":");
    put_number(seq + 1000UL);
    put("},\"seq\":");
    put_number(seq);
    put("}}");
}

/*
 * The Gateway's paging over seq 1..total: the newest messages below the
 * tail-relative offset, newest first until max_bytes (at least one message),
 * then nextOffset = total - oldestSeq + 1.
 */
static void build_page(
    unsigned long total,
    unsigned long offset,
    unsigned int max_bytes,
    unsigned int limit,
    unsigned long giant_seq)
{
    unsigned long newest;
    unsigned long oldest;
    unsigned long seq;
    size_t bytes;
    unsigned int count;
    newest = total - offset;
    oldest = newest + 1UL;
    bytes = 2U;
    count = 0U;
    while (oldest > 1UL && count < limit) {
        build_message(message, oldest - 1UL, giant_seq);
        if (count != 0U && bytes + (size_t)(put_end - message) + 1U > max_bytes) break;
        bytes += (size_t)(put_end - message) + 1U;
        oldest--;
        count++;
    }
    /* json is assembled after the scan; build_message reuses put_end. */
    {
        char *end;
        strcpy(json, "{\"type\":\"res\",\"id\":\"p\",\"ok\":true,\"payload\":{\"sessionKey\":\"agent:main:main\",\"messages\":[");
        end = json + strlen(json);
        for (seq = oldest; seq <= newest && count != 0U; seq++) {
            size_t length;
            if (seq != oldest) *end++ = ',';
            build_message(message, seq, giant_seq);
            length = (size_t)(put_end - message);
            memcpy(end, message, length);
            end += length;
        }
        put_end = end;
        *put_end = '\0';
    }
    put("],\"hasMore\":");
    put(oldest > 1UL ? "true" : "false");
    if (oldest > 1UL) {
        put(",\"nextOffset\":");
        put_number(total - oldest + 1UL);
    }
    put(",\"totalMessages\":");
    put_number(total);
    put(",\"sessionInfo\":{\"key\":\"agent:main:main\",\"kind\":\"direct\"}}}");
}

static void expected_range(unsigned long first, unsigned long last)
{
    unsigned long seq;
    put_start(expected);
    for (seq = first; seq <= last; seq++) {
        if (displayable(seq)) expected_block(seq);
    }
}

static int render(const oc_history_doc *doc)
{
    return oc_history_render(doc, "", "", rendered, sizeof(rendered));
}

/* The worker's retry policy around one page request. */
static int fetch_page(unsigned long total, unsigned long offset, unsigned long giant_seq, unsigned int *attempts)
{
    oc_chat_history_attempt attempt;
    oc_result result;
    oc_chat_history_attempt_start(&attempt, 200U);
    *attempts = 0U;
    for (;;) {
        (*attempts)++;
        build_page(total, offset, attempt.max_bytes, attempt.limit, giant_seq);
        result = oc_chat_decode_history_page(json, strlen(json), "p", offset, tokens, TOKENS,
            "Du", "Assistent", text, strlen(json) + 1U, &page);
        if (result == OC_OK) return 1;
        if (result != OC_BUFFER_TOO_SMALL) return 0;
        if (!oc_chat_history_attempt_shrink(&attempt))
            return oc_chat_history_placeholder_page(text, sizeof(text), offset, &page) == OC_OK;
    }
}

static unsigned int count_tokens(void)
{
    unsigned int count;
    static oc_json_token many[32768];
    count = 0U;
    (void)oc_json_parse(json, strlen(json), many, 32768U, 64U, &count);
    return count;
}

static void test_request_builders(void)
{
    char output[256];
    expect_true(oc_build_chat_history_page_request(output, sizeof(output), "4", "agent:main:main",
        200U, OC_CHAT_HISTORY_PAGE_BYTES, 0UL) == OC_OK &&
        strcmp(output, "{\"type\":\"req\",\"id\":\"4\",\"method\":\"chat.history\",\"params\":"
            "{\"sessionKey\":\"agent:main:main\",\"limit\":200,\"maxBytes\":32768}}") == 0,
        "newest page request omits the offset");
    expect_true(oc_build_chat_history_page_request(output, sizeof(output), "5", "agent:main:main",
        1U, 4096U, 4294967295UL) == OC_OK &&
        strstr(output, ",\"limit\":1,\"maxBytes\":4096,\"offset\":4294967295}}") != NULL,
        "older page request carries the Gateway nextOffset");
    expect_true(oc_build_chat_history_page_request(output, 40U, "5", "agent:main:main",
        1U, 4096U, 7UL) == OC_BUFFER_TOO_SMALL, "short page request buffer is reported");
    expect_true(oc_build_chat_history_page_request(output, sizeof(output), "5", "agent:main:main",
        201U, 4096U, 7UL) == OC_INVALID_ARGUMENT, "page request keeps the Gateway count limit");
}

static void test_attempts(void)
{
    oc_chat_history_attempt attempt;
    oc_chat_history_attempt_start(&attempt, 0U);
    expect_true(attempt.max_bytes == 32768U && attempt.limit == 200U, "attempt starts at 32 KiB");
    expect_true(oc_chat_history_attempt_shrink(&attempt) && attempt.max_bytes == 16384U, "shrinks to 16 KiB");
    expect_true(oc_chat_history_attempt_shrink(&attempt) && attempt.max_bytes == 8192U, "shrinks to 8 KiB");
    expect_true(oc_chat_history_attempt_shrink(&attempt) && attempt.max_bytes == 4096U, "shrinks to 4 KiB");
    expect_true(oc_chat_history_attempt_shrink(&attempt) && attempt.max_bytes == 4096U && attempt.limit == 1U,
        "then asks for a single message");
    expect_true(!oc_chat_history_attempt_shrink(&attempt), "then gives up for a placeholder");
}

static void test_decode(void)
{
    static const char shaped[] =
        "{\"type\":\"res\",\"id\":\"p\",\"ok\":true,\"payload\":{\"messages\":["
        "{\"role\":\"user\",\"content\":\"Hallo\",\"__openclaw\":{\"seq\":41}},"
        "{\"role\":\"toolResult\",\"content\":\"x\",\"__openclaw\":{\"seq\":42}},"
        "{\"role\":\"assistant\",\"content\":[{\"type\":\"text\",\"text\":\"Antwort \\u00fc\"}],"
        "\"__openclaw\":{\"seq\":43}}],\"hasMore\":true,\"nextOffset\":17,\"totalMessages\":59}}";
    static const char no_offset[] =
        "{\"type\":\"res\",\"id\":\"p\",\"ok\":true,\"payload\":{\"messages\":["
        "{\"role\":\"user\",\"content\":\"A\"},{\"role\":\"user\",\"content\":\"B\"}],\"hasMore\":true}}";
    static const char stuck[] =
        "{\"type\":\"res\",\"id\":\"p\",\"ok\":true,\"payload\":{\"messages\":[],"
        "\"hasMore\":true,\"nextOffset\":5}}";
    expect_true(oc_chat_decode_history_page(shaped, strlen(shaped), "p", 0UL, tokens, TOKENS,
        "Du", "Assistent", text, sizeof(text), &page) == OC_OK, "page decodes");
    expect_true(page.count == 2U && page.messages == 3U && page.has_more && page.next_offset == 17UL &&
        page.total_messages == 59UL && page.oldest_seq == 41UL && page.newest_seq == 43UL &&
        !page.truncated, "page reports paging fields and the seq range of hidden entries too");
    expect_true(strcmp(text, "Du:\nHallo\n\nAssistent:\nAntwort \xc3\xbc\n\n") == 0 &&
        page.entries[0].seq == 41UL && page.entries[0].offset == 0U && page.entries[0].length == 11U &&
        page.entries[1].seq == 43UL && page.entries[1].offset == 11U,
        "page entries locate formatted messages");
    expect_true(oc_chat_decode_history_page(shaped, strlen(shaped), "other", 0UL, tokens, TOKENS,
        "Du", "Assistent", text, sizeof(text), &page) == OC_INVALID_ARGUMENT, "page checks the request id");
    expect_true(oc_chat_decode_history_page(shaped, strlen(shaped), "p", 0UL, tokens, 16U,
        "Du", "Assistent", text, sizeof(text), &page) == OC_BUFFER_TOO_SMALL, "page reports a token overflow");
    expect_true(oc_chat_decode_history_page(no_offset, strlen(no_offset), "p", 30UL, tokens, TOKENS,
        "Du", "Assistent", text, sizeof(text), &page) == OC_OK && page.has_more && page.next_offset == 32UL &&
        page.oldest_seq == 0UL, "hasMore without nextOffset continues behind the page");
    expect_true(oc_chat_decode_history_page(stuck, strlen(stuck), "p", 5UL, tokens, TOKENS,
        "Du", "Assistent", text, sizeof(text), &page) == OC_OK && !page.has_more,
        "a page that does not move back ends paging");
    expect_true(oc_chat_decode_history_page(shaped, strlen(shaped), "p", 0UL, tokens, TOKENS,
        "Du", "Assistent", text, 16U, &page) == OC_OK && page.truncated && page.count == 1U &&
        strlen(text) < 16U && strcmp(text + strlen(text) - 2U, "\n\n") == 0,
        "a short text buffer cuts visibly and keeps the entry separator");
    expect_true(oc_chat_history_placeholder_page(text, sizeof(text), 9UL, &page) == OC_OK &&
        page.count == 1U && page.skipped == 1U && page.has_more && page.next_offset == 10UL &&
        page.entries[0].seq == 0UL && strstr(text, "skipped") != NULL,
        "placeholder page skips exactly one message");
}

/* 0.6.10 asked for everything in one 192 KiB response with an 8192-token
 * workspace; a tool-heavy history under that byte bound exceeds the tokens. */
static void test_regression_single_response(void)
{
    char output[4096];
    unsigned int included;
    int truncated;
    unsigned int count;
    build_page(TOTAL, 0UL, 196608U, 200U, 0UL);
    count = count_tokens();
    printf("0.6.10-style response: %lu bytes, %u tokens\n", (unsigned long)strlen(json), count);
    expect_true(strlen(json) < 196608U && count > TOKENS,
        "fixture fits the old byte bound but not the token workspace");
    expect_true(strstr(json, "\"hasMore\":false") != NULL, "old request covered the whole history");
    expect_true(oc_chat_format_history(json, strlen(json), "p", tokens, TOKENS, "Du", "Assistent",
        output, sizeof(output), &included, &truncated) == OC_BUFFER_TOO_SMALL,
        "old single-response path fails with too many elements");
}

static void test_paged_assembly(void)
{
    oc_history_doc doc;
    unsigned long offset;
    unsigned int attempts;
    unsigned int pages;
    unsigned int max_tokens;
    oc_history_init(&doc);
    expect_true(fetch_page(TOTAL, 0UL, 0UL, &attempts) && attempts == 1U, "newest page fits at once");
    expect_true(page.has_more && page.newest_seq == TOTAL, "newest page ends at the newest message");
    expect_true(oc_history_set_tail(&doc, &page, text, NULL) == OC_HISTORY_OK, "newest page loads");
    expected_range(page.oldest_seq, TOTAL);
    expect_true(render(&doc) && strcmp(rendered, expected) == 0, "newest page renders");
    pages = 1U;
    max_tokens = 0U;
    while (doc.has_more) {
        unsigned int tokens_used;
        offset = doc.next_offset;
        if (!fetch_page(TOTAL, offset, 0UL, &attempts) || attempts != 1U) {
            expect_true(0, "older page fits the token workspace");
            break;
        }
        tokens_used = count_tokens();
        if (tokens_used > max_tokens) max_tokens = tokens_used;
        expect_true(oc_history_prepend(&doc, &page, text, NULL) == OC_HISTORY_OK, "older page prepends");
        pages++;
        if (pages > 50U) break;
    }
    printf("paged history: %u pages, worst page %u tokens\n", pages, max_tokens);
    expect_true(pages >= 3U && max_tokens < TOKENS / 2U, "history needs several small pages");
    expected_range(1UL, TOTAL);
    expect_true(render(&doc) && strcmp(rendered, expected) == 0 && doc.oldest_seq == 1UL && doc.pages == pages,
        "all pages assemble to the first message in order, each once");
    expect_true(strlen(rendered) > 49152U, "assembled history exceeds the former 48 KiB display cap");
    oc_history_free(&doc);
}

/* Messages arriving between page loads shift the Gateway's tail offsets. */
static void test_shifted_offsets(void)
{
    oc_history_doc doc;
    unsigned int attempts;
    unsigned long total;
    oc_history_init(&doc);
    total = TOTAL;
    (void)fetch_page(total, 0UL, 0UL, &attempts);
    (void)oc_history_set_tail(&doc, &page, text, NULL);
    /* A send adds four messages before the user scrolls up. */
    total += 4UL;
    (void)fetch_page(total, doc.next_offset, 0UL, &attempts);
    expect_true(page.newest_seq >= doc.oldest_seq, "stale offset overlaps loaded messages");
    expect_true(oc_history_prepend(&doc, &page, text, NULL) == OC_HISTORY_OK, "overlapping page prepends");
    /* The refresh after the send merges only the tail. */
    (void)fetch_page(total, 0UL, 0UL, &attempts);
    expect_true(oc_history_set_tail(&doc, &page, text, NULL) == OC_HISTORY_OK, "refreshed tail merges");
    expect_true(doc.has_more && doc.next_offset == total - doc.oldest_seq + 1UL,
        "merged tail keeps paging behind the oldest loaded message");
    expected_range(doc.oldest_seq, total);
    expect_true(render(&doc) && strcmp(rendered, expected) == 0, "no duplicate after overlap and merge");
    while (doc.has_more) {
        (void)fetch_page(total, doc.next_offset, 0UL, &attempts);
        if (oc_history_prepend(&doc, &page, text, NULL) != OC_HISTORY_OK) break;
    }
    expected_range(1UL, total);
    expect_true(render(&doc) && strcmp(rendered, expected) == 0, "shifted history completes in order");
    /* A refresh far beyond the loaded tail cannot connect: replace. */
    total += 400UL;
    (void)fetch_page(total, 0UL, 0UL, &attempts);
    expect_true(oc_history_set_tail(&doc, &page, text, NULL) == OC_HISTORY_RESET && doc.pages == 1U &&
        doc.oldest_seq == page.oldest_seq, "a gap replaces the document");
    expected_range(page.oldest_seq, total);
    expect_true(render(&doc) && strcmp(rendered, expected) == 0, "replaced document shows the new tail");
    oc_history_free(&doc);
}

/* A Gateway event frame with the connection's outer seq. */
static void build_event(unsigned long outer, const char *event, const char *payload)
{
    put_start(json);
    put("{\"type\":\"event\",\"event\":\"");
    put(event);
    put("\",\"payload\":");
    put(payload);
    put(",\"seq\":");
    put_number(outer);
    put("}");
}

static oc_history_live_action feed(oc_history_live *live, const char *key, oc_chat_signal *signal)
{
    return oc_history_live_feed(live, oc_chat_decode_session_signal(json, strlen(json), key,
        tokens, TOKENS, signal), signal);
}

static void test_live_signals(void)
{
    oc_history_live live;
    oc_chat_signal signal;
    unsigned long before_sequence;
    unsigned long before_gaps;
    char request[256];
    expect_true(oc_chat_session_keys_match("main", "agent:main:main") &&
        oc_chat_session_keys_match(" Agent:Main:Main ", "agent:main:main") &&
        !oc_chat_session_keys_match("agent:main:other", "agent:main:main") &&
        !oc_chat_session_keys_match("", ""), "session keys compare like the Gateway");
    expect_true(oc_build_sessions_messages_subscribe_request(request, sizeof(request), "2", "main") == OC_OK &&
        strcmp(request, "{\"type\":\"req\",\"id\":\"2\",\"method\":\"sessions.messages.subscribe\","
            "\"params\":{\"key\":\"main\"}}") == 0, "subscribe request");
    expect_true(oc_build_sessions_messages_subscribe_request(request, 20U, "2", "main") ==
        OC_BUFFER_TOO_SMALL, "subscribe request is bounded");

    oc_history_live_init(&live, 200UL);
    /* The macOS app's user message, committed as seq 201: not loaded yet. */
    build_event(1UL, "session.message", "{\"sessionKey\":\"agent:main:main\",\"messageSeq\":201,"
        "\"message\":{\"role\":\"user\",\"content\":\"Hallo vom Mac\"},\"runId\":\"mac-run-7\"}");
    expect_true(feed(&live, "main", &signal) == OC_HISTORY_LIVE_REFRESH &&
        signal.kind == OC_CHAT_SIGNAL_MESSAGE && signal.message_seq == 201UL &&
        strcmp(signal.run_id, "mac-run-7") == 0, "foreign user message needs the tail (alias key)");
    expect_true(oc_history_live_take_refresh(&live) && !oc_history_live_take_refresh(&live),
        "a refresh is taken once");
    /* Live output and the end of a run that another client started. */
    build_event(2UL, "chat", "{\"runId\":\"mac-run-7\",\"sessionKey\":\"agent:main:main\",\"seq\":1,"
        "\"state\":\"delta\",\"deltaText\":\"Ant\"}");
    expect_true(feed(&live, "agent:main:main", &signal) == OC_HISTORY_LIVE_TEXT &&
        signal.kind == OC_CHAT_SIGNAL_LIVE, "foreign run delta is live text");
    build_event(3UL, "agent", "{\"runId\":\"mac-run-7\",\"sessionKey\":\"agent:main:main\",\"seq\":2,"
        "\"stream\":\"item\",\"data\":{\"kind\":\"preamble\",\"itemId\":\"i1\",\"progressText\":\"x\"}}");
    expect_true(feed(&live, "agent:main:main", &signal) == OC_HISTORY_LIVE_TEXT, "foreign agent item is live text");
    build_event(4UL, "chat", "{\"runId\":\"mac-run-7\",\"sessionKey\":\"agent:main:main\",\"seq\":3,"
        "\"state\":\"final\",\"message\":{\"role\":\"assistant\",\"content\":[{\"type\":\"text\","
        "\"text\":\"Antwort\"}]}}");
    expect_true(feed(&live, "agent:main:main", &signal) == OC_HISTORY_LIVE_REFRESH &&
        signal.kind == OC_CHAT_SIGNAL_RUN_END && oc_history_live_take_refresh(&live),
        "foreign run end needs the tail");
    /* Another session, and a message the window already holds. */
    build_event(5UL, "session.message", "{\"sessionKey\":\"agent:main:other\",\"messageSeq\":900}");
    expect_true(feed(&live, "agent:main:main", &signal) == OC_HISTORY_LIVE_IGNORE &&
        signal.kind == OC_CHAT_SIGNAL_NONE, "other session ignored");
    oc_history_live_merged(&live, 204UL);
    build_event(6UL, "session.message", "{\"sessionKey\":\"agent:main:main\",\"messageSeq\":204}");
    expect_true(feed(&live, "agent:main:main", &signal) == OC_HISTORY_LIVE_IGNORE,
        "already merged message needs no refresh");
    build_event(7UL, "sessions.changed", "{\"sessionKey\":\"agent:main:main\",\"phase\":\"message\"}");
    expect_true(feed(&live, "agent:main:main", &signal) == OC_HISTORY_LIVE_REFRESH &&
        oc_history_live_take_refresh(&live), "sessions.changed message phase needs the tail");
    build_event(8UL, "sessions.changed", "{\"sessionKey\":\"agent:main:main\",\"phase\":\"start\"}");
    expect_true(feed(&live, "agent:main:main", &signal) == OC_HISTORY_LIVE_IGNORE, "lifecycle phase ignored");
    /* Events 9-11 were dropped for a slow client: the gap alone refreshes. */
    build_event(12UL, "health", "{\"ok\":true}");
    expect_true(feed(&live, "agent:main:main", &signal) == OC_HISTORY_LIVE_REFRESH &&
        live.gaps == 1UL && oc_history_live_take_refresh(&live), "event seq gap refreshes the tail");
    build_event(13UL, "health", "{\"ok\":true}");
    expect_true(feed(&live, "agent:main:main", &signal) == OC_HISTORY_LIVE_IGNORE, "no gap, no refresh");
    /* An event too large for the workspace may have been the message. */
    build_event(14UL, "session.message", "{\"sessionKey\":\"agent:main:main\",\"messageSeq\":205}");
    expect_true(oc_history_live_feed(&live, oc_chat_decode_session_signal(json, strlen(json),
        "agent:main:main", tokens, 6U, &signal), &signal) == OC_HISTORY_LIVE_REFRESH &&
        live.lost == 1UL && oc_history_live_take_refresh(&live), "undecodable event refreshes the tail");
    oc_history_live_lost(&live);
    expect_true(live.lost == 2UL && oc_history_live_take_refresh(&live), "oversized frame refreshes the tail");
    /* Large unrelated events are classified without the workspace and keep
     * the seq baseline; the outer seq precedes stateVersion. */
    strcpy(json, "{\"type\":\"event\",\"event\":\"presence\",\"payload\":{\"presence\":[{\"host\":\"a\","
        "\"seq\":99},{\"host\":\"b\"}]},\"seq\":15,\"stateVersion\":{\"presence\":7}}");
    expect_true(oc_chat_decode_session_signal(json, strlen(json), "agent:main:main", tokens, 6U, &signal) ==
        OC_OK && signal.kind == OC_CHAT_SIGNAL_NONE && signal.has_sequence && signal.sequence == 15UL,
        "large presence event: no parse, seq read");
    expect_true(oc_history_live_feed(&live, OC_OK, &signal) == OC_HISTORY_LIVE_IGNORE && live.lost == 2UL,
        "large presence event costs no refresh");
    build_event(16UL, "chat", "{\"runId\":\"r\",\"sessionKey\":\"agent:main:main\",\"seq\":5,\"state\":\"delta\"}");
    expect_true(oc_chat_decode_session_signal(json, strlen(json), "agent:main:main", tokens, 6U, &signal) ==
        OC_OK && signal.kind == OC_CHAT_SIGNAL_NONE, "unreadable live output is only skipped");
    /* Review A-02: a chat frame too large to read may end a run. */
    build_event(17UL, "chat", "{\"runId\":\"r\",\"sessionKey\":\"agent:main:main\",\"seq\":6,\"state\":\"final\"}");
    expect_true(oc_chat_decode_session_signal(json, strlen(json), "agent:main:main", tokens, 6U, &signal) ==
        OC_BUFFER_TOO_SMALL && signal.has_sequence && signal.sequence == 17UL,
        "unreadable chat final is unknown, outer seq kept");
    expect_true(oc_history_live_feed(&live, OC_BUFFER_TOO_SMALL, &signal) == OC_HISTORY_LIVE_REFRESH &&
        live.lost == 3UL && oc_history_live_take_refresh(&live), "unreadable chat final refreshes the tail");
    build_event(18UL, "chat", "{\"runId\":\"r\",\"sessionKey\":\"agent:main:main\",\"seq\":7,\"state\":\"aborted\"}");
    expect_true(oc_chat_decode_session_signal(json, strlen(json), "agent:main:main", tokens, 6U, &signal) ==
        OC_BUFFER_TOO_SMALL, "unreadable chat abort is unknown");
    build_event(19UL, "chat", "{\"runId\":\"r\",\"sessionKey\":\"agent:main:main\",\"seq\":8,\"state\":\"error\"}");
    expect_true(oc_chat_decode_session_signal(json, strlen(json), "agent:main:main", tokens, 6U, &signal) ==
        OC_BUFFER_TOO_SMALL, "unreadable chat error is unknown");
    /* A delta whose text names the final state is still a delta: escaped. */
    build_event(20UL, "chat", "{\"runId\":\"r\",\"sessionKey\":\"agent:main:main\",\"seq\":9,"
        "\"state\":\"delta\",\"deltaText\":\"{\\\"state\\\":\\\"final\\\"}\"}");
    expect_true(oc_chat_decode_session_signal(json, strlen(json), "agent:main:main", tokens, 6U, &signal) ==
        OC_OK && signal.kind == OC_CHAT_SIGNAL_NONE, "unreadable delta quoting a final is skipped");
    /* No readable state at all: counted as unknown, never as a delta. */
    build_event(21UL, "chat", "{\"runId\":\"r\",\"sessionKey\":\"agent:main:main\",\"seq\":10,\"state\" : \"final\"}");
    expect_true(oc_chat_decode_session_signal(json, strlen(json), "agent:main:main", tokens, 6U, &signal) ==
        OC_BUFFER_TOO_SMALL, "unreadable chat of unknown spelling is unknown");
    /* Agent frames stay display only. */
    build_event(22UL, "agent", "{\"runId\":\"r\",\"sessionKey\":\"agent:main:main\",\"seq\":11,\"stream\":\"assistant\"}");
    expect_true(oc_chat_decode_session_signal(json, strlen(json), "agent:main:main", tokens, 6U, &signal) ==
        OC_OK && signal.kind == OC_CHAT_SIGNAL_NONE, "unreadable agent output is only skipped");
    /* Review A-01: a targeted session.message has no outer seq; the seq in
     * its payload must not move the connection's numbering. */
    strcpy(json, "{\"type\":\"event\",\"event\":\"session.message\",\"payload\":{\"sessionKey\":"
        "\"agent:main:other\",\"message\":{\"__openclaw\":{\"id\":\"m\",\"seq\":900}}}}");
    expect_true(oc_chat_decode_session_signal(json, strlen(json), "agent:main:main", tokens, TOKENS, &signal) ==
        OC_OK && !signal.has_sequence, "payload seq of a targeted event is not the outer seq");
    before_sequence = live.last_sequence;
    before_gaps = live.gaps;
    expect_true(oc_history_live_feed(&live, OC_OK, &signal) == OC_HISTORY_LIVE_IGNORE &&
        live.last_sequence == before_sequence && live.gaps == before_gaps,
        "payload seq neither jumps nor opens a gap");
    strcpy(json, "{\"type\":\"res\",\"id\":\"9\",\"ok\":true}");
    expect_true(oc_chat_decode_session_signal(json, strlen(json), "main", tokens, TOKENS, &signal) ==
        OC_INVALID_ARGUMENT, "responses are not events");
}

/*
 * Another client writes while the Amiga pages back: the messages it adds
 * arrive as events during the older-page request, which the worker cannot
 * apply there. The tail refresh afterwards (and a second one after an event
 * gap) merges by seq, so every message appears once and in order.
 */
static void test_live_merge(void)
{
    oc_history_doc doc;
    oc_history_live live;
    oc_chat_signal signal;
    unsigned int attempts;
    unsigned long total;
    int stale;
    oc_history_init(&doc);
    total = TOTAL;
    (void)fetch_page(total, 0UL, 0UL, &attempts);
    expect_true(oc_history_set_tail(&doc, &page, text, NULL) == OC_HISTORY_OK, "live: newest page");
    oc_history_live_init(&live, doc.newest_seq);
    /* The older-page request is sent; a foreign user message (201) and the
     * reply's messages (202-204) are committed before its response. */
    total += 4UL;
    stale = 0;
    build_event(1UL, "session.message", "{\"sessionKey\":\"agent:main:main\",\"messageSeq\":201}");
    if (feed(&live, "agent:main:main", &signal) == OC_HISTORY_LIVE_REFRESH) stale = 1;
    build_event(2UL, "chat", "{\"runId\":\"mac-run-8\",\"sessionKey\":\"agent:main:main\",\"seq\":9,"
        "\"state\":\"final\"}");
    if (feed(&live, "agent:main:main", &signal) == OC_HISTORY_LIVE_REFRESH) stale = 1;
    expect_true(stale, "events during the page fetch mark the tail stale");
    (void)fetch_page(total, doc.next_offset, 0UL, &attempts);
    expect_true(oc_history_prepend(&doc, &page, text, NULL) == OC_HISTORY_OK, "live: older page prepends");
    /* The stale tail is refreshed. */
    expect_true(oc_history_live_take_refresh(&live), "live: refresh due after the page");
    (void)fetch_page(total, 0UL, 0UL, &attempts);
    expect_true(oc_history_set_tail(&doc, &page, text, NULL) == OC_HISTORY_OK, "live: tail merges");
    oc_history_live_merged(&live, doc.newest_seq);
    expected_range(doc.oldest_seq, total);
    expect_true(render(&doc) && strcmp(rendered, expected) == 0,
        "foreign messages appear once at the bottom, in order");
    /* A gap forces another refresh of the same tail: nothing doubles. */
    build_event(6UL, "health", "{\"ok\":true}");
    expect_true(feed(&live, "agent:main:main", &signal) == OC_HISTORY_LIVE_REFRESH &&
        oc_history_live_take_refresh(&live), "live: gap after merge");
    (void)fetch_page(total, 0UL, 0UL, &attempts);
    expect_true(oc_history_set_tail(&doc, &page, text, NULL) == OC_HISTORY_OK, "live: repeated tail merges");
    expect_true(render(&doc) && strcmp(rendered, expected) == 0, "gap refresh deduplicates by seq");
    /* The merged messages' own events, replayed late, need nothing. */
    build_event(7UL, "session.message", "{\"sessionKey\":\"agent:main:main\",\"messageSeq\":204}");
    expect_true(feed(&live, "agent:main:main", &signal) == OC_HISTORY_LIVE_IGNORE, "late replay ignored");
    oc_history_free(&doc);
}

static void test_giant_message(void)
{
    oc_history_doc doc;
    unsigned int attempts;
    unsigned long giant;
    char *placeholder;
    oc_history_init(&doc);
    giant = 151UL;
    (void)fetch_page(TOTAL, 0UL, giant, &attempts);
    (void)oc_history_set_tail(&doc, &page, text, NULL);
    while (doc.has_more) {
        if (!fetch_page(TOTAL, doc.next_offset, giant, &attempts) ||
            oc_history_prepend(&doc, &page, text, NULL) != OC_HISTORY_OK) break;
        if (page.skipped) expect_true(attempts == 5U, "giant message: four byte bounds, one single, give up");
    }
    expect_true(!doc.has_more && render(&doc), "history completes despite the giant message");
    placeholder = strstr(rendered, "[A message is too large");
    expect_true(placeholder != NULL && strstr(rendered, "Frage 152 ") != NULL &&
        strstr(rendered, "Frage 148 ") != NULL && strstr(rendered, "Antwort 147 ") < placeholder &&
        placeholder < strstr(rendered, "Frage 152 "), "placeholder stands at the giant message's place");
    expect_true(strstr(rendered, "Antwort 3 ") != NULL && strstr(rendered, "Frage 4 ") != NULL,
        "pages behind the giant message still load");
    oc_history_free(&doc);
}

static void test_no_memory(void)
{
    oc_history_doc doc;
    unsigned int attempts;
    long point;
    oc_history_result result;
    result = OC_HISTORY_INVALID;
    oc_history_init(&doc);
    (void)fetch_page(TOTAL, 0UL, 0UL, &attempts);
    (void)oc_history_set_tail(&doc, &page, text, NULL);
    expect_true(render(&doc), "baseline renders");
    strcpy(expected, rendered);
    (void)fetch_page(TOTAL, doc.next_offset, 0UL, &attempts);
    for (point = 0L; point < 200L; point++) {
        unsigned long next;
        next = doc.next_offset;
        allocations = 0L;
        fail_after = point;
        result = oc_history_prepend(&doc, &page, text, NULL);
        fail_after = -1L;
        if (result == OC_HISTORY_OK) break;
        expect_true(result == OC_HISTORY_NO_MEMORY && render(&doc) && strcmp(rendered, expected) == 0 &&
            doc.next_offset == next && doc.pages == 1U, "failed prepend leaves the document unchanged");
    }
    expect_true(result == OC_HISTORY_OK && point > 2L, "prepend succeeds once memory is available");
    expect_true(render(&doc), "grown document renders");
    strcpy(expected, rendered);
    (void)fetch_page(TOTAL + 2UL, 0UL, 0UL, &attempts);
    for (point = 0L; point < 200L; point++) {
        allocations = 0L;
        fail_after = point;
        result = oc_history_set_tail(&doc, &page, text, NULL);
        fail_after = -1L;
        if (result == OC_HISTORY_OK) break;
        expect_true(result == OC_HISTORY_NO_MEMORY && render(&doc) && strcmp(rendered, expected) == 0,
            "failed tail merge leaves the document unchanged");
    }
    expect_true(result == OC_HISTORY_OK, "tail merge succeeds once memory is available");
    expect_true(!oc_history_render(&doc, "", "", rendered, 10U), "short render buffer is refused");
    oc_history_free(&doc);
    expect_true(doc.items == NULL && doc.count == 0U, "free resets the document");
}

static int upper_ascii(const char *input, char *output, size_t capacity)
{
    size_t i;
    for (i = 0U; input[i] != '\0' && i + 1U < capacity; i++)
        output[i] = (char)(input[i] >= 'a' && input[i] <= 'z' ? input[i] - 32 : input[i]);
    output[i] = '\0';
    return 1;
}

static void test_convert(void)
{
    oc_history_doc doc;
    unsigned int attempts;
    oc_history_init(&doc);
    (void)fetch_page(TOTAL, 0UL, 0UL, &attempts);
    expect_true(oc_history_set_tail(&doc, &page, text, upper_ascii) == OC_HISTORY_OK &&
        render(&doc) && strstr(rendered, "ASSISTENT:\nANTWORT 199") != NULL &&
        oc_history_text_bytes(&doc) == strlen(rendered), "items are stored converted");
    oc_history_free(&doc);
}

int main(void)
{
    /* Progress survives a native crash in the redirected output. */
    setvbuf(stdout, NULL, _IONBF, 0);
    test_request_builders();
    test_attempts();
    test_decode();
    printf("history decode: done\n");
    test_regression_single_response();
    test_paged_assembly();
    printf("history paging: done\n");
    test_shifted_offsets();
    printf("history offsets: done\n");
    test_live_signals();
    test_live_merge();
    printf("history live: done\n");
    test_giant_message();
    printf("history giant: done\n");
    test_no_memory();
    test_convert();
    if (failures != 0U) {
        printf("history tests: %u failure(s)\n", failures);
        return 1;
    }
    printf("history tests: OK\n");
    return 0;
}
