#include <stdio.h>
#include <string.h>

#include "openclaw/oc_sidebar.h"
#include "openclaw/oc_sidebar_actions.h"
#include "openclaw/oc_text_ids.h"

/*
 * Characterization of what the session sidebar's actions decided inline in
 * src/openclaw_app.c up to 0.9.18 (switch_session, tree_released,
 * load_more_sessions, load_view, show_view, sidebar_ready, start_create,
 * start_patch, remove_pressed, restore_chat, archive_done,
 * open_context_menu, rename_current, search_changed), now the rules in
 * oc_sidebar_actions.c, plus their edge cases.
 */

static unsigned int failures;
static unsigned int checks;
static oc_session_roster roster;
static oc_chat_outbox outbox;

#define CHECK(condition) check((condition) != 0, #condition, __LINE__)

static void check(int ok, const char *text, int line)
{
    checks++;
    if (ok) return;
    failures++;
    printf("FAIL line %d: %s\n", line, text);
}

static void test_gate_and_switch(void)
{
    CHECK(oc_sa_mutation_gate(0, 0, 0) == OC_SA_GO);
    /* No identity wins and stays quiet, even while busy. */
    CHECK(oc_sa_mutation_gate(1, 1, 1) == OC_SA_QUIET);
    CHECK(oc_sa_mutation_gate(0, 1, 0) == OC_SA_WAIT);
    CHECK(oc_sa_mutation_gate(0, 0, 1) == OC_SA_WAIT);

    /* The open chat first: even without identity or while busy. */
    CHECK(oc_sa_plan_switch("agent:main:a", "agent:main:a", 1, 1) == OC_SA_SWITCH_SAME);
    /* Keys compare as the tree does ("main" is the agent's main chat). */
    CHECK(oc_sa_plan_switch("main", "agent:main:main", 0, 0) ==
        (oc_session_keys_equal("main", "agent:main:main") ? OC_SA_SWITCH_SAME : OC_SA_SWITCH_OPEN));
    CHECK(oc_sa_plan_switch("agent:main:b", "agent:main:a", 1, 1) == OC_SA_SWITCH_RESELECT);
    CHECK(oc_sa_plan_switch("agent:main:b", "agent:main:a", 0, 1) == OC_SA_SWITCH_LATER);
    CHECK(oc_sa_plan_switch("agent:main:b", "agent:main:a", 0, 0) == OC_SA_SWITCH_OPEN);
    CHECK(oc_sa_plan_switch("agent:main:b", "", 0, 0) == OC_SA_SWITCH_OPEN);
    /* The restore notice survives only a switch to the main chat. */
    CHECK(oc_sa_switch_keeps_notice("main"));
    CHECK(oc_sa_switch_keeps_notice("agent:main:main"));
    CHECK(!oc_sa_switch_keeps_notice("agent:main:amiga-1"));
}

static oc_sa_click click_of(int disclosure, int selected, unsigned long data, int known, int session,
    int built)
{
    oc_sa_click click;
    click.disclosure = disclosure;
    click.selected = selected;
    click.data = data;
    click.row_known = known;
    click.session_row = session;
    click.built_view = built;
    return click;
}

static void test_click(void)
{
    oc_sa_click click;
    click = click_of(0, 1, 3UL, 1, 1, OC_SIDEBAR_ACTIVE);
    CHECK(oc_sa_plan_click(&click) == OC_SA_CLICK_OPEN);
    /* A disclosure toggle, or a release that selected nothing. */
    click = click_of(1, 1, 3UL, 1, 1, OC_SIDEBAR_ACTIVE);
    CHECK(oc_sa_plan_click(&click) == OC_SA_CLICK_NONE);
    click = click_of(0, 0, 3UL, 1, 1, OC_SIDEBAR_ACTIVE);
    CHECK(oc_sa_plan_click(&click) == OC_SA_CLICK_NONE);
    click = click_of(0, 1, 0UL, 1, 1, OC_SIDEBAR_ACTIVE);
    CHECK(oc_sa_plan_click(&click) == OC_SA_CLICK_NONE);
    /* "Weitere laden" in either view. */
    click = click_of(0, 1, OC_SIDEBAR_MORE_ROW, 0, 0, OC_SIDEBAR_ACTIVE);
    CHECK(oc_sa_plan_click(&click) == OC_SA_CLICK_MORE);
    click = click_of(0, 1, OC_SIDEBAR_MORE_ROW, 0, 0, OC_SIDEBAR_ARCHIVE);
    CHECK(oc_sa_plan_click(&click) == OC_SA_CLICK_MORE);
    /* The archive's empty row and unknown rows do nothing. */
    click = click_of(0, 1, OC_SIDEBAR_EMPTY_ROW, 0, 0, OC_SIDEBAR_ARCHIVE);
    CHECK(oc_sa_plan_click(&click) == OC_SA_CLICK_NONE);
    click = click_of(0, 1, 9UL, 0, 1, OC_SIDEBAR_ACTIVE);
    CHECK(oc_sa_plan_click(&click) == OC_SA_CLICK_NONE);
    /* The archive is read-only: a click only marks the row. */
    click = click_of(0, 1, 3UL, 1, 1, OC_SIDEBAR_ARCHIVE);
    CHECK(oc_sa_plan_click(&click) == OC_SA_CLICK_NONE);
    click = click_of(0, 1, 3UL, 1, 0, OC_SIDEBAR_ARCHIVE);
    CHECK(oc_sa_plan_click(&click) == OC_SA_CLICK_NONE);
    /* A header of the active tree: the open chat is selected again. */
    click = click_of(0, 1, 2UL, 1, 0, OC_SIDEBAR_ACTIVE);
    CHECK(oc_sa_plan_click(&click) == OC_SA_CLICK_RESELECT);
}

static void test_more_and_views(void)
{
    oc_sa_view_plan plan;
    oc_session_roster_reset(&roster);
    CHECK(!oc_sa_can_load_more(NULL, 0, 0));
    CHECK(!oc_sa_can_load_more(&roster, 0, 0));
    roster.more = 1;
    roster.next = 64UL;
    CHECK(oc_sa_can_load_more(&roster, 0, 0));
    CHECK(!oc_sa_can_load_more(&roster, 1, 0));
    CHECK(!oc_sa_can_load_more(&roster, 0, 1));
    roster.count = OC_SESSION_TREE_MAX_SESSIONS;
    CHECK(!oc_sa_can_load_more(&roster, 0, 0));
    oc_session_roster_reset(&roster);
    CHECK(oc_sa_loading_text(OC_SIDEBAR_ARCHIVE) == MSG_LOADING_ARCHIVE);
    CHECK(oc_sa_loading_text(OC_SIDEBAR_ACTIVE) == MSG_LOADING_SESSIONS);

    CHECK(oc_sa_other_view(OC_SIDEBAR_ACTIVE) == OC_SIDEBAR_ARCHIVE);
    CHECK(oc_sa_other_view(OC_SIDEBAR_ARCHIVE) == OC_SIDEBAR_ACTIVE);
    /* The button names the other view. */
    oc_sa_plan_view(OC_SIDEBAR_ARCHIVE, 1, &plan);
    CHECK(plan.label == MSG_VIEW_ACTIVE && plan.load && plan.deferred_text == MSG_ARCHIVE_AFTER_REQUEST);
    CHECK(strcmp(plan.log, "archive") == 0);
    oc_sa_plan_view(OC_SIDEBAR_ARCHIVE, 0, &plan);
    CHECK(!plan.load && plan.status_text == MSG_ARCHIVE_READONLY);
    oc_sa_plan_view(OC_SIDEBAR_ACTIVE, 1, &plan);
    CHECK(plan.label == MSG_VIEW_ARCHIVE && plan.load && plan.deferred_text == MSG_LIST_AFTER_REQUEST);
    CHECK(strcmp(plan.log, "active") == 0);
    /* A fresh active list: set_ready_status. */
    oc_sa_plan_view(OC_SIDEBAR_ACTIVE, 0, &plan);
    CHECK(!plan.load && plan.status_text == 0UL);
}

static oc_chat_session_entry *add_row(const char *key, const char *session_id, unsigned int flags)
{
    oc_chat_session_entry *entry;
    entry = &roster.entries[roster.count++];
    memset(entry, 0, sizeof(*entry));
    strcpy(entry->key, key);
    strcpy(entry->label, key);
    if (session_id != NULL) strcpy(entry->session_id, session_id);
    entry->flags = flags;
    return entry;
}

static void test_archive(void)
{
    oc_session_archive_target target;
    oc_sa_patch_texts texts;
    unsigned int slot;
    /* "-" only on the active list as built, after the gate, on a session. */
    CHECK(oc_sa_plan_remove(OC_SIDEBAR_ARCHIVE, OC_SIDEBAR_ARCHIVE, OC_SA_GO, 1) ==
        OC_SA_REMOVE_NOT_HERE);
    CHECK(oc_sa_plan_remove(OC_SIDEBAR_ACTIVE, OC_SIDEBAR_ARCHIVE, OC_SA_GO, 1) ==
        OC_SA_REMOVE_NOT_HERE);
    /* Not here wins over the gate: no "wait" text on the archive. */
    CHECK(oc_sa_plan_remove(OC_SIDEBAR_ARCHIVE, OC_SIDEBAR_ACTIVE, OC_SA_WAIT, 1) ==
        OC_SA_REMOVE_NOT_HERE);
    CHECK(oc_sa_plan_remove(OC_SIDEBAR_ACTIVE, OC_SIDEBAR_ACTIVE, OC_SA_WAIT, 1) == OC_SA_REMOVE_GATE);
    CHECK(oc_sa_plan_remove(OC_SIDEBAR_ACTIVE, OC_SIDEBAR_ACTIVE, OC_SA_QUIET, 0) == OC_SA_REMOVE_GATE);
    CHECK(oc_sa_plan_remove(OC_SIDEBAR_ACTIVE, OC_SIDEBAR_ACTIVE, OC_SA_GO, 0) == OC_SA_REMOVE_NO_CHAT);
    CHECK(oc_sa_plan_remove(OC_SIDEBAR_ACTIVE, OC_SIDEBAR_ACTIVE, OC_SA_GO, 1) == OC_SA_REMOVE_PREPARE);

    oc_session_roster_reset(&roster);
    (void)add_row("agent:main:main", "s0", OC_CHAT_SESSION_MAIN);
    (void)add_row("agent:main:amiga-1", "s1", 0U);
    (void)add_row("agent:main:amiga-2", NULL, 0U);
    (void)add_row("agent:main:old", "s3", OC_CHAT_SESSION_ARCHIVED);
    oc_chat_outbox_init(&outbox);
    CHECK(oc_sa_prepare(&roster, "agent:main:amiga-1", 1, &outbox, &target) == OC_SESSION_ARCHIVE_OK);
    CHECK(strcmp(target.key, "agent:main:amiga-1") == 0 && strcmp(target.session_id, "s1") == 0);
    CHECK(target.archive == 1);
    CHECK(oc_sa_prepare(&roster, "agent:main:main", 1, &outbox, &target) ==
        OC_SESSION_ARCHIVE_PROTECTED);
    CHECK(oc_sa_prepare(&roster, "agent:main:amiga-2", 1, &outbox, &target) ==
        OC_SESSION_ARCHIVE_NO_IDENTITY);
    CHECK(oc_sa_prepare(&roster, "agent:main:gone", 1, &outbox, &target) ==
        OC_SESSION_ARCHIVE_NOT_FOUND);
    /* A queued message of that chat makes it pending; another chat's not. */
    CHECK(oc_chat_outbox_enqueue(&outbox, "agent:main:other", "x", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    CHECK(oc_sa_prepare(&roster, "agent:main:amiga-1", 1, &outbox, &target) == OC_SESSION_ARCHIVE_OK);
    CHECK(oc_chat_outbox_enqueue(&outbox, "agent:main:amiga-1", "hi", 1UL, &slot) ==
        OC_CHAT_OUTBOX_OK);
    CHECK(oc_sa_prepare(&roster, "agent:main:amiga-1", 1, &outbox, &target) ==
        OC_SESSION_ARCHIVE_ACTIVE);
    /* Without an outbox (restore) nothing is pending. */
    CHECK(oc_sa_prepare(&roster, "agent:main:amiga-1", 1, NULL, &target) == OC_SESSION_ARCHIVE_OK);
    /* Restoring never looks at the outbox. */
    CHECK(oc_sa_prepare(&roster, "agent:main:old", 0, &outbox, &target) ==
        oc_session_archive_prepare(roster.entries, roster.count, "agent:main:old", 0, 0, &target));

    oc_sa_patch_texts_of(1, &texts);
    CHECK(texts.started == MSG_ARCHIVING && texts.start_failed == MSG_ARCHIVE_START_FAILED);
    CHECK(strcmp(texts.log, "ARCHIVE") == 0 && strcmp(texts.refused_log, "ARCHIVE_REFUSED") == 0);
    CHECK(strcmp(texts.declined_log, "ARCHIVE_DECLINED") == 0);
    oc_sa_patch_texts_of(0, &texts);
    CHECK(texts.started == MSG_RESTORING && texts.start_failed == MSG_RESTORE_START_FAILED);
    CHECK(strcmp(texts.log, "RESTORE") == 0 && strcmp(texts.refused_log, "RESTORE_REFUSED") == 0);
}

/* A-30 #29 / B-W19 #42: the archive question is not modal; a "yes" is
 * checked again against the roster, outbox and gate of that moment. */
static void test_archive_confirm(void)
{
    oc_session_archive_target asked;
    oc_session_archive_target fresh;
    oc_session_archive_verdict verdict;
    oc_chat_session_entry *row;
    unsigned int slot;
    oc_session_roster_reset(&roster);
    (void)add_row("agent:main:main", "s0", OC_CHAT_SESSION_MAIN);
    row = add_row("agent:main:amiga-1", "s1", 0U);
    oc_chat_outbox_init(&outbox);
    CHECK(oc_sa_prepare(&roster, "agent:main:amiga-1", 1, &outbox, &asked) == OC_SESSION_ARCHIVE_OK);
    /* Unchanged: exactly that chat goes. */
    CHECK(oc_sa_confirm_archive(1, OC_SA_GO, &roster, &outbox, &asked, &fresh, &verdict) ==
        OC_SA_CONFIRMED_GO);
    CHECK(verdict == OC_SESSION_ARCHIVE_OK && strcmp(fresh.key, "agent:main:amiga-1") == 0 &&
        strcmp(fresh.session_id, "s1") == 0 && fresh.archive == 1);
    /* Another request started meanwhile: nothing is posted, gate first. */
    CHECK(oc_sa_confirm_archive(1, OC_SA_WAIT, &roster, &outbox, &asked, &fresh, &verdict) ==
        OC_SA_CONFIRMED_GATE);
    CHECK(fresh.key[0] == '\0');
    CHECK(oc_sa_confirm_archive(1, OC_SA_QUIET, &roster, &outbox, &asked, &fresh, &verdict) ==
        OC_SA_CONFIRMED_GATE);
    /* The same key now names another session: never the new one. */
    strcpy(row->session_id, "s9");
    CHECK(oc_sa_confirm_archive(1, OC_SA_GO, &roster, &outbox, &asked, &fresh, &verdict) ==
        OC_SA_CONFIRMED_CHANGED);
    CHECK(fresh.key[0] == '\0' && fresh.session_id[0] == '\0');
    strcpy(row->session_id, "s1");
    /* A message of that chat was queued meanwhile: refused as before. */
    CHECK(oc_chat_outbox_enqueue(&outbox, "agent:main:amiga-1", "hi", 1UL, &slot) ==
        OC_CHAT_OUTBOX_OK);
    CHECK(oc_sa_confirm_archive(1, OC_SA_GO, &roster, &outbox, &asked, &fresh, &verdict) ==
        OC_SA_CONFIRMED_REFUSED);
    CHECK(verdict == OC_SESSION_ARCHIVE_ACTIVE && fresh.key[0] == '\0');
    oc_chat_outbox_init(&outbox);
    /* The chat left the roster meanwhile (archived elsewhere, reloaded). */
    roster.count = 1U;
    CHECK(oc_sa_confirm_archive(1, OC_SA_GO, &roster, &outbox, &asked, &fresh, &verdict) ==
        OC_SA_CONFIRMED_REFUSED);
    CHECK(verdict == OC_SESSION_ARCHIVE_NOT_FOUND);

    /* #29/#42 follow-up: another link (Use/Save, Re-pair, another Gateway)
     * never archives, even with key and sessionId unchanged; it is
     * checked before the gate. */
    roster.count = 2U;
    CHECK(oc_sa_prepare(&roster, "agent:main:amiga-1", 1, &outbox, &asked) == OC_SESSION_ARCHIVE_OK);
    CHECK(oc_sa_confirm_archive(0, OC_SA_GO, &roster, &outbox, &asked, &fresh, &verdict) ==
        OC_SA_CONFIRMED_CHANGED);
    CHECK(fresh.key[0] == '\0');
    CHECK(oc_sa_confirm_archive(0, OC_SA_WAIT, &roster, &outbox, &asked, &fresh, &verdict) ==
        OC_SA_CONFIRMED_CHANGED);
    /* Another incarnation of the same sessionId: refused. */
    strcpy(row->lifecycle, "r2");
    CHECK(oc_sa_confirm_archive(1, OC_SA_GO, &roster, &outbox, &asked, &fresh, &verdict) ==
        OC_SA_CONFIRMED_CHANGED);
    CHECK(fresh.key[0] == '\0');
    row->lifecycle[0] = '\0';
    CHECK(oc_sa_confirm_archive(1, OC_SA_GO, &roster, &outbox, &asked, &fresh, &verdict) ==
        OC_SA_CONFIRMED_GO);

    /* What makes another link. */
    {
        static oc_chat_amiga_config a;
        static oc_chat_amiga_config b;
        memset(&a, 0, sizeof(a));
        strcpy(a.host, "gw.local");
        a.port = 18789U;
        a.secure = 1;
        strcpy(a.tls_fingerprint, "AA");
        strcpy(a.gateway_id, "g1");
        strcpy(a.identity_path, "PROGDIR:id");
        strcpy(a.credential_path, "PROGDIR:c1");
        strcpy(a.token_path, "PROGDIR:t1");
        strcpy(a.session_key, "agent:main:amiga-1");
        b = a;
        CHECK(oc_sa_same_link(&a, &b));
        /* The open chat and the history size are not the link. */
        strcpy(b.session_key, "agent:main:main");
        b.history_limit = 7U;
        CHECK(oc_sa_same_link(&a, &b));
        b = a; strcpy(b.host, "gw2.local"); CHECK(!oc_sa_same_link(&a, &b));
        b = a; b.port = 1U; CHECK(!oc_sa_same_link(&a, &b));
        b = a; b.secure = 0; CHECK(!oc_sa_same_link(&a, &b));
        b = a; b.secure = 5; CHECK(oc_sa_same_link(&a, &b));
        b = a; strcpy(b.tls_fingerprint, "BB"); CHECK(!oc_sa_same_link(&a, &b));
        b = a; strcpy(b.gateway_id, "g2"); CHECK(!oc_sa_same_link(&a, &b));
        b = a; strcpy(b.identity_path, "x"); CHECK(!oc_sa_same_link(&a, &b));
        b = a; strcpy(b.credential_path, "PROGDIR:c2"); CHECK(!oc_sa_same_link(&a, &b));
        b = a; strcpy(b.token_path, "PROGDIR:t2"); CHECK(!oc_sa_same_link(&a, &b));
    }

    /* SysReqHandler results: only the first gadget archives. */
    CHECK(oc_sa_confirm_answer(-2L) == -1);
    CHECK(oc_sa_confirm_answer(1L) == 1);
    CHECK(oc_sa_confirm_answer(0L) == 0);
    CHECK(oc_sa_confirm_answer(-1L) == 0);
    CHECK(oc_sa_confirm_answer(2L) == 0);
}

static void test_patch_result(void)
{
    oc_sa_patch_result result;
    const int A = OC_SIDEBAR_ACTIVE;
    const int R = OC_SIDEBAR_ARCHIVE;
    /* Confirmed and reloaded: the plain text; the open chat gives way. */
    oc_sa_plan_patch_result(1, OC_WORKER_OUTCOME_COMPLETED, 1, 1, A, A, &result);
    CHECK(result.open_main && !result.reload_view && result.status == OC_SA_RESULT_TEXT);
    CHECK(result.status_text == MSG_CHAT_ARCHIVED && strcmp(result.log, "ARCHIVED") == 0);
    oc_sa_plan_patch_result(1, OC_WORKER_OUTCOME_COMPLETED, 1, 0, A, A, &result);
    CHECK(!result.open_main);
    /* The list could not be read again: the result and the list error. */
    oc_sa_plan_patch_result(1, OC_WORKER_OUTCOME_COMPLETED, 0, 0, A, A, &result);
    CHECK(result.status == OC_SA_RESULT_LIST_MISSING && result.status_text == MSG_CHAT_ARCHIVED);
    CHECK(!result.reload_view);
    /* A restore never moves the open chat (it is not archived). */
    oc_sa_plan_patch_result(0, OC_WORKER_OUTCOME_COMPLETED, 1, 1, R, R, &result);
    CHECK(!result.open_main && result.status_text == MSG_CHAT_RESTORED);
    CHECK(strcmp(result.log, "RESTORED") == 0);
    /* Cancelled: unknown result, the shown source list is read again. */
    oc_sa_plan_patch_result(1, OC_WORKER_OUTCOME_CANCELLED, 0, 1, A, A, &result);
    CHECK(!result.open_main && result.reload_view && result.status == OC_SA_RESULT_TEXT);
    CHECK(result.status_text == MSG_ARCHIVE_CANCELLED_OPEN);
    CHECK(strcmp(result.log, "PATCH_CANCELLED") == 0);
    oc_sa_plan_patch_result(0, OC_WORKER_OUTCOME_CANCELLED, 0, 0, R, A, &result);
    CHECK(!result.reload_view && result.status_text == MSG_RESTORE_CANCELLED_OPEN);
    /* Failed: the error. */
    oc_sa_plan_patch_result(1, OC_WORKER_OUTCOME_FAILED, 1, 0, A, R, &result);
    CHECK(!result.reload_view && result.status == OC_SA_RESULT_ERROR);
    CHECK(result.status_text == MSG_ARCHIVE_FAILED && strcmp(result.log, "PATCH_FAILED") == 0);
    oc_sa_plan_patch_result(0, OC_WORKER_OUTCOME_FAILED, 1, 0, R, R, &result);
    CHECK(result.reload_view && result.status_text == MSG_RESTORE_FAILED);
}

static void test_create_and_context(void)
{
    CHECK(strcmp(oc_sa_create_log(""), "(root)") == 0);
    CHECK(strcmp(oc_sa_create_log(NULL), "(root)") == 0);
    CHECK(strcmp(oc_sa_create_log("agent:main:a"), "agent:main:a") == 0);
    CHECK(oc_sa_context_entry(OC_SIDEBAR_ACTIVE) == MSG_POPUP_NEW_CHILD);
    CHECK(oc_sa_context_entry(OC_SIDEBAR_ARCHIVE) == MSG_POPUP_RESTORE);
    CHECK(oc_sa_context_choice(OC_SIDEBAR_ACTIVE, 0) == OC_SA_CONTEXT_NEW_CHILD);
    CHECK(oc_sa_context_choice(OC_SIDEBAR_ARCHIVE, 0) == OC_SA_CONTEXT_RESTORE);
    /* Escape, a click outside, the timeout: nothing is targeted. */
    CHECK(oc_sa_context_choice(OC_SIDEBAR_ACTIVE, -1) == OC_SA_CONTEXT_CANCEL);
    CHECK(oc_sa_context_choice(OC_SIDEBAR_ARCHIVE, -1) == OC_SA_CONTEXT_CANCEL);
    CHECK(oc_sa_context_choice(OC_SIDEBAR_ACTIVE, 1) == OC_SA_CONTEXT_CANCEL);
}

static void test_rename(void)
{
    char label[512];
    char native[400];
    char small[4];
    CHECK(oc_sa_rename_label("  Plan \t", label, sizeof(label)) == OC_SA_RENAME_OK);
    CHECK(strcmp(label, "Plan") == 0);
    CHECK(oc_sa_rename_label("\tA  b\t ", label, sizeof(label)) == OC_SA_RENAME_OK);
    CHECK(strcmp(label, "A  b") == 0);
    CHECK(oc_sa_rename_label(" \t \t", label, sizeof(label)) == OC_SA_RENAME_EMPTY);
    CHECK(oc_sa_rename_label("", label, sizeof(label)) == OC_SA_RENAME_EMPTY);
    CHECK(oc_sa_rename_label(NULL, label, sizeof(label)) == OC_SA_RENAME_EMPTY);
    /* Latin-1 becomes UTF-8. */
    CHECK(oc_sa_rename_label("Gr\374\337e", label, sizeof(label)) == OC_SA_RENAME_OK);
    CHECK(strcmp(label, "Gr\303\274\303\237e") == 0);
    /* Only the first 255 characters of the field count. */
    memset(native, 'x', sizeof(native));
    native[sizeof(native) - 1U] = '\0';
    CHECK(oc_sa_rename_label(native, label, sizeof(label)) ==
        (sizeof(label) > 255U ? OC_SA_RENAME_OK : OC_SA_RENAME_TOO_LONG));
    if (sizeof(label) > 255U) CHECK(strlen(label) == 255U);
    /* Blanks beyond the 255th character never count. */
    memset(native, ' ', sizeof(native));
    native[300] = 'y';
    native[301] = '\0';
    CHECK(oc_sa_rename_label(native, label, sizeof(label)) == OC_SA_RENAME_EMPTY);
    CHECK(oc_sa_rename_label("abcdef", small, sizeof(small)) == OC_SA_RENAME_TOO_LONG);
    CHECK(oc_sa_rename_text(OC_SA_RENAME_OK) == 0UL);
    CHECK(oc_sa_rename_text(OC_SA_RENAME_EMPTY) == MSG_TITLE_EMPTY);
    CHECK(oc_sa_rename_text(OC_SA_RENAME_TOO_LONG) == MSG_TITLE_TOO_LONG);
}

static void test_search(void)
{
    char query[16];
    char copy[8];
    strcpy(query, "old");
    strcpy(copy, "old");
    oc_sa_search_text("ab\344", query, sizeof(query), copy, sizeof(copy));
    CHECK(strcmp(query, "ab\303\244") == 0 && strcmp(copy, "ab\344") == 0);
    /* Unreadable field: both empty. */
    strcpy(query, "old");
    strcpy(copy, "old");
    oc_sa_search_text(NULL, query, sizeof(query), copy, sizeof(copy));
    CHECK(query[0] == '\0' && copy[0] == '\0');
    /* Too long for the query: both empty. */
    strcpy(copy, "old");
    oc_sa_search_text("0123456789abcdefXYZ", query, sizeof(query), copy, sizeof(copy));
    CHECK(query[0] == '\0' && copy[0] == '\0');
    /* The native copy is cut to its storage. */
    oc_sa_search_text("0123456789", query, sizeof(query), copy, sizeof(copy));
    CHECK(strcmp(query, "0123456789") == 0 && strcmp(copy, "0123456") == 0);
    oc_sa_search_text("", query, sizeof(query), copy, sizeof(copy));
    CHECK(query[0] == '\0' && copy[0] == '\0');
}

/*
 * The window's navigation state (oc_sa_nav), as app_state carried it in
 * src/openclaw_app.c up to 0.9.18: view/list_view, the "Weitere laden"
 * page, the deferred first page, AUTOMORE, per-view search, the archive
 * target, the deferred switch and the right-button press.
 */
static oc_sa_nav nav;
static oc_sidebar_lists nav_lists;
static oc_session_roster nav_archive;

static void test_nav_init_and_search(void)
{
    char text[OC_CHAT_SESSION_CAPACITY];
    int x;
    int y;
    memset(&nav, 0x5A, sizeof(nav));
    oc_sa_nav_init(&nav);
    CHECK(nav.view == OC_SIDEBAR_ACTIVE && nav.list_view == OC_SIDEBAR_ACTIVE);
    CHECK(!oc_sa_nav_view_load_wanted(&nav) && !oc_sa_nav_loading_more(&nav));
    CHECK(!oc_sa_nav_switch_pending(&nav) && !oc_sa_nav_take_switch(&nav, text, sizeof(text)));
    CHECK(!oc_sa_nav_take_more(&nav) && !oc_sa_nav_take_context(&nav, &x, &y));
    CHECK(oc_sa_nav_query(&nav, OC_SIDEBAR_ACTIVE)[0] == '\0');
    CHECK(oc_sa_nav_query(&nav, OC_SIDEBAR_ARCHIVE)[0] == '\0');
    CHECK(oc_sa_nav_search_field(&nav, OC_SIDEBAR_ARCHIVE)[0] == '\0');
    CHECK(!nav.rmb_trapped);

    /* Each view keeps its own search: typing on one leaves the other. */
    oc_sa_nav_search(&nav, "amiga");
    CHECK(strcmp(oc_sa_nav_query(&nav, OC_SIDEBAR_ACTIVE), "amiga") == 0);
    CHECK(strcmp(oc_sa_nav_search_field(&nav, OC_SIDEBAR_ACTIVE), "amiga") == 0);
    CHECK(oc_sa_nav_query(&nav, OC_SIDEBAR_ARCHIVE)[0] == '\0');
    nav.view = OC_SIDEBAR_ARCHIVE;
    oc_sa_nav_search(&nav, "alt\xE4");
    CHECK(strcmp(oc_sa_nav_query(&nav, OC_SIDEBAR_ARCHIVE), "alt\xC3\xA4") == 0);
    CHECK(strcmp(oc_sa_nav_search_field(&nav, OC_SIDEBAR_ARCHIVE), "alt\xE4") == 0);
    CHECK(strcmp(oc_sa_nav_query(&nav, OC_SIDEBAR_ACTIVE), "amiga") == 0);
    /* An unreadable field clears only the shown view's search. */
    oc_sa_nav_search(&nav, NULL);
    CHECK(oc_sa_nav_query(&nav, OC_SIDEBAR_ARCHIVE)[0] == '\0');
    CHECK(oc_sa_nav_search_field(&nav, OC_SIDEBAR_ARCHIVE)[0] == '\0');
    CHECK(strcmp(oc_sa_nav_search_field(&nav, OC_SIDEBAR_ACTIVE), "amiga") == 0);
    /* The longest field text fits; a longer one is cut for the field only. */
    {
        char longest[OC_SA_SEARCH_CAPACITY];
        memset(longest, '\xE4', sizeof(longest) - 1U);
        longest[sizeof(longest) - 1U] = '\0';
        oc_sa_nav_search(&nav, longest);
        CHECK(strlen(oc_sa_nav_query(&nav, OC_SIDEBAR_ARCHIVE)) == 2U * (sizeof(longest) - 1U));
        CHECK(strcmp(oc_sa_nav_search_field(&nav, OC_SIDEBAR_ARCHIVE), longest) == 0);
    }
    /* Reset: a fresh state forgets every search. */
    oc_sa_nav_init(&nav);
    CHECK(oc_sa_nav_query(&nav, OC_SIDEBAR_ACTIVE)[0] == '\0');
    CHECK(oc_sa_nav_search_field(&nav, OC_SIDEBAR_ARCHIVE)[0] == '\0');
}

static void test_nav_view_and_pages(void)
{
    oc_sa_view_plan plan;
    unsigned long offset;
    int archived;
    unsigned int auto_more;
    oc_sa_nav_init(&nav);
    oc_session_roster_reset(&roster);
    roster.more = 1;
    roster.next = 64UL;

    /* Archiv while busy: shown at once, its first page waits for the worker. */
    oc_sa_nav_show(&nav, OC_SIDEBAR_ARCHIVE, 1, &plan);
    CHECK(nav.view == OC_SIDEBAR_ARCHIVE && plan.load && plan.label == MSG_VIEW_ACTIVE);
    CHECK(!oc_sa_nav_begin_view_load(&nav, 1, 0));
    CHECK(oc_sa_nav_view_load_wanted(&nav) && nav.list_view == OC_SIDEBAR_ACTIVE);
    /* No identity defers it the same way. */
    CHECK(!oc_sa_nav_begin_view_load(&nav, 0, 1) && oc_sa_nav_view_load_wanted(&nav));
    /* Idle: the archive's first page is read (never a later page). */
    nav.sessions_more = 1;
    CHECK(oc_sa_nav_begin_view_load(&nav, 0, 0));
    CHECK(!oc_sa_nav_view_load_wanted(&nav) && !oc_sa_nav_loading_more(&nav));
    CHECK(nav.list_view == OC_SIDEBAR_ARCHIVE);
    oc_sa_nav_job(&nav, 1, &offset, &archived);
    CHECK(offset == 0UL && archived);

    /* Late answer after a view change: the user went back to Aktiv while
     * the archive page was read. The posted job still reads the archive
     * (list_view); the shown view changed alone. */
    oc_sa_nav_show(&nav, OC_SIDEBAR_ACTIVE, 0, &plan);
    CHECK(nav.view == OC_SIDEBAR_ACTIVE && nav.list_view == OC_SIDEBAR_ARCHIVE);
    oc_sa_nav_job(&nav, 1, &offset, &archived);
    CHECK(archived);
    /* AUTOMORE counts only pages of the active list ... */
    auto_more = 2U;
    oc_sa_nav_page_merged(&nav, OC_SIDEBAR_ARCHIVE, &auto_more, 1);
    CHECK(auto_more == 2U && !oc_sa_nav_take_more(&nav));
    /* ... while one more page exists. */
    oc_sa_nav_page_merged(&nav, OC_SIDEBAR_ACTIVE, &auto_more, 0);
    CHECK(auto_more == 2U && !oc_sa_nav_take_more(&nav));
    oc_sa_nav_page_merged(&nav, OC_SIDEBAR_ACTIVE, &auto_more, 1);
    CHECK(auto_more == 1U);
    /* Its page waits while the archive is shown and is taken once. */
    nav.view = OC_SIDEBAR_ARCHIVE;
    CHECK(!oc_sa_nav_take_more(&nav));
    nav.view = OC_SIDEBAR_ACTIVE;
    CHECK(oc_sa_nav_take_more(&nav) && !oc_sa_nav_take_more(&nav));
    oc_sa_nav_page_merged(&nav, OC_SIDEBAR_ACTIVE, NULL, 1);
    auto_more = 0U;
    oc_sa_nav_page_merged(&nav, OC_SIDEBAR_ACTIVE, &auto_more, 1);
    CHECK(auto_more == 0U && !oc_sa_nav_take_more(&nav));

    /* "Weitere laden": refused while busy, without identity, or without a
     * next page; nothing changes then. */
    nav.list_view = OC_SIDEBAR_ARCHIVE;
    CHECK(!oc_sa_nav_begin_more(&nav, &roster, 1, 0));
    CHECK(!oc_sa_nav_begin_more(&nav, &roster, 0, 1));
    CHECK(!oc_sa_nav_begin_more(&nav, NULL, 0, 0));
    CHECK(!oc_sa_nav_loading_more(&nav) && nav.list_view == OC_SIDEBAR_ARCHIVE);
    CHECK(oc_sa_nav_begin_more(&nav, &roster, 0, 0));
    CHECK(oc_sa_nav_loading_more(&nav) && nav.sessions_more_offset == 64UL);
    CHECK(nav.list_view == OC_SIDEBAR_ACTIVE);
    oc_sa_nav_job(&nav, 1, &offset, &archived);
    CHECK(offset == 64UL && !archived && oc_sa_nav_loading_more(&nav));
    /* Any other job forgets the later page (and never reads the archive). */
    nav.list_view = OC_SIDEBAR_ARCHIVE;
    oc_sa_nav_job(&nav, 0, &offset, &archived);
    CHECK(offset == 0UL && !archived && !oc_sa_nav_loading_more(&nav));
    /* A later archive page keeps its offset across a view change. */
    nav.view = OC_SIDEBAR_ARCHIVE;
    roster.next = 128UL;
    CHECK(oc_sa_nav_begin_more(&nav, &roster, 0, 0));
    nav.view = OC_SIDEBAR_ACTIVE;
    oc_sa_nav_job(&nav, 1, &offset, &archived);
    CHECK(offset == 128UL && archived);
    oc_sa_nav_more_done(&nav);
    CHECK(!oc_sa_nav_loading_more(&nav));
    oc_sa_nav_job(&nav, 1, &offset, &archived);
    CHECK(offset == 0UL);

    /* Another Gateway: only a shown archive with a list is read again. */
    oc_sa_nav_init(&nav);
    oc_sa_nav_lists_forgotten(&nav, 1);
    CHECK(!oc_sa_nav_view_load_wanted(&nav));
    nav.view = OC_SIDEBAR_ARCHIVE;
    oc_sa_nav_lists_forgotten(&nav, 0);
    CHECK(!oc_sa_nav_view_load_wanted(&nav));
    oc_sa_nav_lists_forgotten(&nav, 1);
    CHECK(oc_sa_nav_view_load_wanted(&nav));
}

static void test_nav_switch(void)
{
    char key[OC_CHAT_SESSION_CAPACITY];
    char small[8];
    oc_sa_nav_init(&nav);
    oc_session_roster_reset(&roster);
    (void)add_row("agent:main:amiga-1", "s1", 0U);
    (void)add_row("agent:main:main", "s0", OC_CHAT_SESSION_MAIN);

    /* Busy: the newest choice waits; earlier ones are replaced. */
    CHECK(oc_sa_nav_switch(&nav, "agent:main:b", "agent:main:a", 0, 1) == OC_SA_SWITCH_LATER);
    CHECK(oc_sa_nav_switch(&nav, "agent:main:c", "agent:main:a", 0, 1) == OC_SA_SWITCH_LATER);
    CHECK(strcmp(nav.pending_switch, "agent:main:c") == 0);
    /* The gate waits for it, even when idle; no identity stays quiet. */
    CHECK(oc_sa_nav_gate(&nav, 0, 0) == OC_SA_WAIT);
    CHECK(oc_sa_nav_gate(&nav, 1, 0) == OC_SA_QUIET);
    /* No identity: the open row is selected again, the switch still waits. */
    CHECK(oc_sa_nav_switch(&nav, "agent:main:d", "agent:main:a", 1, 0) == OC_SA_SWITCH_RESELECT);
    CHECK(strcmp(nav.pending_switch, "agent:main:c") == 0);
    /* Choosing the open chat again forgets the deferred switch. */
    CHECK(oc_sa_nav_switch(&nav, "agent:main:a", "agent:main:a", 0, 1) == OC_SA_SWITCH_SAME);
    CHECK(!oc_sa_nav_switch_pending(&nav) && oc_sa_nav_gate(&nav, 0, 0) == OC_SA_GO);

    /* Taken once the worker is free, then opened (OPEN clears again). */
    CHECK(oc_sa_nav_switch(&nav, "agent:main:c", "agent:main:a", 0, 1) == OC_SA_SWITCH_LATER);
    CHECK(oc_sa_nav_take_switch(&nav, key, sizeof(key)) && strcmp(key, "agent:main:c") == 0);
    CHECK(!oc_sa_nav_switch_pending(&nav));
    CHECK(oc_sa_nav_switch(&nav, key, "agent:main:a", 0, 0) == OC_SA_SWITCH_OPEN);
    CHECK(!oc_sa_nav_switch_pending(&nav));
    /* Still busy after taking it: it waits again under the same key. */
    CHECK(oc_sa_nav_switch(&nav, key, "agent:main:a", 0, 1) == OC_SA_SWITCH_LATER);
    CHECK(strcmp(nav.pending_switch, "agent:main:c") == 0);
    /* The pending key itself may be passed back (no overlap problem). */
    CHECK(oc_sa_nav_switch(&nav, nav.pending_switch, "agent:main:a", 0, 1) == OC_SA_SWITCH_LATER);
    CHECK(strcmp(nav.pending_switch, "agent:main:c") == 0);
    /* A short buffer gets a cut copy; the switch is still taken. */
    CHECK(oc_sa_nav_take_switch(&nav, small, sizeof(small)) && strcmp(small, "agent:m") == 0);
    CHECK(!oc_sa_nav_switch_pending(&nav));

    /* The main chat of the roster (by flag), else "main". */
    oc_sa_nav_open_main_later(&nav, &roster);
    CHECK(strcmp(nav.pending_switch, "agent:main:main") == 0);
    oc_session_roster_reset(&roster);
    oc_sa_nav_open_main_later(&nav, &roster);
    CHECK(strcmp(nav.pending_switch, "main") == 0);
    oc_sa_nav_init(&nav);
    CHECK(!oc_sa_nav_switch_pending(&nav));
}

static void nav_target(const char *key, int archive)
{
    oc_session_archive_target target;
    memset(&target, 0, sizeof(target));
    strcpy(target.key, key);
    strcpy(target.session_id, "sid");
    target.archive = archive;
    oc_sa_nav_patch_begin(&nav, &target);
}

static void nav_lists_fill(void)
{
    oc_chat_sessions_page facts;
    oc_chat_session_entry rows[3];
    memset(&facts, 0, sizeof(facts));
    memset(rows, 0, sizeof(rows));
    strcpy(rows[0].key, "agent:main:main");
    rows[0].flags = OC_CHAT_SESSION_MAIN;
    strcpy(rows[1].key, "agent:main:a");
    strcpy(rows[2].key, "agent:main:old");
    oc_sidebar_lists_init(&nav_lists);
    oc_sidebar_archive_opened(&nav_lists, &nav_archive);
    (void)oc_sidebar_merge(&nav_lists, OC_SIDEBAR_ACTIVE, rows, 2U, &facts, 0);
    (void)oc_sidebar_merge(&nav_lists, OC_SIDEBAR_ARCHIVE, rows + 2, 1U, &facts, 0);
}

static void test_nav_patch(void)
{
    oc_sa_patch_result result;
    oc_sa_nav_init(&nav);
    nav_lists_fill();
    /* The target is kept as given, until the result. */
    nav_target("agent:main:a", 1);
    CHECK(strcmp(oc_sa_nav_patch_target(&nav)->key, "agent:main:a") == 0);
    CHECK(oc_sa_nav_patch_target(&nav)->archive == 1);
    /* The open chat archived and confirmed: it left the list and the main
     * chat opens afterwards (a deferred switch). */
    oc_sa_nav_patch_done(&nav, &nav_lists, OC_WORKER_OUTCOME_COMPLETED, 1, "agent:main:a", &result);
    CHECK(result.open_main && !result.reload_view && result.status == OC_SA_RESULT_TEXT);
    CHECK(oc_sidebar_find(&nav_lists.active, "agent:main:a") == NULL);
    CHECK(strcmp(nav.pending_switch, "agent:main:main") == 0 && !oc_sa_nav_view_load_wanted(&nav));
    /* Another chat archived: no switch; not reloaded: the list is missing. */
    oc_sa_nav_init(&nav);
    nav_lists_fill();
    nav_target("agent:main:a", 1);
    oc_sa_nav_patch_done(&nav, &nav_lists, OC_WORKER_OUTCOME_COMPLETED, 0, "agent:main:main", &result);
    CHECK(!result.open_main && result.status == OC_SA_RESULT_LIST_MISSING);
    CHECK(!oc_sa_nav_switch_pending(&nav) && !oc_sa_nav_view_load_wanted(&nav));
    /* Failed while its list is shown: nothing leaves, it is read again. */
    oc_sa_nav_init(&nav);
    nav_lists_fill();
    nav_target("agent:main:a", 1);
    oc_sa_nav_patch_done(&nav, &nav_lists, OC_WORKER_OUTCOME_FAILED, 0, "agent:main:a", &result);
    CHECK(!result.open_main && result.reload_view && result.status == OC_SA_RESULT_ERROR);
    CHECK(oc_sidebar_find(&nav_lists.active, "agent:main:a") != NULL);
    CHECK(oc_sa_nav_view_load_wanted(&nav) && !oc_sa_nav_switch_pending(&nav));
    /* Late result after a view change: a restore that ended while the
     * active list is shown marks the archive stale, but nothing is loaded
     * for the view the user left. */
    oc_sa_nav_init(&nav);
    nav_lists_fill();
    nav.view = OC_SIDEBAR_ARCHIVE;
    nav_target("agent:main:old", 0);
    nav.view = OC_SIDEBAR_ACTIVE;
    oc_sa_nav_patch_done(&nav, &nav_lists, OC_WORKER_OUTCOME_CANCELLED, 1, "agent:main:main", &result);
    CHECK(!result.reload_view && result.status == OC_SA_RESULT_TEXT);
    CHECK(result.status_text == MSG_RESTORE_CANCELLED_OPEN);
    CHECK(nav_lists.stale[OC_SIDEBAR_ARCHIVE] && !oc_sa_nav_view_load_wanted(&nav));
    /* A confirmed restore never opens the main chat, even for the open key. */
    nav_target("agent:main:old", 0);
    oc_sa_nav_patch_done(&nav, &nav_lists, OC_WORKER_OUTCOME_COMPLETED, 1, "agent:main:old", &result);
    CHECK(!result.open_main && !oc_sa_nav_switch_pending(&nav));
    CHECK(nav_archive.count == 0U);
}

static void test_nav_context(void)
{
    int x;
    int y;
    oc_sa_nav_init(&nav);
    oc_sa_nav_trap(&nav, 1);
    CHECK(nav.rmb_trapped == 1);
    oc_sa_nav_trap(&nav, 7);
    CHECK(nav.rmb_trapped == 1);
    /* The newest press wins and is taken exactly once. */
    oc_sa_nav_context_press(&nav, 10, 20);
    oc_sa_nav_context_press(&nav, -3, 40);
    x = y = 0;
    CHECK(oc_sa_nav_take_context(&nav, &x, &y) && x == -3 && y == 40);
    CHECK(!oc_sa_nav_take_context(&nav, &x, &y) && x == -3);
    /* Reopening (uniconify) drops the trap and a press. */
    oc_sa_nav_context_press(&nav, 1, 2);
    oc_sa_nav_window_reopened(&nav);
    CHECK(!nav.rmb_trapped && !oc_sa_nav_take_context(&nav, &x, &y));
    oc_sa_nav_trap(&nav, 0);
    CHECK(!nav.rmb_trapped);
}

/* 1.0.22 #120: rows read while the question was open (the quiet activity
 * check) that show another incarnation of exactly the asked chat. */
static void test_archive_asked_changed(void)
{
    oc_session_archive_target asked;
    oc_chat_session_entry rows[3];
    memset(&asked, 0, sizeof(asked));
    strcpy(asked.key, "agent:main:leaf");
    strcpy(asked.session_id, "sid-leaf");
    strcpy(asked.lifecycle, "rev-leaf-1");
    memset(rows, 0, sizeof(rows));
    strcpy(rows[0].key, "agent:main:main");
    strcpy(rows[0].session_id, "s0");
    strcpy(rows[0].lifecycle, "rev-0-2");
    strcpy(rows[1].key, "agent:main:leaf");
    strcpy(rows[1].session_id, "sid-leaf");
    strcpy(rows[1].lifecycle, "rev-leaf-1");
    strcpy(rows[2].key, "agent:main:work");
    /* Unchanged (another row changed): nothing known, Q3 archives. */
    CHECK(oc_sa_asked_changed(&asked, rows, 3U) == 0);
    /* ask2 Q2: rev-leaf-1 -> rev-leaf-q2 for exactly that key. */
    strcpy(rows[1].lifecycle, "rev-leaf-q2");
    CHECK(oc_sa_asked_changed(&asked, rows, 3U) == 1);
    /* Another sessionId (a new incarnation under the key). */
    strcpy(rows[1].lifecycle, "rev-leaf-1");
    strcpy(rows[1].session_id, "sid-leaf-2");
    CHECK(oc_sa_asked_changed(&asked, rows, 3U) == 1);
    /* A revision that went away counts as another one. */
    strcpy(rows[1].session_id, "sid-leaf");
    rows[1].lifecycle[0] = '\0';
    CHECK(oc_sa_asked_changed(&asked, rows, 3U) == 1);
    /* Absent from the page: not known (first page only). */
    CHECK(oc_sa_asked_changed(&asked, rows, 1U) == 0);
    CHECK(oc_sa_asked_changed(&asked, rows, 0U) == 0);
    CHECK(oc_sa_asked_changed(&asked, NULL, 3U) == 0);
    CHECK(oc_sa_asked_changed(NULL, rows, 3U) == 0);
    /* No open question (cleared target): never changed. */
    memset(&asked, 0, sizeof(asked));
    CHECK(oc_sa_asked_changed(&asked, rows, 3U) == 0);
    {
        oc_sa_nav nav;
        oc_sidebar_lists lists;
        memset(&lists, 0, sizeof(lists));
        oc_sa_nav_init(&nav);
        /* Shown active list: stale and read again once idle. */
        CHECK(oc_sa_nav_archive_changed(&nav, &lists) == 1);
        CHECK(lists.stale[OC_SIDEBAR_ACTIVE] == 1 && oc_sa_nav_view_load_wanted(&nav));
        /* Archive view shown: only marked stale, no load now. */
        memset(&lists, 0, sizeof(lists));
        oc_sa_nav_init(&nav);
        nav.view = OC_SIDEBAR_ARCHIVE;
        CHECK(oc_sa_nav_archive_changed(&nav, &lists) == 0);
        CHECK(lists.stale[OC_SIDEBAR_ACTIVE] == 1 && !oc_sa_nav_view_load_wanted(&nav));
    }
}

int main(void)
{
    test_gate_and_switch();
    test_click();
    test_more_and_views();
    test_archive();
    test_archive_confirm();
    test_archive_asked_changed();
    test_patch_result();
    test_create_and_context();
    test_rename();
    test_search();
    test_nav_init_and_search();
    test_nav_view_and_pages();
    test_nav_switch();
    test_nav_patch();
    test_nav_context();
    if (failures != 0U) {
        printf("test_sidebar_actions: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_sidebar_actions: all %u checks passed\n", checks);
    return 0;
}
