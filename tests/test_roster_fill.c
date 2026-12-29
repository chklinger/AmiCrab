/*
 * #123: the sidebar's automatic pages and the remembered depth per Gateway
 * (oc_roster_fill), the honest "list full" row (oc_sidebar_full_text) and
 * the roster at its OC_SESSION_TREE_MAX_SESSIONS limit.
 *
 * A fake Gateway hands out sessions.list pages of 64 rows in recency
 * order, as the window gets them; the tests play the window's part:
 * merge, ask the fill, post the next page once "idle".
 */
#include <stdio.h>
#include <string.h>

#include "openclaw/oc_roster_fill.h"
#include "openclaw/oc_session_tree.h"
#include "openclaw/oc_sidebar.h"
#include "openclaw/oc_text.h"

static unsigned int failures;

static void expect_true(int condition, const char *name)
{
    if (!condition) {
        printf("FAIL: %s\n", name);
        failures++;
    }
}

/* prefix, the decimal number, suffix (C89: no snprintf). */
static void numbered(char *output, const char *prefix, unsigned int number, const char *suffix)
{
    char digits[12];
    unsigned int n;
    n = 0U;
    do {
        digits[n++] = (char)('0' + (int)(number % 10U));
        number /= 10U;
    } while (number != 0U);
    strcpy(output, prefix);
    output += strlen(output);
    while (n > 0U) *output++ = digits[--n];
    strcpy(output, suffix);
}

/* --- Fake Gateway ---------------------------------------------------------- */

#define GW_MAX 600U

static oc_chat_session_entry gw_rows[GW_MAX];
static unsigned int gw_count;
static oc_chat_session_entry page_rows[OC_ROSTER_FILL_PAGE];
static oc_session_roster roster;
static oc_session_tree tree;
static unsigned long requests;

static void gw_reset(void)
{
    gw_count = 0U;
    requests = 0UL;
}

static void gw_add(const char *key, const char *parent)
{
    oc_chat_session_entry *row;
    row = &gw_rows[gw_count++];
    memset(row, 0, sizeof(*row));
    strcpy(row->key, key);
    strcpy(row->label, key);
    if (parent != NULL) strcpy(row->parent, parent);
}

/* Puts a new session on top (the Gateway lists the most recent first). */
static void gw_push_front(const char *key, const char *parent)
{
    memmove(&gw_rows[1], &gw_rows[0], (size_t)gw_count * sizeof(gw_rows[0]));
    gw_count++;
    memset(&gw_rows[0], 0, sizeof(gw_rows[0]));
    strcpy(gw_rows[0].key, key);
    strcpy(gw_rows[0].label, key);
    if (parent != NULL) strcpy(gw_rows[0].parent, parent);
}

static unsigned int gw_page(unsigned long offset, oc_chat_sessions_page *facts)
{
    unsigned int n;
    requests++;
    n = 0U;
    while (n < OC_ROSTER_FILL_PAGE && offset + n < gw_count) {
        page_rows[n] = gw_rows[offset + n];
        n++;
    }
    facts->has_more = offset + n < gw_count;
    facts->next_offset = facts->has_more ? offset + n : 0UL;
    facts->total = gw_count;
    return n;
}

/*
 * The 1.0.23 report: "AmiCrab Weiterentwicklung" with 60 subchats, all
 * more recent than the other main chats, then `others` further main chats.
 */
static void gw_big_tree(unsigned int subchats, unsigned int others)
{
    unsigned int i;
    char key[64];
    gw_reset();
    gw_add("agent:main:dev", NULL);
    for (i = 0U; i < subchats; i++) {
        numbered(key, "agent:main:dev-sub-", i, "");
        gw_add(key, "agent:main:dev");
    }
    for (i = 0U; i < others; i++) {
        numbered(key, "agent:main:other-", i, "");
        gw_add(key, NULL);
    }
}

/* What the window does with one page: merge, then ask the fill. */
static int window_page(oc_roster_fill *fill, unsigned long offset, int later)
{
    oc_chat_sessions_page facts;
    unsigned int n;
    n = gw_page(offset, &facts);
    oc_session_roster_merge(&roster, page_rows, n, &facts, later);
    return oc_roster_fill_page(fill, &roster, later);
}

/* Start (or another Gateway): first page, then the idle pump posts every
 * page the fill wants. Returns the pages loaded. */
static unsigned int window_start(oc_roster_fill *fill, const char *gateway, unsigned int remembered)
{
    unsigned int pages;
    int want;
    oc_session_roster_reset(&roster);
    oc_roster_fill_reset(fill, gateway, remembered);
    want = window_page(fill, 0UL, 0);
    pages = 1U;
    while (want && oc_session_roster_can_load_more(&roster) && pages < 32U) {
        oc_roster_fill_posted(fill, 1);
        want = window_page(fill, roster.next, 1);
        pages++;
    }
    return pages;
}

/* The user clicks "Weitere laden". */
static void window_click_more(oc_roster_fill *fill)
{
    oc_roster_fill_posted(fill, 0);
    (void)window_page(fill, roster.next, 1);
}

static int roster_has(const char *key)
{
    unsigned int i;
    for (i = 0U; i < roster.count; i++)
        if (strcmp(roster.entries[i].key, key) == 0) return 1;
    return 0;
}

/* A row of the built tree shows key (so the user can click it). */
static int tree_shows(const char *key)
{
    unsigned int i;
    (void)oc_session_tree_build(&tree, roster.entries, roster.count, "agent:main:main", "");
    for (i = 0U; i < tree.row_count; i++) {
        if (tree.rows[i].kind == OC_SESSION_ROW_SESSION &&
            strcmp(roster.entries[tree.rows[i].entry].key, key) == 0)
            return 1;
    }
    return 0;
}

/* --- Store ------------------------------------------------------------------ */

static void test_store(void)
{
    oc_roster_fill_store store;
    oc_roster_fill_store again;
    char text[OC_ROSTER_FILL_STORE_TEXT_CAPACITY];
    char gateway[32];
    size_t length;
    unsigned int i;
    const char *damaged =
        "AmiCrabRoster 1\n"
        "3 amiga.local:18789\n"
        "9 too.deep:1\n"
        "0 zero:1\n"
        "x bad:1\n"
        "2\n"
        "2 two words:1\n"
        "4 amiga.local:18789\n"
        "  2   spaced.host:443  \r\n"
        "1 last:1";
    oc_roster_fill_store_init(&store);
    expect_true(oc_roster_fill_store_get(&store, "x:1") == 1U, "unknown Gateway: one page");
    expect_true(oc_roster_fill_store_put(&store, "amiga.local:18789", 3U) &&
        oc_roster_fill_store_put(&store, "10.0.0.2:18789", 2U), "put two Gateways");
    length = oc_roster_fill_store_format(&store, text, sizeof(text));
    expect_true(length != 0U && strcmp(text,
        "AmiCrabRoster 1\n2 10.0.0.2:18789\n3 amiga.local:18789\n") == 0,
        "format: header, most recent first");
    expect_true(oc_roster_fill_store_parse(&again, text, length) == 2U &&
        oc_roster_fill_store_get(&again, "amiga.local:18789") == 3U &&
        oc_roster_fill_store_get(&again, "10.0.0.2:18789") == 2U &&
        oc_roster_fill_store_get(&again, "10.0.0.2:1878") == 1U, "parse round trip, exact ids");
    expect_true(oc_roster_fill_store_parse(&again, damaged, strlen(damaged)) == 3U &&
        oc_roster_fill_store_get(&again, "amiga.local:18789") == 3U &&
        oc_roster_fill_store_get(&again, "spaced.host:443") == 2U &&
        oc_roster_fill_store_get(&again, "last:1") == 1U &&
        oc_roster_fill_store_get(&again, "too.deep:1") == 1U &&
        oc_roster_fill_store_get(&again, "two") == 1U,
        "damaged lines, out-of-range pages and duplicates are skipped");
    expect_true(oc_roster_fill_store_parse(&again, "AmiCrabRoster 2\n3 a:1\n", 21U) == 0U &&
        oc_roster_fill_store_get(&again, "a:1") == 1U, "another format is not read");
    expect_true(oc_roster_fill_store_parse(&again, "", 0U) == 0U, "empty variable");
    expect_true(!oc_roster_fill_store_put(&store, "a b:1", 2U) &&
        !oc_roster_fill_store_put(&store, "", 2U) &&
        !oc_roster_fill_store_put(&store, "a:1", 0U) &&
        !oc_roster_fill_store_put(&store, "a:1", OC_ROSTER_FILL_MAX_PAGES + 1U),
        "invalid ids and pages are refused");
    {
        char longest[OC_ROSTER_FILL_GATEWAY_CAPACITY + 1U];
        memset(longest, 'h', sizeof(longest) - 1U);
        longest[sizeof(longest) - 1U] = '\0';
        expect_true(!oc_roster_fill_store_put(&store, longest, 2U), "overlong id is refused");
        longest[OC_ROSTER_FILL_GATEWAY_CAPACITY - 1U] = '\0';
        expect_true(oc_roster_fill_store_put(&store, longest, 2U), "longest id fits");
    }
    /* Most recently used first; the oldest falls out. */
    oc_roster_fill_store_init(&store);
    for (i = 0U; i < OC_ROSTER_FILL_GATEWAYS + 1U; i++) {
        numbered(gateway, "gw", i, ":1");
        (void)oc_roster_fill_store_put(&store, gateway, 2U);
    }
    expect_true(store.count == OC_ROSTER_FILL_GATEWAYS &&
        oc_roster_fill_store_get(&store, "gw0:1") == 1U &&
        oc_roster_fill_store_get(&store, "gw1:1") == 2U &&
        strcmp(store.gateway[0], "gw8:1") == 0, "bounded, least recent Gateway dropped");
    (void)oc_roster_fill_store_put(&store, "gw3:1", 4U);
    expect_true(store.count == OC_ROSTER_FILL_GATEWAYS && strcmp(store.gateway[0], "gw3:1") == 0 &&
        oc_roster_fill_store_get(&store, "gw3:1") == 4U && strcmp(store.gateway[1], "gw8:1") == 0,
        "an update moves the Gateway first without duplicating it");
    /* A full store still fits its text buffer. */
    oc_roster_fill_store_init(&store);
    for (i = 0U; i < OC_ROSTER_FILL_GATEWAYS; i++) {
        char id[OC_ROSTER_FILL_GATEWAY_CAPACITY];
        memset(id, 'a' + (int)i, sizeof(id) - 1U);
        id[sizeof(id) - 1U] = '\0';
        (void)oc_roster_fill_store_put(&store, id, OC_ROSTER_FILL_MAX_PAGES);
    }
    length = oc_roster_fill_store_format(&store, text, sizeof(text));
    expect_true(length != 0U && oc_roster_fill_store_parse(&again, text, length) == OC_ROSTER_FILL_GATEWAYS,
        "a full store of longest ids fits and reads back");
    expect_true(oc_roster_fill_store_format(&store, text, 40U) == 0U, "too small a buffer: nothing");
}

/* --- The ticket's tree ------------------------------------------------------ */

static void test_big_tree_reaches_other_main_chats(void)
{
    oc_roster_fill fill;
    unsigned int pages;
    unsigned int i;
    int all;
    char key[64];
    gw_big_tree(60U, 12U);
    /* 1.0.23: only the first page; three other main chats. */
    oc_session_roster_reset(&roster);
    {
        oc_chat_sessions_page facts;
        unsigned int n;
        n = gw_page(0UL, &facts);
        oc_session_roster_merge(&roster, page_rows, n, &facts, 0);
    }
    expect_true(oc_roster_fill_roots(&roster) == 4U && !roster_has("agent:main:other-3"),
        "1.0.23 shape: page one holds the big chat, 60 subchats and 3 other main chats");
    /* Now: a first start without remembered depth loads page two by itself. */
    pages = window_start(&fill, "amiga.local:18789", 1U);
    all = 1;
    for (i = 0U; i < 12U; i++) {
        numbered(key, "agent:main:other-", i, "");
        if (!tree_shows(key)) all = 0;
    }
    expect_true(pages == 2U && requests == 3UL && all && roster.count == 73U,
        "too few main chats: one more page, every other main chat is a row");
    expect_true(tree_shows("agent:main:dev-sub-59") && oc_roster_fill_roots(&roster) == 13U,
        "subchats are still listed (nested), but are not main chats");
    expect_true(!oc_roster_fill_take_save(&fill, NULL, NULL),
        "automatic pages are not remembered as needed");
}

static void test_root_fill_is_bounded(void)
{
    oc_roster_fill fill;
    unsigned int pages;
    /* One main chat with 400 subchats, then main chats nobody can see
     * without loading everything: the fill stops after its two pages. */
    gw_big_tree(400U, 20U);
    pages = window_start(&fill, "a:1", 1U);
    expect_true(pages == OC_ROSTER_FILL_ROOT_PAGES && roster.count == 128U &&
        oc_session_roster_can_load_more(&roster), "no full load just to find main chats");
    /* A big list with enough main chats on page one loads nothing more. */
    gw_reset();
    {
        unsigned int i;
        char key[32];
        for (i = 0U; i < 300U; i++) {
            numbered(key, "agent:main:m", i, "");
            gw_add(key, NULL);
        }
    }
    pages = window_start(&fill, "a:1", 1U);
    expect_true(pages == 1U && requests == 1UL, "enough main chats: one page only");
}

static void test_remembered_depth_survives_restart(void)
{
    oc_roster_fill fill;
    oc_roster_fill_store store;
    const char *gateway;
    unsigned int pages;
    unsigned int depth;
    char text[OC_ROSTER_FILL_STORE_TEXT_CAPACITY];
    size_t length;
    gw_big_tree(150U, 50U);
    oc_roster_fill_store_init(&store);
    pages = window_start(&fill, "amiga.local:18789", oc_roster_fill_store_get(&store, "amiga.local:18789"));
    expect_true(pages == 2U && !roster_has("agent:main:other-30"), "start: two pages");
    /* The user needs an older main chat: clicks "Weitere laden" once. */
    window_click_more(&fill);
    expect_true(roster.count == 192U && roster_has("agent:main:other-30"), "click loads page three");
    expect_true(oc_roster_fill_take_save(&fill, &gateway, &depth) && depth == 3U &&
        strcmp(gateway, "amiga.local:18789") == 0, "a clicked page is remembered for its Gateway");
    expect_true(!oc_roster_fill_take_save(&fill, NULL, NULL), "saved once");
    (void)oc_roster_fill_store_put(&store, gateway, depth);
    length = oc_roster_fill_store_format(&store, text, sizeof(text));
    /* Program restart: the store is read again. */
    oc_roster_fill_store_init(&store);
    (void)oc_roster_fill_store_parse(&store, text, length);
    pages = window_start(&fill, "amiga.local:18789", oc_roster_fill_store_get(&store, "amiga.local:18789"));
    expect_true(pages == 3U && tree_shows("agent:main:other-30"),
        "after a restart the older main chat is a row without clicking");
    /* Refresh, chat switch, reconnect: the first page again, no new pages. */
    requests = 0UL;
    expect_true(!window_page(&fill, 0UL, 0) && roster.count == 192U && requests == 1UL &&
        tree_shows("agent:main:other-30"), "a list refresh keeps the pages and loads no more");
    gw_push_front("agent:main:brand-new", NULL);
    expect_true(!window_page(&fill, 0UL, 0) && roster_has("agent:main:brand-new") &&
        tree_shows("agent:main:other-30") && roster.count == 193U,
        "a new chat on top: nothing vanishes, nothing is loaded by itself");
    /* Another Gateway has its own depth; nothing of the first one. */
    gw_big_tree(10U, 10U);
    pages = window_start(&fill, "10.0.0.2:18789", oc_roster_fill_store_get(&store, "10.0.0.2:18789"));
    expect_true(pages == 1U && !roster_has("agent:main:other-30") && roster.count == 21U,
        "another Gateway: its own depth, no rows of the other");
}

static void test_opened_chat_counts(void)
{
    oc_roster_fill fill;
    unsigned int depth;
    gw_big_tree(60U, 40U);
    (void)window_start(&fill, "a:1", 1U);
    /* Opened from the automatic page two: that page is needed now. */
    oc_roster_fill_opened(&fill, &roster, "agent:main:other-20");
    expect_true(oc_roster_fill_take_save(&fill, NULL, &depth) && depth == 2U,
        "a chat opened from page two remembers two pages");
    oc_roster_fill_opened(&fill, &roster, "agent:main:dev");
    oc_roster_fill_opened(&fill, &roster, "not:listed");
    oc_roster_fill_opened(&fill, &roster, NULL);
    expect_true(!oc_roster_fill_take_save(&fill, NULL, NULL),
        "page one, unknown or missing keys never lower or raise it");
    /* The remembered depth itself is never lowered by a start. */
    (void)window_start(&fill, "a:1", 2U);
    oc_roster_fill_opened(&fill, &roster, "agent:main:dev");
    expect_true(!oc_roster_fill_take_save(&fill, NULL, NULL) && fill.remembered == 2U,
        "opening a page-one chat keeps the remembered depth");
}

static void test_failure_stops(void)
{
    oc_roster_fill fill;
    oc_chat_sessions_page facts;
    unsigned int n;
    gw_big_tree(200U, 40U);
    oc_session_roster_reset(&roster);
    oc_roster_fill_reset(&fill, "a:1", 4U);
    n = gw_page(0UL, &facts);
    oc_session_roster_merge(&roster, page_rows, n, &facts, 0);
    expect_true(oc_roster_fill_page(&fill, &roster, 0), "depth four wants page two");
    /* Slow line or no memory: the page fails. */
    oc_roster_fill_posted(&fill, 1);
    oc_roster_fill_failed(&fill);
    expect_true(!oc_roster_fill_page(&fill, &roster, 0) && !fill.armed && !fill.auto_pending,
        "after a failed page nothing more is asked for by itself");
    window_click_more(&fill);
    expect_true(roster.count == 128U && oc_roster_fill_take_save(&fill, NULL, NULL) == 0 &&
        fill.needed == 4U, "the user can still load; the depth is not lowered");
    /* Reset arguments out of range are clamped. */
    oc_roster_fill_reset(&fill, "a:1", 0U);
    expect_true(fill.remembered == 1U, "zero becomes one page");
    oc_roster_fill_reset(&fill, "a:1", 99U);
    expect_true(fill.remembered == OC_ROSTER_FILL_MAX_PAGES, "too deep becomes the maximum");
    oc_roster_fill_reset(&fill, NULL, 2U);
    fill.dirty = 1;
    expect_true(!oc_roster_fill_take_save(&fill, NULL, NULL), "no Gateway: nothing is saved");
    expect_true(!oc_roster_fill_page(NULL, &roster, 0) && !oc_roster_fill_page(&fill, NULL, 0) &&
        oc_roster_fill_roots(NULL) == 0U, "NULL arguments");
}

/* --- 256 rows --------------------------------------------------------------- */

static void test_full_list_is_reported(void)
{
    oc_roster_fill fill;
    char text[OC_SESSION_TREE_TITLE_CAPACITY];
    unsigned int pages;
    unsigned int i;
    char key[32];
    gw_reset();
    for (i = 0U; i < 400U; i++) {
        numbered(key, "agent:main:m", i, "");
        gw_add(key, NULL);
    }
    pages = window_start(&fill, "a:1", OC_ROSTER_FILL_MAX_PAGES);
    expect_true(pages == OC_ROSTER_FILL_MAX_PAGES && roster.count == OC_SESSION_TREE_MAX_SESSIONS &&
        !oc_session_roster_can_load_more(&roster) && requests == 4UL,
        "the maximum depth fills the list and stops");
    expect_true(!oc_sidebar_more_text(&roster, text, sizeof(text)) &&
        oc_sidebar_full_text(&roster, text, sizeof(text)) &&
        strcmp(text, "List full: 256 of 400 chats") == 0, "the full list says so with numbers");
    expect_true(!tree_shows("agent:main:m300"), "older chats really are not rows");
    /* New chats on top push the oldest loaded rows out: reported, and the
     * reload position moves back so none of them is skipped later. */
    for (i = 0U; i < 10U; i++) {
        numbered(key, "agent:main:new", i, "");
        gw_push_front(key, NULL);
    }
    expect_true(!window_page(&fill, 0UL, 0) && roster.count == OC_SESSION_TREE_MAX_SESSIONS &&
        roster.dropped && roster.more && roster_has("agent:main:new9") &&
        roster_has("agent:main:m245") && !roster_has("agent:main:m246") && roster.next == 246UL,
        "a refresh of a full list cuts at the end, reports it and keeps the reload position");
    expect_true(oc_sidebar_full_text(&roster, text, sizeof(text)) &&
        strcmp(text, "List full: 256 of 410 chats") == 0, "still reported after the refresh");
    /* Room again (archived chats): "Weitere laden" continues at the cut. */
    for (i = 0U; i < 20U; i++) {
        numbered(key, "agent:main:m", i, "");
        (void)oc_session_roster_remove(&roster, key);
    }
    expect_true(oc_session_roster_can_load_more(&roster) && !oc_sidebar_full_text(&roster, text, sizeof(text)) &&
        oc_sidebar_more_text(&roster, text, sizeof(text)), "room again: the load row is back");
    window_click_more(&fill);
    expect_true(roster_has("agent:main:m246") && roster_has("agent:main:m255") &&
        roster.count == OC_SESSION_TREE_MAX_SESSIONS, "the cut rows come back first, none skipped");
}

static void test_later_page_partly_fits(void)
{
    oc_chat_sessions_page facts;
    unsigned int n;
    unsigned int i;
    char key[32];
    char text[OC_SESSION_TREE_TITLE_CAPACITY];
    gw_reset();
    for (i = 0U; i < 300U; i++) {
        numbered(key, "k", i, "");
        gw_add(key, NULL);
    }
    oc_session_roster_reset(&roster);
    n = gw_page(0UL, &facts);
    oc_session_roster_merge(&roster, page_rows, n, &facts, 0);
    /* 64 + 64 + 64 + 40 rows, then a page of which only 24 fit. */
    n = gw_page(64UL, &facts);
    oc_session_roster_merge(&roster, page_rows, n, &facts, 1);
    n = gw_page(128UL, &facts);
    oc_session_roster_merge(&roster, page_rows, n, &facts, 1);
    n = gw_page(192UL, &facts);
    oc_session_roster_merge(&roster, page_rows, 40U, &facts, 1);
    /* The fake Gateway's next would be 256: re-ask from 232. */
    facts.next_offset = 232UL;
    roster.next = 232UL;
    n = gw_page(232UL, &facts);
    oc_session_roster_merge(&roster, page_rows, n, &facts, 1);
    expect_true(roster.count == OC_SESSION_TREE_MAX_SESSIONS && roster.dropped &&
        roster.next == 256UL && roster_has("k255") && !roster_has("k256"),
        "a partly fitting page keeps the offset of its first row that did not fit");
    expect_true(oc_sidebar_full_text(&roster, text, sizeof(text)) &&
        strcmp(text, "List full: 256 of 300 chats") == 0, "and is reported");
    /* Without a total: a short text. */
    roster.total = 0UL;
    expect_true(oc_sidebar_full_text(&roster, text, sizeof(text)) &&
        strcmp(text, "List full: 256 chats") == 0, "no total: count only");
    /* The last page that fits exactly is not "full". */
    gw_reset();
    for (i = 0U; i < 256U; i++) {
        numbered(key, "k", i, "");
        gw_add(key, NULL);
    }
    oc_session_roster_reset(&roster);
    for (i = 0U; i < 4U; i++) {
        n = gw_page((unsigned long)i * 64UL, &facts);
        oc_session_roster_merge(&roster, page_rows, n, &facts, i != 0U);
    }
    expect_true(roster.count == 256U && !roster.more && !oc_session_roster_full(&roster) &&
        !oc_sidebar_full_text(&roster, text, sizeof(text)), "exactly 256 chats: complete, not full");
}

static void test_refresh_dedups_before_cutting(void)
{
    oc_roster_fill fill;
    unsigned int i;
    char key[32];
    gw_reset();
    for (i = 0U; i < 256U; i++) {
        numbered(key, "k", i, "");
        gw_add(key, NULL);
    }
    (void)window_start(&fill, "a:1", OC_ROSTER_FILL_MAX_PAGES);
    /* The same Gateway again, one chat moved from row 200 to the top. */
    memmove(&gw_rows[1], &gw_rows[0], 200U * sizeof(gw_rows[0]));
    memset(&gw_rows[0], 0, sizeof(gw_rows[0]));
    strcpy(gw_rows[0].key, "k200");
    strcpy(gw_rows[0].label, "k200");
    expect_true(!window_page(&fill, 0UL, 0) && roster.count == 256U && !roster.dropped &&
        roster_has("k255") && !roster.more, "a moved chat is not counted twice; nothing is cut");
}

int main(void)
{
    test_store();
    test_big_tree_reaches_other_main_chats();
    test_root_fill_is_bounded();
    test_remembered_depth_survives_restart();
    test_opened_chat_counts();
    test_failure_stops();
    test_full_list_is_reported();
    test_later_page_partly_fits();
    test_refresh_dedups_before_cutting();
    if (failures != 0U) return 1;
    printf("roster fill tests passed\n");
    return 0;
}
