#include <stdio.h>
#include <string.h>

#include "openclaw/oc_session_tree.h"
#include "openclaw/oc_text.h"

static unsigned int failures;
static oc_session_tree tree;
static oc_chat_session_entry entries[OC_SESSION_TREE_MAX_SESSIONS + 2U];

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        printf("FAIL: %s\n", name);
        failures++;
    }
}

static oc_chat_session_entry *entry(unsigned int index, const char *key, const char *label,
    const char *parent, unsigned int flags)
{
    oc_chat_session_entry *row;
    row = &entries[index];
    memset(row, 0, sizeof(*row));
    strcpy(row->key, key);
    if (label != NULL) {
        strcpy(row->label, label);
        flags |= OC_CHAT_SESSION_TITLED;
    } else {
        strcpy(row->label, key);
    }
    if (parent != NULL) strcpy(row->parent, parent);
    row->flags = flags;
    return row;
}

/* "g<generation>:<S|s>:<title>" per row, '|' separated, for compact expectations. */
static const char *shape(void)
{
    static char text[2048];
    unsigned int i;
    text[0] = '\0';
    for (i = 0U; i < tree.row_count; i++) {
        char prefix[8];
        prefix[0] = 'g';
        prefix[1] = (char)('0' + (int)tree.rows[i].generation);
        prefix[2] = ':';
        prefix[3] = tree.rows[i].kind == OC_SESSION_ROW_SECTION ? 'S' : 's';
        prefix[4] = ':';
        prefix[5] = '\0';
        if (i != 0U) strcat(text, "|");
        strcat(text, prefix);
        strcat(text, tree.rows[i].title);
    }
    return text;
}

static void test_titles(void)
{
    char title[OC_SESSION_TREE_TITLE_CAPACITY];
    oc_session_key_title("agent:main:main", title, sizeof(title));
    expect_true(strcmp(title, oc_text(MSG_TREE_MAIN)) == 0, "main session title");
    oc_session_key_title("main", title, sizeof(title));
    expect_true(strcmp(title, oc_text(MSG_TREE_MAIN)) == 0, "bare main title");
    oc_session_key_title("agent:main:telegram:direct:123456789012", title, sizeof(title));
    expect_true(strcmp(title, "Telegram \xc2\xb7 ...789012") == 0, "direct peer title is shortened");
    oc_session_key_title("agent:main:discord:work:dm:42", title, sizeof(title));
    expect_true(strcmp(title, "Discord \xc2\xb7 42") == 0, "direct route with account");
    oc_session_key_title("agent:main:slack:group:abc", title, sizeof(title));
    expect_true(strcmp(title, "Slack Gruppe") == 0, "group route title");
    oc_session_key_title("agent:main:dashboard:7f", title, sizeof(title));
    expect_true(strcmp(title, oc_text(MSG_TREE_NEW)) == 0, "dashboard session title");
    oc_session_key_title("agent:main:explicit:amiga", title, sizeof(title));
    expect_true(strcmp(title, "amiga") == 0, "explicit prefix dropped");
    oc_session_key_title("agent:main:amiga-00112233445566778899aabbccddeeff", title, sizeof(title));
    expect_true(strcmp(title, "amiga-...eeff") == 0, "hex runs keep their last four digits");
    oc_session_key_title("agent:main:ios-0f8fad5b-d9cb-469f-a165-70867728950e:x", title, sizeof(title));
    expect_true(strcmp(title, "ios-...950e:x") == 0, "UUIDs keep their last four digits");
    oc_session_key_title("agent:main:abc123def", title, sizeof(title));
    expect_true(strcmp(title, "abc123def") == 0, "short hex runs stay");
    oc_session_key_title("agent:main:cron:nightly", title, sizeof(title));
    expect_true(strcmp(title, OC_SESSION_TREE_PREFIX_AUTOMATION) == 0, "untitled automation");
    entry(0U, "agent:main:cron:nightly", "cron job: Backup", NULL, 0U);
    oc_session_display_title(&entries[0], title, sizeof(title));
    expect_true(strcmp(title, "Automation: Backup") == 0, "automation title prefix");
    entry(0U, "agent:main:x", "\xc3\xa4\xc3\xa4\xc3\xa4\xc3\xa4", NULL, 0U);
    oc_session_display_title(&entries[0], title, 6U);
    expect_true(strcmp(title, "\xc3\xa4\xc3\xa4") == 0, "title cut keeps UTF-8 whole");
    expect_true(oc_session_keys_equal("main", " AGENT:main:MAIN ") &&
        !oc_session_keys_equal("agent:main:main", "agent:main:mainx"), "key comparison");
    expect_true(oc_session_key_is_run("agent:main:subagent:1") && oc_session_key_is_run("subagent:x") &&
        !oc_session_key_is_run("agent:main:subagent") && !oc_session_key_is_run("agent:main:main"),
        "subagent runs");
}

static void test_flat_roster(void)
{
    entry(0U, "agent:main:main", NULL, NULL, 0U);
    entry(1U, "agent:main:b", "Zweite", NULL, 0U);
    expect_true(oc_session_tree_build(&tree, entries, 2U, "agent:main:b", NULL) == OC_OK, "flat builds");
    expect_true(strcmp(shape(), "g1:s:Main session|g1:S:Other|g2:s:Zweite") == 0,
        "main is first and ordinary chats are grouped as Other");
    expect_true(tree.current_row == 2 && tree.rows[2].is_current && !tree.rows[2].has_children,
        "current row");
    expect_true(oc_session_tree_build(&tree, entries, 2U, "agent:main:unlisted", NULL) == OC_OK &&
        tree.current_row == -1, "unlisted current session");
    expect_true(oc_session_tree_build(&tree, entries, 0U, "x", NULL) == OC_OK && tree.row_count == 0U,
        "empty roster");
    expect_true(oc_session_tree_build(NULL, entries, 1U, "x", NULL) == OC_INVALID_ARGUMENT,
        "missing tree rejected");
}

static void test_hierarchy(void)
{
    entry(0U, "agent:main:main", NULL, NULL, 0U);
    entry(1U, "agent:main:child", "Kind", "agent:main:main", OC_CHAT_SESSION_SPAWNED);
    entry(2U, "agent:main:subagent:run1", NULL, "agent:main:child", OC_CHAT_SESSION_SPAWNED);
    entry(3U, "agent:main:grand", "Enkel", "agent:main:subagent:run1", OC_CHAT_SESSION_SPAWNED);
    entry(4U, "agent:main:orphan", "Waise", "agent:main:gone", OC_CHAT_SESSION_SPAWNED);
    entry(5U, "agent:main:loose", "Lose", "agent:main:gone", 0U);
    entry(6U, "agent:main:op", "Operator", "main", OC_CHAT_SESSION_OPERATOR);
    expect_true(oc_session_tree_build(&tree, entries, 7U, "agent:main:grand", NULL) == OC_OK, "tree builds");
    expect_true(strcmp(shape(), "g1:s:Main session|g2:s:Kind|g3:s:subagent:run1|g4:s:Enkel|g1:S:Other|g2:s:Lose|g2:s:Operator") == 0,
        "runs remain visible, spawned orphans hide, unspawned orphans and operator roots stay roots");
    expect_true(tree.rows[0].has_children && tree.rows[0].contains_current &&
        tree.rows[1].has_children && tree.rows[1].contains_current &&
        tree.rows[2].has_children && tree.rows[2].contains_current &&
        tree.rows[3].is_current && !tree.rows[3].contains_current && tree.current_row == 3,
        "ancestors of the current session are marked for expansion");
    expect_true(oc_session_tree_build(&tree, entries, 7U, "agent:main:orphan", NULL) == OC_OK &&
        strstr(shape(), "g2:s:Waise") != NULL && tree.current_row >= 0,
        "a current spawned orphan remains reachable");
}

/* childSessions links arrive as parent keys from the decoder. */
static void test_listed_children(void)
{
    entry(0U, "agent:main:main", NULL, NULL, 0U);
    entry(1U, "agent:main:subagent:r", NULL, "agent:main:main", OC_CHAT_SESSION_LISTED_CHILD);
    entry(2U, "agent:main:k", "Gelistet", "agent:main:subagent:r", OC_CHAT_SESSION_LISTED_CHILD);
    entry(3U, "agent:main:op", "Op", "agent:main:main", OC_CHAT_SESSION_LISTED_CHILD | OC_CHAT_SESSION_OPERATOR);
    expect_true(oc_session_tree_build(&tree, entries, 4U, "agent:main:k", NULL) == OC_OK &&
        strcmp(shape(), "g1:s:Main session|g2:s:subagent:r|g3:s:Gelistet|g1:S:Other|g2:s:Op") == 0 &&
        tree.rows[0].contains_current && tree.current_row == 2,
        "listed children and runs nest, and operator roots stay at top level");
}

static void test_sections(void)
{
    entry(0U, "agent:main:main", NULL, NULL, 0U);
    entry(1U, "agent:main:p", "Gepinnt", NULL, OC_CHAT_SESSION_PINNED);
    entry(2U, "agent:main:pc", "Unter Pin", "agent:main:p", 0U);
    entry(3U, "agent:main:w", "Werk", NULL, OC_CHAT_SESSION_CODING);
    entry(4U, "agent:main:g", NULL, NULL, OC_CHAT_SESSION_GROUP_KIND);
    strcpy(entry(5U, "agent:main:z", "Zett", NULL, 0U)->category, "zulu");
    strcpy(entry(6U, "agent:main:a", "Alpha", "agent:main:main", OC_CHAT_SESSION_SPAWNED)->category, "Alpha");
    strcpy(entry(7U, "agent:main:a2", "Alpha2", NULL, 0U)->category, "alpha");
    expect_true(oc_session_tree_build(&tree, entries, 8U, "agent:main:main", NULL) == OC_OK, "sections build");
    expect_true(strcmp(shape(),
        "g1:s:Main session|g1:S:Pinned|g2:s:Gepinnt|g3:s:Unter Pin|"
        "g1:S:Alpha|g2:s:Alpha|g2:s:Alpha2|g1:S:zulu|g2:s:Zett|"
        "g1:S:Groups|g2:s:g|g1:S:Coding|g2:s:Werk") == 0,
        "main is first; macOS section order follows it");
    expect_true(tree.rows[1].has_children && !tree.rows[1].collapsible &&
        tree.rows[2].collapsible && !tree.rows[3].collapsible &&
        tree.rows[4].collapsible && tree.rows[4].kind == OC_SESSION_ROW_SECTION &&
        !tree.rows[9].collapsible, "only category headers and parent sessions fold");
    entry(3U, "agent:main:w", "Werk", NULL, 0U);
    entry(4U, "agent:main:g", NULL, NULL, 0U);
    expect_true(oc_session_tree_build(&tree, entries, 5U, "agent:main:main", NULL) == OC_OK &&
        strcmp(shape(), "g1:s:Main session|g1:S:Pinned|g2:s:Gepinnt|g3:s:Unter Pin|"
            "g1:S:Other|g2:s:Werk|g2:s:g") == 0,
        "ordinary chats stay under the visible Other header");
}

static void test_search_and_limits(void)
{
    unsigned int i;
    entry(0U, "agent:main:main", NULL, NULL, 0U);
    entry(1U, "agent:main:child", "Amiga Plan", "agent:main:main", OC_CHAT_SESSION_SPAWNED);
    entry(2U, "agent:main:other", "Nichts", NULL, 0U);
    entry(3U, "agent:main:subagent:amiga", NULL, "agent:main:main", OC_CHAT_SESSION_SPAWNED);
    expect_true(oc_session_tree_build(&tree, entries, 4U, "agent:main:main", " amiga") == OC_OK &&
        strcmp(shape(), "g1:s:Amiga Plan|g1:s:subagent:amiga") == 0,
        "search lists every matching Mac Sessions row flat");
    expect_true(oc_session_tree_build(&tree, entries, 4U, "agent:main:main", "OTHER") == OC_OK &&
        strcmp(shape(), "g1:s:Nichts") == 0, "search matches keys case-insensitively");
    /* A malformed cycle keeps every row selectable. */
    entry(0U, "agent:main:x", "X", "agent:main:y", 0U);
    entry(1U, "agent:main:y", "Y", "agent:main:x", 0U);
    expect_true(oc_session_tree_build(&tree, entries, 2U, "", NULL) == OC_OK &&
        strcmp(shape(), "g1:S:Other|g2:s:X|g3:s:Y") == 0, "cycle broken at its earliest row");
    entry(0U, "agent:main:self", "Selbst", "agent:main:self", 0U);
    expect_true(oc_session_tree_build(&tree, entries, 1U, "", NULL) == OC_OK &&
        strcmp(shape(), "g1:S:Other|g2:s:Selbst") == 0, "self parent is a root");
    /* A full chain stays within the row and stack bounds. */
    for (i = 0U; i < OC_SESSION_TREE_MAX_SESSIONS + 2U; i++) {
        char key[32];
        char parent[32];
        strcpy(key, "agent:main:n");
        key[12] = (char)('0' + (int)(i / 10U));
        key[13] = (char)('0' + (int)(i % 10U));
        key[14] = '\0';
        strcpy(parent, key);
        parent[13] = (char)('0' + (int)((i - 1U) % 10U));
        parent[12] = (char)('0' + (int)((i - 1U) / 10U));
        entry(i, key, NULL, i == 0U ? NULL : parent, 0U);
    }
    expect_true(oc_session_tree_build(&tree, entries, OC_SESSION_TREE_MAX_SESSIONS + 2U, "", NULL) == OC_OK &&
        tree.row_count == OC_SESSION_TREE_MAX_SESSIONS + 1U &&
        tree.rows[OC_SESSION_TREE_MAX_SESSIONS].generation == OC_SESSION_TREE_MAX_SESSIONS + 1U,
        "deep chain is bounded by the session limit");
}

static void test_mac_sessions_content(void)
{
    entry(0U, "agent:main:main", NULL, NULL, 0U);
    entry(1U, "agent:main:cron:nightly", "Backup", NULL, 0U);
    entry(2U, "agent:main:subagent:run", "Interner Lauf", "agent:main:main",
        OC_CHAT_SESSION_SPAWNED);
    entry(3U, "agent:main:heartbeat", "Heartbeat", NULL, 0U);
    expect_true(oc_session_tree_build(&tree, entries, 4U, "agent:main:main", NULL) == OC_OK &&
        strcmp(shape(), "g1:s:Main session|g2:s:Interner Lauf|g1:S:Other|"
            "g2:s:Automation: Backup|g2:s:Heartbeat") == 0,
        "Mac Sessions content retains automation, internal runs, and named heartbeat sessions");
    expect_true(oc_session_tree_build(&tree, entries, 4U, "agent:main:main", "backup") == OC_OK &&
        strcmp(shape(), "g1:s:Automation: Backup") == 0, "automation is searchable");
}


static oc_session_roster roster;
static oc_chat_session_entry page_rows[OC_SESSION_TREE_MAX_SESSIONS];

static void session_key(char *output, unsigned int number)
{
    char digits[12];
    unsigned int used;
    used = 0U;
    do {
        digits[used++] = (char)('0' + number % 10U);
        number /= 10U;
    } while (number != 0U);
    strcpy(output, "agent:main:s");
    output += strlen(output);
    while (used != 0U) *output++ = digits[--used];
    *output = '\0';
}

static void fill_page(unsigned int first, unsigned int count)
{
    unsigned int i;
    memset(page_rows, 0, sizeof(page_rows));
    for (i = 0U; i < count; i++) {
        session_key(page_rows[i].key, first + i);
        strcpy(page_rows[i].label, page_rows[i].key);
    }
}

static int roster_holds(unsigned int index, unsigned int number)
{
    char key[32];
    session_key(key, number);
    return index < roster.count && strcmp(roster.entries[index].key, key) == 0;
}

static void test_roster_paging(void)
{
    oc_chat_sessions_page facts;
    unsigned int i;
    int unique;
    oc_session_roster_reset(&roster);
    facts.has_more = 1; facts.next_offset = 64UL; facts.total = 135UL;
    fill_page(0U, 64U);
    oc_session_roster_merge(&roster, page_rows, 64U, &facts, 0);
    expect_true(roster.count == 64U && roster.extra == 64U && oc_session_roster_can_load_more(&roster) &&
        roster.next == 64UL && roster.total == 135UL, "first page sets the window");
    /* A later page that overlaps by two rows (the Gateway order moved). */
    facts.has_more = 1; facts.next_offset = 128UL;
    fill_page(62U, 64U);
    oc_session_roster_merge(&roster, page_rows, 64U, &facts, 1);
    expect_true(roster.count == 126U && roster_holds(64U, 64U) && roster_holds(125U, 125U) &&
        roster.next == 128UL, "later page appends without duplicates");
    /* A first-page refresh with a new session on top keeps the later rows. */
    facts.has_more = 1; facts.next_offset = 64UL;
    fill_page(1000U, 1U);
    fill_page(0U, 0U);
    for (i = 0U; i < 64U; i++) {
        if (i == 0U) session_key(page_rows[i].key, 1000U);
        else session_key(page_rows[i].key, i - 1U);
    }
    oc_session_roster_merge(&roster, page_rows, 64U, &facts, 0);
    unique = 1;
    for (i = 1U; i < roster.count && unique; i++) {
        unsigned int j;
        for (j = 0U; j < i; j++)
            if (strcmp(roster.entries[i].key, roster.entries[j].key) == 0) unique = 0;
    }
    expect_true(roster.count == 127U && roster_holds(0U, 1000U) && roster_holds(1U, 0U) &&
        roster_holds(64U, 63U) && roster.extra == 64U && unique,
        "first-page refresh keeps every earlier row once, incl. one pushed off page one");
    expect_true(roster.next == 128UL && roster.more, "refresh keeps the later-page window");
    /* The last page ends "Weitere laden". */
    facts.has_more = 0; facts.next_offset = 0UL;
    fill_page(126U, 9U);
    oc_session_roster_merge(&roster, page_rows, 9U, &facts, 1);
    expect_true(roster.count == 136U && !oc_session_roster_can_load_more(&roster),
        "last page ends loading");
    /* The roster never exceeds the tree limit. */
    oc_session_roster_reset(&roster);
    facts.has_more = 1; facts.next_offset = 64UL; facts.total = 1000UL;
    for (i = 0U; i < 5U; i++) {
        fill_page(i * 64U, 64U);
        oc_session_roster_merge(&roster, page_rows, 64U, &facts, i != 0U);
    }
    expect_true(roster.count == OC_SESSION_TREE_MAX_SESSIONS && !oc_session_roster_can_load_more(&roster),
        "a full roster stops loading");
    fill_page(5000U, 64U);
    oc_session_roster_merge(&roster, page_rows, 64U, &facts, 0);
    expect_true(roster.count == OC_SESSION_TREE_MAX_SESSIONS && roster_holds(0U, 5000U) &&
        roster.extra == 64U, "first-page refresh of a full roster stays bounded");
    facts.has_more = 1; facts.next_offset = 64UL;
    oc_session_roster_reset(&roster);
    fill_page(0U, 64U);
    oc_session_roster_merge(&roster, page_rows, 64U, &facts, 0);
    fill_page(0U, 10U);
    oc_session_roster_merge(&roster, page_rows, 10U, &facts, 0);
    expect_true(roster.count == 10U, "without later pages a first page replaces deleted rows");
    oc_session_roster_reset(&roster);
    expect_true(roster.count == 0U && !oc_session_roster_can_load_more(&roster), "reset empties the roster");
}

int main(void)
{
    test_roster_paging();
    test_titles();
    test_flat_roster();
    test_hierarchy();
    test_listed_children();
    test_sections();
    test_search_and_limits();
    test_mac_sessions_content();
    if (failures != 0U) return 1;
    printf("session tree tests passed\n");
    return 0;
}
