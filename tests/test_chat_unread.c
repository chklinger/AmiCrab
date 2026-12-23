#include <stdio.h>
#include <string.h>

#include "openclaw/oc_chat.h"
#include "openclaw/oc_chat_unread.h"
#include "openclaw/oc_session_tree.h"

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

#define CHAT_MAIN "agent:main:main"
#define CHAT_A "agent:main:amiga-a"
#define CHAT_B "agent:main:amiga-b"
#define CHAT_C "agent:main:telegram-c"

/*
 * A model of the worker + window pair over scripted Gateway frames. The
 * worker side mirrors oc_chat_amiga.c observe_reply / run_history_page:
 * a frame is counted the moment it arrives, and a newest-page request
 * records the count when it is sent. The window side mirrors
 * openclaw_app.c unread_event / unread_page_shown.
 */
typedef struct model {
    oc_chat_unread unread;
    /* worker */
    unsigned long unread_seq;
    char tracked_runs[4][32];
    /* window */
    char open_key[OC_CHAT_SESSION_CAPACITY];
    int open_shown;
    int live_view;
    /* the newest-page request in flight */
    char page_key[OC_CHAT_SESSION_CAPACITY];
    unsigned long page_unread_seq;
    unsigned long redraws;
} model;

static void model_init(model *m, const char *open_key)
{
    memset(m, 0, sizeof(*m));
    oc_chat_unread_init(&m->unread);
    strcpy(m->open_key, open_key);
    m->open_shown = 1;
    m->live_view = 1;
}

static int run_tracked(const model *m, const char *run)
{
    unsigned int i;
    for (i = 0U; i < 4U; i++) {
        if (strcmp(m->tracked_runs[i], run) == 0) return 1;
    }
    return 0;
}

/* Worker receive path + window STAGE_UNREAD handling. */
static void model_frame(model *m, const char *frame)
{
    oc_chat_event event;
    oc_chat_unread_view view;
    if (strstr(frame, "\"state\":\"final\"") == NULL) return;
    if (oc_chat_decode_event_any(frame, strlen(frame), &event) != OC_OK ||
        !oc_chat_event_is_reply(&event))
        return;
    m->unread_seq++;
    view.open_key = m->open_key;
    view.open_settled = m->open_shown;
    view.live_view = m->live_view;
    if (oc_chat_unread_note(&m->unread, event.session_key, m->unread_seq,
            run_tracked(m, event.run_id), &view))
        m->redraws++;
}

/* Worker: a newest-page request is written now. */
static void model_request_page(model *m, const char *key)
{
    strcpy(m->page_key, key);
    m->page_unread_seq = m->unread_seq;
}

/* Window: the page arrived and was shown (DONE of NAVIGATE/HISTORY, TAIL). */
static int model_page_shown(model *m)
{
    if (!oc_session_keys_equal(m->page_key, m->open_key)) return 0;
    m->open_shown = 1;
    return oc_chat_unread_shown(&m->unread, m->open_key, m->page_unread_seq);
}

/* Window: a sidebar click (switch_session). Nothing is cleared. */
static void model_switch(model *m, const char *key)
{
    strcpy(m->open_key, key);
    m->open_shown = 0;
}

static const char *final_frame(char *output, const char *run, const char *key, const char *text)
{
    strcpy(output, "{\"type\":\"event\",\"event\":\"chat\",\"seq\":9,\"payload\":{\"runId\":\"");
    strcat(output, run);
    strcat(output, "\",\"sessionKey\":\"");
    strcat(output, key);
    strcat(output, "\",\"seq\":3,\"state\":\"final\"");
    if (text != NULL) {
        strcat(output, ",\"message\":{\"role\":\"assistant\",\"content\":[{\"type\":\"text\",\"text\":\"");
        strcat(output, text);
        strcat(output, "\"}]}");
    }
    strcat(output, "}}");
    return output;
}

static const char *state_frame(char *output, const char *run, const char *key, const char *state)
{
    strcpy(output, "{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"");
    strcat(output, run);
    strcat(output, "\",\"sessionKey\":\"");
    strcat(output, key);
    strcat(output, "\",\"seq\":2,\"state\":\"");
    strcat(output, state);
    strcat(output, "\"");
    if (strcmp(state, "delta") == 0) strcat(output, ",\"deltaText\":\"Teil\"");
    if (strcmp(state, "error") == 0) strcat(output, ",\"errorMessage\":\"kaputt\"");
    strcat(output, "}}");
    return output;
}

static void test_reply_classifier(void)
{
    char frame[768];
    oc_chat_event event;
    CHECK(oc_chat_decode_event_any(final_frame(frame, "r1", CHAT_B, "Hallo"), strlen(frame), &event) == OC_OK);
    CHECK(oc_chat_event_is_reply(&event));
    /* A silent run: the Gateway sends final without message. */
    CHECK(oc_chat_decode_event_any(final_frame(frame, "r1", CHAT_B, NULL), strlen(frame), &event) == OC_OK);
    CHECK(!oc_chat_event_is_reply(&event));
    CHECK(oc_chat_decode_event_any(final_frame(frame, "r1", CHAT_B, ""), strlen(frame), &event) == OC_OK);
    CHECK(!oc_chat_event_is_reply(&event));
    CHECK(oc_chat_decode_event_any(state_frame(frame, "r1", CHAT_B, "delta"), strlen(frame), &event) == OC_OK);
    CHECK(!oc_chat_event_is_reply(&event));
    CHECK(oc_chat_decode_event_any(state_frame(frame, "r1", CHAT_B, "aborted"), strlen(frame), &event) == OC_OK);
    CHECK(!oc_chat_event_is_reply(&event));
    CHECK(oc_chat_decode_event_any(state_frame(frame, "r1", CHAT_B, "error"), strlen(frame), &event) == OC_OK);
    CHECK(!oc_chat_event_is_reply(&event));
    CHECK(!oc_chat_event_is_reply(NULL));
}

static void test_two_chats(void)
{
    model m;
    char frame[768];
    model_init(&m, CHAT_A);
    /* B's reply arrives while A is open: B bold, A not. */
    model_frame(&m, final_frame(frame, "rb", CHAT_B, "Antwort B"));
    CHECK(oc_chat_unread_is(&m.unread, CHAT_B));
    CHECK(!oc_chat_unread_is(&m.unread, CHAT_A));
    CHECK(m.redraws == 1UL);
    /* A's own reply in the open, shown chat: drawn at once, not marked. */
    strcpy(m.tracked_runs[0], "ra");
    model_frame(&m, final_frame(frame, "ra", CHAT_A, "Antwort A"));
    CHECK(!oc_chat_unread_is(&m.unread, CHAT_A));
    /* Another client's reply in A with the live view on: merged, not marked. */
    model_frame(&m, final_frame(frame, "rx", CHAT_A, "fremd"));
    CHECK(!oc_chat_unread_is(&m.unread, CHAT_A));
    /* A second reply in B keeps one marker with the newer seq. */
    model_frame(&m, final_frame(frame, "rb2", CHAT_B, "noch eine"));
    CHECK(m.unread.count == 1U && m.unread.entries[0].seq == m.unread_seq && m.redraws == 1UL);
    /* Opening B: the page requested now holds both replies. */
    model_switch(&m, CHAT_B);
    CHECK(oc_chat_unread_is(&m.unread, CHAT_B));
    model_request_page(&m, CHAT_B);
    CHECK(model_page_shown(&m) == 1);
    CHECK(!oc_chat_unread_is(&m.unread, CHAT_B) && m.unread.count == 0U);
    /* Back in B as the open chat, a reply in A marks A. */
    model_frame(&m, final_frame(frame, "ra2", CHAT_A, "spaet"));
    CHECK(oc_chat_unread_is(&m.unread, CHAT_A) && !oc_chat_unread_is(&m.unread, CHAT_B));
}

static void test_read_race(void)
{
    model m;
    char frame[768];
    model_init(&m, CHAT_A);
    model_frame(&m, final_frame(frame, "rb", CHAT_B, "eins"));
    /* A click alone does not read. */
    model_switch(&m, CHAT_B);
    CHECK(oc_chat_unread_is(&m.unread, CHAT_B));
    /* The load fails: no page is shown, the marker stays. */
    model_request_page(&m, CHAT_B);
    CHECK(oc_chat_unread_is(&m.unread, CHAT_B));
    /* Retried; a second reply arrives after the request was written and
     * before its answer (while navigating, so it is marked again). */
    model_request_page(&m, CHAT_B);
    model_frame(&m, final_frame(frame, "rb2", CHAT_B, "zwei"));
    CHECK(model_page_shown(&m) == 0);
    CHECK(oc_chat_unread_is(&m.unread, CHAT_B));
    /* Now shown and settled; the worker's stale-tail refresh asks again. */
    CHECK(m.open_shown == 1);
    model_request_page(&m, CHAT_B);
    CHECK(model_page_shown(&m) == 1);
    CHECK(!oc_chat_unread_is(&m.unread, CHAT_B));
    /* A late page of another chat (e.g. the previous WATCH key) never
     * clears the open chat's marker. */
    model_init(&m, CHAT_A);
    model_frame(&m, final_frame(frame, "rb", CHAT_B, "eins"));
    model_request_page(&m, CHAT_A);
    model_switch(&m, CHAT_B);
    CHECK(model_page_shown(&m) == 0);
    CHECK(oc_chat_unread_is(&m.unread, CHAT_B) && m.open_shown == 0);
    /* The open chat while still loading is marked even for an own run. */
    model_init(&m, CHAT_A);
    strcpy(m.tracked_runs[0], "rb");
    model_switch(&m, CHAT_B);
    model_frame(&m, final_frame(frame, "rb", CHAT_B, "eigene"));
    CHECK(oc_chat_unread_is(&m.unread, CHAT_B));
    /* Live view off: another client's reply in the shown chat stays marked
     * until a page requested afterwards is shown. */
    model_init(&m, CHAT_A);
    m.live_view = 0;
    model_request_page(&m, CHAT_A);
    model_frame(&m, final_frame(frame, "rx", CHAT_A, "fremd"));
    CHECK(oc_chat_unread_is(&m.unread, CHAT_A));
    CHECK(model_page_shown(&m) == 0);
    model_request_page(&m, CHAT_A);
    CHECK(model_page_shown(&m) == 1);
}

static void test_no_false_marking(void)
{
    model m;
    char frame[768];
    const char *ack;
    const char *changed;
    const char *message;
    const char *agent;
    model_init(&m, CHAT_A);
    ack = "{\"type\":\"res\",\"id\":\"7\",\"ok\":true,\"payload\":{\"runId\":\"rb\",\"status\":\"started\"}}";
    changed = "{\"type\":\"event\",\"event\":\"sessions.changed\",\"payload\":{\"sessionKey\":\""
        CHAT_B "\",\"phase\":\"message\",\"state\":\"final\"}}";
    message = "{\"type\":\"event\",\"event\":\"session.message\",\"payload\":{\"sessionKey\":\""
        CHAT_B "\",\"message\":{\"role\":\"user\",\"content\":\"\\\"state\\\":\\\"final\\\"\"}}}";
    agent = "{\"type\":\"event\",\"event\":\"agent\",\"payload\":{\"runId\":\"rb\",\"sessionKey\":\""
        CHAT_B "\",\"stream\":\"item\",\"seq\":4,\"data\":{\"kind\":\"preamble\",\"itemId\":\"i\","
        "\"progressText\":\"Plan\"}}}";
    model_frame(&m, ack);
    model_frame(&m, changed);
    model_frame(&m, message);
    model_frame(&m, agent);
    model_frame(&m, state_frame(frame, "rb", CHAT_B, "delta"));
    model_frame(&m, state_frame(frame, "rb", CHAT_B, "aborted"));
    model_frame(&m, state_frame(frame, "rb", CHAT_B, "error"));
    model_frame(&m, final_frame(frame, "rb", CHAT_B, NULL));
    model_frame(&m, "{\"type\":\"event\",\"event\":\"tick\",\"payload\":{}}");
    CHECK(m.unread.count == 0U && m.unread_seq == 0UL && m.redraws == 0UL);
    /* Subagent runs are never sidebar rows. */
    model_frame(&m, final_frame(frame, "rs", "agent:main:subagent:x1", "intern"));
    CHECK(m.unread.count == 0U);
    /* The alias of the open main chat counts as open. */
    model_init(&m, CHAT_MAIN);
    model_frame(&m, final_frame(frame, "rm", "main", "hallo"));
    CHECK(m.unread.count == 0U);
    CHECK(oc_chat_unread_note(&m.unread, "", 1UL, 0, NULL) == 0);
    CHECK(oc_chat_unread_note(&m.unread, NULL, 1UL, 0, NULL) == 0);
}

/* Bold rows as rebuild_tree draws them: the row's roster key is marked. */
static unsigned int bold_rows(const oc_session_tree *tree, const oc_chat_session_entry *entries,
    const oc_chat_unread *unread, char titles[][OC_SESSION_TREE_TITLE_CAPACITY])
{
    unsigned int row;
    unsigned int count;
    count = 0U;
    for (row = 0U; row < tree->row_count; row++) {
        if (tree->rows[row].kind != OC_SESSION_ROW_SESSION) continue;
        if (!oc_chat_unread_is(unread, entries[tree->rows[row].entry].key)) continue;
        strcpy(titles[count++], tree->rows[row].title);
    }
    return count;
}

static void add_entry(oc_chat_session_entry *entry, const char *key, const char *label, const char *parent)
{
    memset(entry, 0, sizeof(*entry));
    strcpy(entry->key, key);
    strcpy(entry->label, label);
    if (label[0] != '\0') entry->flags |= OC_CHAT_SESSION_TITLED;
    if (parent != NULL) strcpy(entry->parent, parent);
}

static void test_filter_and_rebuild(void)
{
    static oc_session_tree tree;
    oc_chat_session_entry entries[4];
    oc_chat_unread unread;
    oc_chat_unread_view view;
    char titles[8][OC_SESSION_TREE_TITLE_CAPACITY];
    oc_chat_unread_init(&unread);
    add_entry(&entries[0], CHAT_MAIN, "", NULL);
    add_entry(&entries[1], CHAT_A, "Alpha", NULL);
    add_entry(&entries[2], CHAT_B, "Beta", NULL);
    add_entry(&entries[3], CHAT_C, "Child of Beta", CHAT_B);
    view.open_key = CHAT_A;
    view.open_settled = 1;
    view.live_view = 1;
    CHECK(oc_chat_unread_note(&unread, CHAT_C, 1UL, 0, &view) == 1);
    CHECK(oc_session_tree_build(&tree, entries, 4U, CHAT_A, "") == OC_OK);
    CHECK(bold_rows(&tree, entries, &unread, titles) == 1U && strcmp(titles[0], "Child of Beta") == 0);
    /* The search lists the child flat at another row: still bold. */
    CHECK(oc_session_tree_build(&tree, entries, 4U, CHAT_A, "child") == OC_OK);
    CHECK(bold_rows(&tree, entries, &unread, titles) == 1U && strcmp(titles[0], "Child of Beta") == 0);
    /* Filtered out: no row, but the marker is kept for the next rebuild. */
    CHECK(oc_session_tree_build(&tree, entries, 4U, CHAT_A, "alpha") == OC_OK);
    CHECK(bold_rows(&tree, entries, &unread, titles) == 0U);
    CHECK(oc_session_tree_build(&tree, entries, 4U, CHAT_A, "") == OC_OK);
    CHECK(bold_rows(&tree, entries, &unread, titles) == 1U);
    /* A roster where the key moved to another position still matches. */
    {
        oc_chat_session_entry moved[4];
        moved[0] = entries[0];
        moved[1] = entries[3];
        moved[2] = entries[2];
        moved[3] = entries[1];
        CHECK(oc_session_tree_build(&tree, moved, 4U, CHAT_A, "") == OC_OK);
        CHECK(bold_rows(&tree, moved, &unread, titles) == 1U && strcmp(titles[0], "Child of Beta") == 0);
    }
    /* Main by alias. */
    CHECK(oc_chat_unread_note(&unread, "main", 2UL, 0, &view) == 1);
    CHECK(oc_chat_unread_is(&unread, CHAT_MAIN));
    CHECK(oc_chat_unread_shown(&unread, CHAT_MAIN, 2UL) == 1);
    CHECK(!oc_chat_unread_is(&unread, "main"));
}

/* C89 has no snprintf; the values here are short and bounded. */
static void format_key(char *output, unsigned long value)
{
    char digits[24];
    unsigned int length;
    length = 0U;
    do {
        digits[length++] = (char)('0' + (int)(value % 10UL));
        value /= 10UL;
    } while (value != 0UL && length < sizeof(digits));
    strcpy(output, "agent:main:chat-");
    output += strlen(output);
    while (length != 0U) *output++ = digits[--length];
    *output = '\0';
}

static void test_bounds_and_reset(void)
{
    oc_chat_unread unread;
    char key[64];
    unsigned int i;
    oc_chat_unread_init(&unread);
    for (i = 0U; i <= OC_CHAT_UNREAD_CAPACITY; i++) {
        format_key(key, (unsigned long)i);
        CHECK(oc_chat_unread_note(&unread, key, (unsigned long)(i + 1U), 0, NULL) == 1);
    }
    CHECK(unread.count == OC_CHAT_UNREAD_CAPACITY && unread.evicted == 1UL);
    /* The oldest (lowest seq) gave way. */
    CHECK(!oc_chat_unread_is(&unread, "agent:main:chat-0"));
    CHECK(oc_chat_unread_is(&unread, "agent:main:chat-1"));
    format_key(key, (unsigned long)OC_CHAT_UNREAD_CAPACITY);
    CHECK(oc_chat_unread_is(&unread, key));
    /* Clearing one keeps the order of the rest. */
    CHECK(oc_chat_unread_shown(&unread, "agent:main:chat-5", 100UL) == 1);
    CHECK(unread.count == OC_CHAT_UNREAD_CAPACITY - 1U && oc_chat_unread_is(&unread, "agent:main:chat-6"));
    CHECK(oc_chat_unread_shown(&unread, "agent:main:chat-5", 100UL) == 0);
    /* Too long keys are not stored. */
    {
        char longkey[OC_CHAT_UNREAD_KEY_CAPACITY + 8];
        memset(longkey, 'k', sizeof(longkey));
        longkey[sizeof(longkey) - 1U] = '\0';
        CHECK(oc_chat_unread_note(&unread, longkey, 200UL, 0, NULL) == 0);
    }
    oc_chat_unread_reset(&unread);
    CHECK(unread.count == 0U && !oc_chat_unread_is(&unread, "agent:main:chat-6"));
    CHECK(unread.marked == (unsigned long)OC_CHAT_UNREAD_CAPACITY + 1UL && unread.cleared == 1UL);
}

int main(void)
{
    test_reply_classifier();
    test_two_chats();
    test_read_race();
    test_no_false_marking();
    test_filter_and_rebuild();
    test_bounds_and_reset();
    if (failures != 0U) {
        printf("test_chat_unread: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_chat_unread: %u checks passed\n", checks);
    return 0;
}
