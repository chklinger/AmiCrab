#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_chat.h"
#include "openclaw/oc_session_archive.h"
#include "openclaw/oc_session_tree.h"

static unsigned int failures;
static oc_session_tree tree;
static oc_session_roster roster;
static oc_chat_session_entry rows[8];
static oc_json_token tokens[512];

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        printf("FAIL: %s\n", name);
        failures++;
    }
}

/* OC_SESSION_REQUEST_DUMP=file: "name<TAB>json" per built request, for
 * scripts/check-session-requests.mjs and the installed Gateway's validators. */
static void dump(const char *name, const char *json)
{
    const char *path;
    FILE *file;
    path = getenv("OC_SESSION_REQUEST_DUMP");
    if (path == NULL || path[0] == '\0') return;
    file = fopen(path, "ab");
    if (file == NULL) return;
    fprintf(file, "%s\t%s\n", name, json);
    fclose(file);
}

static oc_chat_session_entry *row(unsigned int index, const char *key, const char *parent,
    const char *session_id, unsigned int flags)
{
    oc_chat_session_entry *entry;
    entry = &rows[index];
    memset(entry, 0, sizeof(*entry));
    strcpy(entry->key, key);
    strcpy(entry->label, key);
    if (parent != NULL) strcpy(entry->parent, parent);
    if (session_id != NULL) strcpy(entry->session_id, session_id);
    entry->flags = flags;
    return entry;
}

static void test_requests(void)
{
    char out[1024];
    expect_true(oc_build_sessions_archive_request(out, sizeof(out), "a1", "agent:main:amiga-1",
        "6f1c", "rev-2", 1) == OC_OK &&
        strcmp(out, "{\"type\":\"req\",\"id\":\"a1\",\"method\":\"sessions.patch\",\"params\":"
            "{\"key\":\"agent:main:amiga-1\",\"expectedSessionId\":\"6f1c\","
            "\"expectedLifecycleRevision\":\"rev-2\",\"expectedArchived\":false,\"archived\":true}}") == 0,
        "archive patch names the incarnation and the expected state");
    dump("archive", out);
    expect_true(oc_build_sessions_archive_request(out, sizeof(out), "a2", "agent:main:amiga-1",
        "6f1c", "", 0) == OC_OK &&
        strcmp(out, "{\"type\":\"req\",\"id\":\"a2\",\"method\":\"sessions.patch\",\"params\":"
            "{\"key\":\"agent:main:amiga-1\",\"expectedSessionId\":\"6f1c\","
            "\"expectedArchived\":true,\"archived\":false}}") == 0,
        "restore patch omits an unknown lifecycle revision");
    dump("restore", out);
    expect_true(oc_build_sessions_archive_request(out, sizeof(out), "a3", "agent:main:amiga-1",
        "", "rev", 1) == OC_INVALID_ARGUMENT, "no lifecycle change without sessionId");
    expect_true(oc_build_sessions_archive_request(out, sizeof(out), "a4", "",
        "6f1c", "rev", 1) == OC_INVALID_ARGUMENT, "no lifecycle change without key");
    expect_true(oc_build_sessions_archive_request(out, 40U, "a5", "agent:main:amiga-1",
        "6f1c", "rev", 1) == OC_BUFFER_TOO_SMALL, "archive patch is bounded");
    expect_true(strstr(out, "delete") == NULL, "never a deletion");

    expect_true(oc_build_sessions_list_view_request(out, sizeof(out), "l1", 64U, 0UL, 1) == OC_OK &&
        strcmp(out, "{\"type\":\"req\",\"id\":\"l1\",\"method\":\"sessions.list\",\"params\":"
            "{\"includeGlobal\":true,\"includeUnknown\":true,\"rowMode\":\"compact\","
            "\"includeDerivedTitles\":true,\"limit\":64,\"archived\":true}}") == 0,
        "archived view lists archived sessions only");
    dump("list-archived", out);
    {
        char active[1024];
        expect_true(oc_build_sessions_list_view_request(out, sizeof(out), "l2", 64U, 128UL, 0) == OC_OK &&
            oc_build_sessions_list_page_request(active, sizeof(active), "l2", 64U, 128UL) == OC_OK &&
            strcmp(out, active) == 0 && strstr(out, "archived") == NULL,
            "active view request is unchanged");
        dump("list-active-offset", out);
    }
    expect_true(oc_build_sessions_list_view_request(out, sizeof(out), "l3", 64U, 64UL, 1) == OC_OK &&
        strstr(out, "\"offset\":64,\"archived\":true}") != NULL, "archived view pages by offset");
    dump("list-archived-offset", out);

    expect_true(oc_build_sessions_create_request(out, sizeof(out), "c1", "agent:main:amiga-ab", "") == OC_OK &&
        strstr(out, "parentSessionKey") == NULL, "+ creates an independent root");
    dump("create-root", out);
    expect_true(oc_build_sessions_create_request(out, sizeof(out), "c2", "agent:main:amiga-ab", NULL) == OC_OK &&
        strstr(out, "parentSessionKey") == NULL, "NULL parent is a root too");
    expect_true(oc_build_sessions_create_request(out, sizeof(out), "c3", "agent:main:amiga-ab",
        "agent:main:work") == OC_OK &&
        strstr(out, "\"parentSessionKey\":\"agent:main:work\"") != NULL,
        "context menu child names exactly its target");
    dump("create-child", out);
}

static void test_decode(void)
{
    static const char *const parts[] = {
        "{\"type\":\"res\",\"id\":\"d1\",\"ok\":true,\"payload\":{\"sessions\":[",
        "{\"key\":\"agent:main:main\",\"sessionId\":\"s-main\",\"isMain\":true,"
        "\"childSessions\":[\"agent:main:subagent:1\",\"agent:main:child\"]},",
        "{\"key\":\"agent:main:child\",\"sessionId\":\"s-child\",\"lifecycleRevision\":\"r-child\","
        "\"status\":\"running\"},",
        "{\"key\":\"agent:main:queued\",\"sessionId\":\"s-q\",\"status\":\"queued\"},",
        "{\"key\":\"agent:main:done\",\"sessionId\":\"s-d\",\"status\":\"done\",\"hasActiveRun\":false},",
        "{\"key\":\"agent:main:sub\",\"sessionId\":\"s-s\",\"hasActiveSubagentRun\":true,"
        "\"childSessions\":[\"subagent:x\"]},",
        "{\"key\":\"agent:main:old\",\"archived\":true,"
        "\"sessionId\":\"0123456789012345678901234567890123456789012345678901234567890123456789\"}",
        "],\"hasMore\":false}}"
    };
    static char list[2048];
    oc_chat_session_entry entries[8];
    unsigned int count;
    unsigned int i;
    list[0] = '\0';
    for (i = 0U; i < sizeof(parts) / sizeof(parts[0]); i++) strcat(list, parts[i]);
    expect_true(oc_chat_decode_sessions(list, strlen(list), "d1", tokens, 512U, entries, 8U, &count) == OC_OK &&
        count == 6U, "rows decode");
    if (count != 6U) return;
    expect_true((entries[0].flags & OC_CHAT_SESSION_MAIN) != 0U && strcmp(entries[0].session_id, "s-main") == 0 &&
        entries[0].child_count == 1U, "isMain, sessionId, non-run children counted");
    expect_true(strcmp(entries[1].lifecycle, "r-child") == 0 &&
        (entries[1].flags & OC_CHAT_SESSION_ACTIVE) != 0U, "running is active, lifecycle read");
    expect_true((entries[2].flags & OC_CHAT_SESSION_ACTIVE) != 0U, "queued is active");
    expect_true((entries[3].flags & OC_CHAT_SESSION_ACTIVE) == 0U && entries[3].child_count == 0U,
        "done is idle");
    expect_true((entries[4].flags & OC_CHAT_SESSION_ACTIVE) != 0U && entries[4].child_count == 0U,
        "an active subagent run makes the parent active, runs are no child chats");
    expect_true((entries[5].flags & OC_CHAT_SESSION_ARCHIVED) != 0U && entries[5].session_id[0] == '\0',
        "archived flag; an oversized sessionId is dropped, never cut");
}

static void test_prepare(void)
{
    oc_session_archive_target target;
    row(0, "agent:main:main", NULL, "s0", 0U);
    row(1, "agent:main:a", NULL, "s1", 0U);
    row(2, "agent:main:b", "agent:main:a", "s2", 0U);
    row(3, "agent:main:c", NULL, "s3", OC_CHAT_SESSION_ACTIVE);
    row(4, "agent:main:d", NULL, "", 0U);
    row(5, "agent:main:subagent:r", "agent:main:e", "s5", 0U);
    row(6, "agent:main:f", "agent:main:subagent:r", "s6", 0U);
    row(7, "agent:main:e", NULL, "s7", 0U);
    strcpy(rows[1].lifecycle, "L1");

    expect_true(oc_session_archive_prepare(rows, 8U, "main", 1, 0, &target) == OC_SESSION_ARCHIVE_PROTECTED &&
        target.key[0] == '\0', "main alias is protected");
    expect_true(oc_session_archive_prepare(rows, 8U, "agent:main:a", 1, 0, &target) ==
        OC_SESSION_ARCHIVE_HAS_CHILDREN && target.children == 1U && target.key[0] == '\0',
        "loaded child blocks; nothing else is archived");
    expect_true(oc_session_archive_prepare(rows, 8U, "agent:main:e", 1, 0, &target) ==
        OC_SESSION_ARCHIVE_HAS_CHILDREN, "chat below a subagent run counts");
    expect_true(oc_session_archive_prepare(rows, 8U, "agent:main:c", 1, 0, &target) == OC_SESSION_ARCHIVE_ACTIVE,
        "running/queued is refused");
    expect_true(oc_session_archive_prepare(rows, 8U, "agent:main:b", 1, 1, &target) == OC_SESSION_ARCHIVE_ACTIVE,
        "local in-flight messages refuse");
    expect_true(oc_session_archive_prepare(rows, 8U, "agent:main:d", 1, 0, &target) ==
        OC_SESSION_ARCHIVE_NO_IDENTITY, "no sessionId, nothing sent");
    expect_true(oc_session_archive_prepare(rows, 8U, "agent:main:zz", 1, 0, &target) ==
        OC_SESSION_ARCHIVE_NOT_FOUND, "unknown key");
    expect_true(oc_session_archive_prepare(rows, 8U, "agent:main:b", 1, 0, &target) == OC_SESSION_ARCHIVE_OK &&
        strcmp(target.key, "agent:main:b") == 0 && strcmp(target.session_id, "s2") == 0 &&
        target.lifecycle[0] == '\0' && target.archive == 1, "leaf archives with its own identity");
    rows[2].child_count = 2U;
    expect_true(oc_session_archive_prepare(rows, 8U, "agent:main:b", 1, 0, &target) ==
        OC_SESSION_ARCHIVE_HAS_CHILDREN && target.children == 2U, "Gateway childSessions block too");
    rows[2].child_count = 0U;
    rows[2].flags |= OC_CHAT_SESSION_ARCHIVED;
    expect_true(oc_session_archive_prepare(rows, 8U, "agent:main:b", 1, 0, &target) ==
        OC_SESSION_ARCHIVE_WRONG_STATE, "stale archived row is not archived again");
    row(0, "agent:ops:main", NULL, "s0", 0U);
    expect_true(oc_session_archive_prepare(rows, 8U, "agent:ops:main", 1, 0, &target) ==
        OC_SESSION_ARCHIVE_PROTECTED, "every agent's main is protected");
    row(0, "agent:main:custom-home", NULL, "s0", OC_CHAT_SESSION_MAIN);
    expect_true(oc_session_archive_prepare(rows, 8U, "agent:main:custom-home", 1, 0, &target) ==
        OC_SESSION_ARCHIVE_PROTECTED, "isMain is protected");
    row(0, "global", NULL, "s0", 0U);
    expect_true(oc_session_archive_prepare(rows, 8U, "global", 1, 0, &target) ==
        OC_SESSION_ARCHIVE_PROTECTED, "global sentinel is protected");

    /* Restore, from the archived roster. */
    row(0, "agent:main:p", NULL, "sp", OC_CHAT_SESSION_ARCHIVED);
    row(1, "agent:main:q", "agent:main:p", "sq", OC_CHAT_SESSION_ARCHIVED);
    row(2, "agent:main:r", "agent:main:active-parent", "sr", OC_CHAT_SESSION_ARCHIVED);
    strcpy(rows[2].lifecycle, "Lr");
    expect_true(oc_session_archive_prepare(rows, 3U, "agent:main:q", 0, 0, &target) ==
        OC_SESSION_ARCHIVE_PARENT_ARCHIVED, "parent first");
    expect_true(oc_session_archive_prepare(rows, 3U, "agent:main:r", 0, 0, &target) == OC_SESSION_ARCHIVE_OK &&
        target.archive == 0 && strcmp(target.lifecycle, "Lr") == 0, "restore keeps identity");
    expect_true(oc_session_archive_prepare(rows, 3U, "agent:main:p", 0, 0, &target) == OC_SESSION_ARCHIVE_OK,
        "archived parent with archived child restores alone");
    expect_true(oc_session_archive_message(OC_SESSION_ARCHIVE_HAS_CHILDREN, 1)[0] != '\0' &&
        oc_session_archive_message(OC_SESSION_ARCHIVE_OK, 1)[0] == '\0', "messages");
}

/* "agent:main:<prefix><digit>"; the C library formatter is deprecated on macOS. */
static void numbered_key(char *output, const char *prefix, unsigned int digit)
{
    size_t length;
    strcpy(output, "agent:main:");
    strcat(output, prefix);
    length = strlen(output);
    output[length] = (char)('0' + (int)digit);
    output[length + 1U] = '\0';
}

static void test_roster_remove(void)
{
    oc_chat_session_entry page[3];
    oc_chat_sessions_page facts;
    unsigned int i;
    memset(page, 0, sizeof(page));
    for (i = 0U; i < 3U; i++) numbered_key(page[i].key, "k", i);
    oc_session_roster_reset(&roster);
    facts.has_more = 1;
    facts.next_offset = 3UL;
    facts.total = 9UL;
    oc_session_roster_merge(&roster, page, 3U, &facts, 0);
    for (i = 0U; i < 3U; i++) numbered_key(page[i].key, "x", i);
    facts.next_offset = 6UL;
    oc_session_roster_merge(&roster, page, 3U, &facts, 1);
    expect_true(roster.count == 6U && roster.extra == 3U && roster.next == 6UL, "two pages");
    expect_true(oc_session_roster_remove(&roster, "AGENT:main:k1") && roster.count == 5U &&
        roster.extra == 2U && roster.next == 5UL && roster.total == 8UL &&
        strcmp(roster.entries[1].key, "agent:main:k2") == 0, "confirmed row leaves, window shifts");
    expect_true(oc_session_roster_remove(&roster, "agent:main:x2") && roster.count == 4U && roster.extra == 2U,
        "later-page row leaves");
    expect_true(!oc_session_roster_remove(&roster, "agent:main:gone") && roster.count == 4U,
        "unknown key changes nothing");
    /* A first page after the removal no longer brings it back. */
    for (i = 0U; i < 2U; i++) numbered_key(page[i].key, "k", i == 0U ? 0U : 2U);
    oc_session_roster_merge(&roster, page, 2U, &facts, 0);
    for (i = 0U; i < roster.count; i++)
        expect_true(strcmp(roster.entries[i].key, "agent:main:k1") != 0, "removed row stays removed");
}

static void test_flat_view(void)
{
    row(0, "agent:main:old-parent", NULL, "s0", OC_CHAT_SESSION_ARCHIVED);
    row(1, "agent:main:old-child", "agent:main:active", "s1", OC_CHAT_SESSION_ARCHIVED | OC_CHAT_SESSION_SPAWNED);
    row(2, "agent:main:x", "agent:main:old-parent", "s2", OC_CHAT_SESSION_ARCHIVED);
    strcpy(rows[2].label, "Rezepte");
    rows[2].flags |= OC_CHAT_SESSION_TITLED;
    expect_true(oc_session_tree_build_flat(&tree, rows, 3U, "") == OC_OK && tree.row_count == 3U &&
        tree.current_row == -1, "every archived row, no sections");
    expect_true(tree.rows[0].entry == 0U && tree.rows[1].entry == 1U && tree.rows[2].entry == 2U &&
        tree.rows[1].generation == 1U && tree.rows[2].generation == 1U && !tree.rows[0].has_children,
        "flat, Gateway order, spawned child without listed parent stays visible");
    expect_true(oc_session_tree_build_flat(&tree, rows, 3U, "  rez") == OC_OK && tree.row_count == 1U &&
        tree.rows[0].entry == 2U && strcmp(tree.rows[0].title, "Rezepte") == 0, "search filters by title");
    expect_true(oc_session_tree_build_flat(&tree, rows, 0U, NULL) == OC_OK && tree.row_count == 0U,
        "empty archive");
    expect_true(oc_session_tree_build_flat(NULL, rows, 1U, "") == OC_INVALID_ARGUMENT, "invalid");
}

int main(void)
{
    test_requests();
    test_decode();
    test_prepare();
    test_roster_remove();
    test_flat_view();
    if (failures != 0U) return 1;
    printf("session archive tests passed\n");
    return 0;
}
