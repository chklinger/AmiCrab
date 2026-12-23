#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_chat_transcript.h"
#include "openclaw/oc_text.h"

/*
 * Characterization of what the chat window's transcript shows, as
 * history_marker, pending_block, show_transcript_as, local_append,
 * local_truncate, local_set, append_transcript, draw_live_response,
 * clear_live_response, reset_history, show_history, show_older and
 * show_tail in src/openclaw_app.c built it inline up to 0.9.18: the
 * header marker per paging state, local entries and their growth, the
 * entry format and its rollback when memory is short, the live entry, the
 * open chat's unsent messages, and the order of the parts.
 */

/* Allocation failures are injected by compiling the module with counting
 * allocators (only the module's own calls; oc_history.c is linked as is). */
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
#include "../src/oc_chat_transcript.c"
#undef malloc
#undef realloc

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

static void fail_from(long count)
{
    fail_after = count;
    allocations = 0L;
}

static char expected[8192];

/* "<text of id>" + suffix. */
static const char *text_plus(unsigned long id, const char *suffix)
{
    strcpy(expected, oc_text(id));
    strcat(expected, suffix);
    return expected;
}

/* A page whose text holds one "<label>:\n<body>\n\n" entry per seq. */
static char page_text[4096];
static oc_chat_history_page page;

static void make_page(unsigned long oldest, unsigned long newest, int has_more, const char *body)
{
    unsigned long seq;
    size_t used;
    memset(&page, 0, sizeof(page));
    used = 0U;
    page_text[0] = '\0';
    for (seq = oldest; seq <= newest; seq++) {
        char entry[256];
        char digits[12];
        unsigned int used_digits;
        unsigned long value;
        value = seq;
        used_digits = 0U;
        do {
            digits[used_digits++] = (char)('0' + (int)(value % 10UL));
            value /= 10UL;
        } while (value != 0UL);
        strcpy(entry, "Du:\n");
        strcat(entry, body);
        strcat(entry, " ");
        while (used_digits != 0U) {
            size_t end;
            end = strlen(entry);
            entry[end] = digits[--used_digits];
            entry[end + 1U] = '\0';
        }
        strcat(entry, "\n\n");
        page.entries[page.count].seq = seq;
        page.entries[page.count].offset = used;
        page.entries[page.count].length = strlen(entry);
        strcpy(page_text + used, entry);
        used += strlen(entry);
        page.count++;
    }
    page.messages = page.count;
    page.has_more = has_more;
    page.next_offset = has_more ? newest - oldest + 1UL : 0UL;
    page.oldest_seq = oldest;
    page.newest_seq = newest;
}

static void test_init(void)
{
    oc_chat_transcript ct;
    oc_ct_init(&ct);
    CHECK(strcmp(ct.no_messages, text_plus(MSG_NO_MESSAGES, "\n\n")) == 0);
    CHECK(strcmp(oc_ct_local(&ct), "") == 0);
    CHECK(oc_ct_local_length(&ct) == 0U);
    CHECK(oc_ct_marker_id(&ct) == 0UL);
    CHECK(strcmp(oc_ct_marker(&ct), "") == 0);
    CHECK(!ct.live_visible && !ct.older_loading && !ct.older_failed && !ct.history_blocked);
    /* Truncating storage that was never allocated changes nothing. */
    oc_ct_local_truncate(&ct, 0U);
    CHECK(ct.local == NULL);
    oc_ct_free(&ct);
    oc_ct_free(&ct);
    CHECK(ct.local == NULL && ct.local_length == 0U);
}

static void test_local(void)
{
    oc_chat_transcript ct;
    static char big[6001];
    oc_ct_init(&ct);
    CHECK(oc_ct_local_append(&ct, "abc", 3U));
    CHECK(ct.local_capacity == 1024U);
    CHECK(strcmp(oc_ct_local(&ct), "abc") == 0);
    memset(big, 'x', 6000U);
    big[6000] = '\0';
    CHECK(oc_ct_local_append(&ct, big, 2000U));
    CHECK(ct.local_capacity == 2048U && oc_ct_local_length(&ct) == 2003U);
    CHECK(oc_ct_local_append(&ct, big, 3000U));
    CHECK(ct.local_capacity == 8192U && oc_ct_local_length(&ct) == 5003U);
    /* Beyond the end: ignored. */
    oc_ct_local_truncate(&ct, 6000U);
    CHECK(oc_ct_local_length(&ct) == 5003U);
    oc_ct_local_truncate(&ct, 2U);
    CHECK(strcmp(oc_ct_local(&ct), "ab") == 0);
    oc_ct_local_set(&ct, "neu");
    CHECK(strcmp(oc_ct_local(&ct), "neu") == 0);
    /* The capacity is kept, nothing shrinks. */
    CHECK(ct.local_capacity == 8192U);
    /* Text that fits needs no allocation, even when none is possible. */
    fail_from(0L);
    CHECK(oc_ct_local_append(&ct, big, 3000U));
    CHECK(oc_ct_local_length(&ct) == 3003U);
    /* Growing beyond it fails: nothing appended, the text stays. */
    /* Exactly up to the capacity, the terminator included. */
    CHECK(!oc_ct_local_append(&ct, big, 5189U));
    CHECK(oc_ct_local_append(&ct, big, 5188U));
    CHECK(oc_ct_local_length(&ct) == 8191U && ct.local_capacity == 8192U);
    oc_ct_local_set(&ct, "neu");
    fail_from(-1L);
    oc_ct_free(&ct);
    oc_ct_init(&ct);
    fail_from(0L);
    CHECK(!oc_ct_local_append(&ct, "a", 1U));
    CHECK(ct.local == NULL && strcmp(oc_ct_local(&ct), "") == 0);
    /* local_set under memory pressure leaves the entries empty. */
    oc_ct_local_set(&ct, "x");
    CHECK(oc_ct_local_length(&ct) == 0U);
    fail_from(-1L);
    oc_ct_free(&ct);
}

static void test_entries(void)
{
    oc_chat_transcript ct;
    size_t start;
    static char filler[1001];
    static char text[101];
    oc_ct_init(&ct);
    CHECK(oc_ct_append_entry(&ct, "OpenClaw", "Hallo", &start));
    CHECK(start == 0U);
    CHECK(strcmp(oc_ct_local(&ct), "OpenClaw:\nHallo\n\n") == 0);
    CHECK(oc_ct_append_entry(&ct, "Du", "", &start));
    CHECK(start == 17U);
    CHECK(strcmp(oc_ct_local(&ct), "OpenClaw:\nHallo\n\nDu:\n\n\n") == 0);
    CHECK(oc_ct_append_entry(&ct, "X", "y", NULL));
    /* No memory in the middle of an entry: nothing of it remains. */
    memset(filler, 'f', 1000U);
    filler[1000] = '\0';
    memset(text, 't', 100U);
    text[100] = '\0';
    oc_ct_local_set(&ct, filler);
    CHECK(ct.local_capacity == 1024U);
    fail_from(0L);
    CHECK(!oc_ct_append_entry(&ct, "S", text, &start));
    fail_from(-1L);
    CHECK(start == 1000U);
    CHECK(oc_ct_local_length(&ct) == 1000U && strcmp(oc_ct_local(&ct), filler) == 0);
    oc_ct_free(&ct);
}

static void test_live(void)
{
    oc_chat_transcript ct;
    static char filler[1021];
    oc_ct_init(&ct);
    oc_ct_local_set(&ct, "A:\nx\n\n");
    /* Removing while nothing is shown changes nothing. */
    oc_ct_live_remove(&ct);
    CHECK(strcmp(oc_ct_local(&ct), "A:\nx\n\n") == 0);
    CHECK(oc_ct_live_add(&ct, "Hel"));
    CHECK(ct.live_visible && ct.live_prefix_length == 6U);
    strcpy(expected, "A:\nx\n\n");
    strcat(expected, oc_text(MSG_SPEAKER_ASSISTANT_LIVE));
    strcat(expected, ":\nHel\n");
    CHECK(strcmp(oc_ct_local(&ct), expected) == 0);
    /* The next draw replaces the entry; a closed last line gets no extra
     * line end, so completed lines only append. */
    oc_ct_live_remove(&ct);
    CHECK(!ct.live_visible && strcmp(oc_ct_local(&ct), "A:\nx\n\n") == 0);
    CHECK(oc_ct_live_add(&ct, "Hello\n"));
    strcpy(expected, "A:\nx\n\n");
    strcat(expected, oc_text(MSG_SPEAKER_ASSISTANT_LIVE));
    strcat(expected, ":\nHello\n");
    CHECK(strcmp(oc_ct_local(&ct), expected) == 0);
    oc_ct_live_remove(&ct);
    /* An empty reply still ends its line. */
    CHECK(oc_ct_live_add(&ct, ""));
    strcpy(expected, "A:\nx\n\n");
    strcat(expected, oc_text(MSG_SPEAKER_ASSISTANT_LIVE));
    strcat(expected, ":\n\n");
    CHECK(strcmp(oc_ct_local(&ct), expected) == 0);
    /* Forgetting leaves the text (it is about to be replaced). */
    oc_ct_live_forget(&ct);
    CHECK(!ct.live_visible && strcmp(oc_ct_local(&ct), expected) == 0);
    /* No memory: nothing of the entry, but it counts as shown at its start. */
    memset(filler, 'f', 1020U);
    filler[1020] = '\0';
    oc_ct_local_set(&ct, filler);
    fail_from(0L);
    CHECK(!oc_ct_live_add(&ct, "longer than the rest"));
    fail_from(-1L);
    CHECK(ct.live_visible && ct.live_prefix_length == 1020U);
    CHECK(oc_ct_local_length(&ct) == 1020U);
    oc_ct_live_remove(&ct);
    CHECK(oc_ct_local_length(&ct) == 1020U && !ct.live_visible);
    oc_ct_free(&ct);
}

static void test_marker(void)
{
    oc_chat_transcript ct;
    oc_ct_init(&ct);
    ct.history.pages = 1U;
    ct.history.has_more = 0;
    CHECK(oc_ct_marker_id(&ct) == MSG_HISTORY_BEGIN);
    CHECK(strcmp(oc_ct_marker(&ct), text_plus(MSG_HISTORY_BEGIN, "\n\n")) == 0);
    ct.history.has_more = 1;
    CHECK(oc_ct_marker_id(&ct) == MSG_HISTORY_MORE);
    ct.older_failed = 1;
    CHECK(oc_ct_marker_id(&ct) == MSG_HISTORY_FAILED);
    /* Loading wins over an earlier failure. */
    ct.older_loading = 1;
    CHECK(oc_ct_marker_id(&ct) == MSG_HISTORY_LOADING);
    CHECK(strcmp(oc_ct_marker(&ct), text_plus(MSG_HISTORY_LOADING, "\n\n")) == 0);
    /* The beginning wins over paging state. */
    ct.history.has_more = 0;
    CHECK(oc_ct_marker_id(&ct) == MSG_HISTORY_BEGIN);
    /* Out of memory wins over everything. */
    ct.history_blocked = 1;
    CHECK(oc_ct_marker_id(&ct) == MSG_HISTORY_NO_MEMORY);
    ct.history.has_more = 1;
    CHECK(oc_ct_marker_id(&ct) == MSG_HISTORY_NO_MEMORY);
    /* Before any page: no marker whatever the flags say. */
    ct.history.pages = 0U;
    CHECK(oc_ct_marker_id(&ct) == 0UL && strcmp(oc_ct_marker(&ct), "") == 0);
    ct.history.pages = 0U;
    oc_ct_free(&ct);
}

static void test_history(void)
{
    oc_chat_transcript ct;
    size_t count;
    size_t bytes;
    oc_history_result result;
    oc_ct_init(&ct);
    make_page(5UL, 6UL, 1, "Frage \xC3\xA4");
    result = oc_ct_set_tail(&ct, &page, page_text);
    CHECK(result == OC_HISTORY_OK);
    CHECK(ct.history.count == 2U && ct.history.pages == 1U && ct.history.has_more);
    /* UTF-8 became the Amiga charset. */
    CHECK(strstr(ct.history.items[0].text, "Frage \xE4 5") != NULL);
    /* A connecting newest page keeps the paging state. */
    ct.older_failed = 1;
    ct.history_blocked = 1;
    ct.paged_written = 1;
    count = ct.history.count;
    bytes = oc_history_text_bytes(&ct.history);
    make_page(5UL, 6UL, 1, "Frage \xC3\xA4");
    result = oc_ct_set_tail(&ct, &page, page_text);
    CHECK(result == OC_HISTORY_OK);
    CHECK(ct.older_failed && ct.history_blocked && ct.paged_written);
    CHECK(oc_ct_tail_unchanged(&ct, result, count, bytes));
    /* A live entry, a reset, or a changed size: something changed. */
    ct.live_visible = 1;
    CHECK(!oc_ct_tail_unchanged(&ct, result, count, bytes));
    ct.live_visible = 0;
    CHECK(!oc_ct_tail_unchanged(&ct, OC_HISTORY_RESET, count, bytes));
    CHECK(!oc_ct_tail_unchanged(&ct, result, count - 1U, bytes));
    CHECK(!oc_ct_tail_unchanged(&ct, result, count, bytes + 1U));
    /* A page that does not connect starts over. */
    make_page(20UL, 21UL, 1, "Neu");
    result = oc_ct_set_tail(&ct, &page, page_text);
    CHECK(result == OC_HISTORY_RESET);
    CHECK(!ct.older_failed && !ct.history_blocked && !ct.paged_written);
    /* Older pages go above; the whole conversation completes PAGED=. */
    CHECK(!oc_ct_paged_complete(&ct));
    make_page(18UL, 19UL, 0, "Alt");
    CHECK(oc_ct_prepend(&ct, &page, page_text));
    CHECK(ct.history.pages == 2U && !ct.history.has_more);
    CHECK(oc_ct_paged_complete(&ct));
    ct.paged_written = 1;
    CHECK(!oc_ct_paged_complete(&ct));
    /* A page that cannot be stored stops paging. */
    page.count = 1U;
    CHECK(!oc_ct_prepend(&ct, &page, NULL));
    CHECK(ct.history_blocked);
    /* An invalid tail changes no flag. */
    ct.older_failed = 1;
    CHECK(oc_ct_set_tail(&ct, &page, NULL) == OC_HISTORY_INVALID);
    CHECK(ct.older_failed && ct.history_blocked);
    /* Settling: a chat with messages has no local entries any more. */
    oc_ct_local_set(&ct, "Lade...\n");
    ct.live_visible = 1;
    oc_ct_settle_local(&ct);
    CHECK(!ct.live_visible && strcmp(oc_ct_local(&ct), "") == 0);
    /* Reset forgets the conversation and its paging state. */
    ct.older_loading = 1;
    oc_ct_reset_history(&ct);
    CHECK(ct.history.pages == 0U && ct.history.count == 0U);
    CHECK(!ct.older_loading && !ct.older_failed && !ct.history_blocked && !ct.paged_written);
    /* An empty chat without older messages says so. */
    make_page(0UL, 0UL, 0, "");
    page.count = 0U;
    page.oldest_seq = 0UL;
    page.newest_seq = 0UL;
    CHECK(oc_ct_set_tail(&ct, &page, "") == OC_HISTORY_OK);
    oc_ct_settle_local(&ct);
    CHECK(strcmp(oc_ct_local(&ct), ct.no_messages) == 0);
    /* ... but not while older messages exist. */
    ct.history.has_more = 1;
    oc_ct_settle_local(&ct);
    CHECK(strcmp(oc_ct_local(&ct), "") == 0);
    oc_ct_free(&ct);
}

static void send_unsent(oc_chat_outbox *outbox, unsigned int slot)
{
    CHECK(oc_chat_outbox_begin_send(outbox, slot, "run", 1UL));
    (void)oc_chat_outbox_send_result(outbox, slot, OC_CHAT_SEND_RESULT_UNSENT, "", 1UL);
}

static void test_pending(void)
{
    oc_chat_outbox outbox;
    unsigned int slot;
    unsigned int held;
    char *block;
    oc_chat_outbox_init(&outbox);
    CHECK(oc_ct_pending_block(&outbox, "main") == NULL);
    CHECK(oc_chat_outbox_enqueue(&outbox, "main", "eins", 1UL, &held) == OC_CHAT_OUTBOX_OK);
    CHECK(oc_chat_outbox_enqueue(&outbox, "other", "fremd", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    CHECK(oc_chat_outbox_enqueue(&outbox, "main", "zwei \xC3\xA4", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    CHECK(oc_chat_outbox_enqueue(&outbox, "main", "kaputt \xFF", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    block = oc_ct_pending_block(&outbox, "main");
    CHECK(block != NULL);
    strcpy(expected, oc_text(MSG_SPEAKER_USER_QUEUED));
    strcat(expected, ":\neins\n\n");
    strcat(expected, oc_text(MSG_SPEAKER_USER_QUEUED));
    strcat(expected, ":\nzwei \xE4\n\n");
    strcat(expected, oc_text(MSG_SPEAKER_USER_QUEUED));
    /* An invalid byte becomes "?" (Latin-1 never outgrows UTF-8, so the
     * whole-text "?" fallback cannot trigger). */
    strcat(expected, ":\nkaputt ?\n\n");
    CHECK(block != NULL && strcmp(block, expected) == 0);
    free(block);
    /* A written message is no longer pending; a never written one that
     * failed three times is HELD and shown first (FIFO). */
    send_unsent(&outbox, held);
    send_unsent(&outbox, held);
    send_unsent(&outbox, held);
    CHECK(outbox.entries[held].state == OC_CHAT_OUTBOX_HELD);
    block = oc_ct_pending_block(&outbox, "main");
    strcpy(expected, oc_text(MSG_SPEAKER_USER_HELD));
    strcat(expected, ":\neins\n\n");
    CHECK(block != NULL && strncmp(block, expected, strlen(expected)) == 0);
    free(block);
    CHECK(oc_chat_outbox_retry_held(&outbox, "main") == 1U);
    CHECK(oc_chat_outbox_begin_send(&outbox, held, "run", 2UL));
    block = oc_ct_pending_block(&outbox, "main");
    strcpy(expected, oc_text(MSG_SPEAKER_USER_QUEUED));
    strcat(expected, ":\nzwei \xE4\n\n");
    CHECK(block != NULL && strncmp(block, expected, strlen(expected)) == 0);
    free(block);
    /* No memory only hides them. */
    fail_from(0L);
    CHECK(oc_ct_pending_block(&outbox, "main") == NULL);
    fail_from(-1L);
    /* Another chat sees only its own. */
    block = oc_ct_pending_block(&outbox, "other");
    strcpy(expected, oc_text(MSG_SPEAKER_USER_QUEUED));
    strcat(expected, ":\nfremd\n\n");
    CHECK(block != NULL && strcmp(block, expected) == 0);
    free(block);
}

static void test_contents(void)
{
    oc_chat_transcript ct;
    oc_chat_outbox outbox;
    unsigned int slot;
    char *text;
    oc_ct_init(&ct);
    oc_chat_outbox_init(&outbox);
    /* Before any page: just the local entries. */
    oc_ct_local_set(&ct, "OpenClaw\n");
    text = oc_ct_contents(&ct, &outbox, "main");
    CHECK(text != NULL && strcmp(text, "OpenClaw\n") == 0);
    free(text);
    make_page(1UL, 1UL, 0, "Hallo");
    CHECK(oc_ct_set_tail(&ct, &page, page_text) == OC_HISTORY_OK);
    oc_ct_settle_local(&ct);
    CHECK(oc_ct_append_entry(&ct, "OpenClaw", "Hinweis", NULL));
    CHECK(oc_chat_outbox_enqueue(&outbox, "main", "spaeter", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    text = oc_ct_contents(&ct, &outbox, "main");
    strcpy(expected, oc_text(MSG_HISTORY_BEGIN));
    strcat(expected, "\n\nDu:\nHallo 1\n\nOpenClaw:\nHinweis\n\n");
    strcat(expected, oc_text(MSG_SPEAKER_USER_QUEUED));
    strcat(expected, ":\nspaeter\n\n");
    CHECK(text != NULL && strcmp(text, expected) == 0);
    free(text);
    /* Another chat's pending message never shows here. */
    text = oc_ct_contents(&ct, &outbox, "other");
    strcpy(expected, oc_text(MSG_HISTORY_BEGIN));
    strcat(expected, "\n\nDu:\nHallo 1\n\nOpenClaw:\nHinweis\n\n");
    CHECK(text != NULL && strcmp(text, expected) == 0);
    free(text);
    /* No memory for the text (with or without the pending block). */
    fail_from(0L);
    CHECK(oc_ct_contents(&ct, &outbox, "main") == NULL);
    fail_from(1L);
    CHECK(oc_ct_contents(&ct, &outbox, "main") == NULL);
    fail_from(-1L);
    oc_ct_free(&ct);
}

/*
 * Paging state as maybe_load_older, job_action (SHOW_OLDER, OLDER_FAILED),
 * track_view and start_job/start_session changed it inline in
 * src/openclaw_app.c up to 0.9.18.
 */
static void test_older_paging(void)
{
    oc_chat_transcript ct;
    oc_ct_init(&ct);
    CHECK(!oc_ct_older_possible(&ct) && oc_ct_known_newest(&ct) == 0UL);
    ct.history.newest_seq = 9UL;
    /* No page yet: the newest seq is unknown even if set. */
    CHECK(oc_ct_known_newest(&ct) == 0UL);
    ct.history.pages = 1U;
    CHECK(oc_ct_known_newest(&ct) == 9UL);
    ct.history.has_more = 0;
    CHECK(!oc_ct_older_possible(&ct));
    ct.history.has_more = 1;
    ct.history.next_offset = 40UL;
    CHECK(oc_ct_older_possible(&ct));
    /* One request at a time, from the next offset. */
    CHECK(oc_ct_older_begin(&ct) == 40UL && ct.older_loading);
    CHECK(!oc_ct_older_possible(&ct) && oc_ct_marker_id(&ct) == MSG_HISTORY_LOADING);
    oc_ct_older_end(&ct, 1);
    CHECK(!ct.older_loading && !ct.older_failed && oc_ct_older_possible(&ct));
    /* A failed or unposted request stops paging ... */
    (void)oc_ct_older_begin(&ct);
    oc_ct_older_end(&ct, 0);
    CHECK(!ct.older_loading && ct.older_failed && !oc_ct_older_possible(&ct));
    CHECK(oc_ct_marker_id(&ct) == MSG_HISTORY_FAILED);
    /* ... until the reader leaves the top (staying there does not). */
    oc_ct_reader_moved(&ct, 0UL);
    CHECK(ct.older_failed);
    oc_ct_reader_moved(&ct, 3UL);
    CHECK(!ct.older_failed && oc_ct_older_possible(&ct));
    /* Memory ran out: never again for this history. */
    ct.history_blocked = 1;
    CHECK(!oc_ct_older_possible(&ct));
    oc_ct_reader_moved(&ct, 3UL);
    CHECK(!oc_ct_older_possible(&ct));
    /* A reset (another chat) forgets the paging state. */
    oc_ct_reset_history(&ct);
    CHECK(!oc_ct_older_possible(&ct) && !ct.older_failed && !ct.history_blocked);
    CHECK(oc_ct_known_newest(&ct) == 0UL);
    oc_ct_free(&ct);
}

int main(void)
{
    test_init();
    test_local();
    test_entries();
    test_live();
    test_marker();
    test_history();
    test_pending();
    test_contents();
    test_older_paging();
    if (failures != 0U) {
        printf("test_chat_transcript: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_chat_transcript: all %u checks passed\n", checks);
    return 0;
}
