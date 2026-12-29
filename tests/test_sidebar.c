#include <stdio.h>
#include <string.h>

#include "openclaw/oc_sidebar.h"
#include "openclaw/oc_text.h"

/*
 * Characterization of the session sidebar's rules as view_roster,
 * merge_sessions, archive_done, current_title, roster_row,
 * main_session_key, the RENAME branch of job_observer, row_mode_id,
 * find_mode, remember_mode, rebuild_tree_rows, tree_row_height,
 * draw_activity_glyph and tree_render_hook in src/openclaw_app.c decided
 * them inline up to 0.9.18: which list a result joins, staleness and the
 * archive's loading state, the targets of archive/restore results,
 * disclosure memory with its oldest-first eviction, row flags and texts,
 * the row height, and where the activity symbol and the name are drawn.
 *
 * The row marks (oc_sidebar_marks) characterize how unread_event,
 * unread_page_shown, activity_sync/activity_waiting_changed, activity_arm,
 * activity_check, activity_check_done, activity_event, activity_link_lost,
 * the title watch calls and follow_connection's reset coordinated
 * oc_chat_unread, oc_chat_activity and oc_chat_title inline.
 */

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

static oc_sidebar_lists lists;
static oc_session_roster archive_storage;
static oc_session_tree tree;
static oc_sidebar_modes modes;
static oc_chat_session_entry page[4];

static void entry(oc_chat_session_entry *row, const char *key, const char *parent, unsigned int flags)
{
    memset(row, 0, sizeof(*row));
    strcpy(row->key, key);
    strcpy(row->parent, parent);
    row->flags = flags;
}

static void test_lists(void)
{
    oc_chat_sessions_page facts;
    memset(&facts, 0, sizeof(facts));
    oc_sidebar_lists_init(&lists);
    CHECK(oc_sidebar_roster(&lists, OC_SIDEBAR_ACTIVE) == &lists.active);
    CHECK(oc_sidebar_roster(&lists, OC_SIDEBAR_ARCHIVE) == NULL);
    CHECK(lists.active.count == 0U && !lists.stale[0] && !lists.stale[1]);
    entry(&page[0], "agent:main:main", "", OC_CHAT_SESSION_MAIN);
    entry(&page[1], "agent:main:a", "", 0U);
    /* The archive was never opened: an archive result is dropped. */
    CHECK(!oc_sidebar_merge(&lists, OC_SIDEBAR_ARCHIVE, page, 2U, &facts, 0));
    CHECK(!lists.archive_loaded);
    /* A first page makes its list fresh. */
    lists.stale[OC_SIDEBAR_ACTIVE] = 1;
    CHECK(oc_sidebar_merge(&lists, OC_SIDEBAR_ACTIVE, page, 2U, &facts, 0));
    CHECK(lists.active.count == 2U && !lists.stale[OC_SIDEBAR_ACTIVE]);
    /* A later page does not. */
    lists.stale[OC_SIDEBAR_ACTIVE] = 1;
    entry(&page[2], "agent:main:b", "", 0U);
    CHECK(oc_sidebar_merge(&lists, OC_SIDEBAR_ACTIVE, page + 2, 1U, &facts, 1));
    CHECK(lists.active.count == 3U && lists.stale[OC_SIDEBAR_ACTIVE]);
    /* Opening the archive: empty, not loaded, stale. */
    archive_storage.count = 7U;
    lists.archive_failed = 1;
    oc_sidebar_archive_opened(&lists, &archive_storage);
    CHECK(oc_sidebar_roster(&lists, OC_SIDEBAR_ARCHIVE) == &archive_storage);
    CHECK(archive_storage.count == 0U && !lists.archive_loaded && !lists.archive_failed);
    CHECK(lists.stale[OC_SIDEBAR_ARCHIVE]);
    /* Any archive page (also a later one) loads it and clears a failure. */
    lists.archive_failed = 1;
    entry(&page[3], "agent:main:old", "", 0U);
    CHECK(oc_sidebar_merge(&lists, OC_SIDEBAR_ARCHIVE, page + 3, 1U, &facts, 1));
    CHECK(lists.archive_loaded && !lists.archive_failed && lists.stale[OC_SIDEBAR_ARCHIVE]);
    CHECK(oc_sidebar_merge(&lists, OC_SIDEBAR_ARCHIVE, page + 3, 1U, &facts, 0));
    CHECK(!lists.stale[OC_SIDEBAR_ARCHIVE] && archive_storage.count == 1U);
    /* Active and archived rows never mix. */
    CHECK(lists.active.count == 3U);
    oc_sidebar_archive_unavailable(&lists);
    CHECK(lists.archive_loaded && lists.archive_failed && lists.stale[OC_SIDEBAR_ARCHIVE]);
    /* Another Gateway: both lists forget their rows; the active list's
     * staleness is left alone, an opened archive starts over. */
    lists.stale[OC_SIDEBAR_ARCHIVE] = 0;
    lists.stale[OC_SIDEBAR_ACTIVE] = 1;
    CHECK(oc_sidebar_forget(&lists));
    CHECK(lists.active.count == 0U && archive_storage.count == 0U && lists.stale[OC_SIDEBAR_ACTIVE]);
    lists.stale[OC_SIDEBAR_ACTIVE] = 0;
    CHECK(oc_sidebar_forget(&lists) && !lists.stale[OC_SIDEBAR_ACTIVE]);
    CHECK(!lists.archive_loaded && !lists.archive_failed && lists.stale[OC_SIDEBAR_ARCHIVE]);
    CHECK(oc_sidebar_merge(&lists, OC_SIDEBAR_ACTIVE, page, 3U, &facts, 0));
    CHECK(oc_sidebar_merge(&lists, OC_SIDEBAR_ARCHIVE, page + 3, 1U, &facts, 0));
    lists.archive = NULL;
    CHECK(!oc_sidebar_forget(&lists));
    CHECK(lists.active.count == 0U);
    lists.archive = &archive_storage;
    CHECK(oc_sidebar_merge(&lists, OC_SIDEBAR_ACTIVE, page, 3U, &facts, 0));
}

static void test_patched(void)
{
    /* Archived and confirmed, list reloaded: the row left the active list,
     * the archive gained it. */
    lists.stale[0] = 0;
    lists.stale[1] = 0;
    CHECK(oc_sidebar_patched(&lists, "agent:main:a", 1, 1, 1) == OC_SIDEBAR_ACTIVE);
    CHECK(oc_sidebar_find(&lists.active, "agent:main:a") == NULL && lists.active.count == 2U);
    CHECK(!lists.stale[OC_SIDEBAR_ACTIVE] && lists.stale[OC_SIDEBAR_ARCHIVE]);
    /* ... but the reload failed: the source is stale too. */
    lists.stale[0] = 0;
    lists.stale[1] = 0;
    CHECK(oc_sidebar_patched(&lists, "agent:main:b", 1, 1, 0) == OC_SIDEBAR_ACTIVE);
    CHECK(lists.active.count == 1U && lists.stale[0] && lists.stale[1]);
    /* Not confirmed (refused, failed, cancelled): nothing leaves a list,
     * the source is stale. */
    lists.stale[0] = 0;
    lists.stale[1] = 0;
    CHECK(oc_sidebar_patched(&lists, "agent:main:main", 1, 0, 1) == OC_SIDEBAR_ACTIVE);
    CHECK(lists.active.count == 1U && lists.stale[0] && !lists.stale[1]);
    /* A restore works on the archive. */
    lists.stale[0] = 0;
    lists.stale[1] = 0;
    CHECK(oc_sidebar_patched(&lists, "agent:main:old", 0, 1, 1) == OC_SIDEBAR_ARCHIVE);
    CHECK(archive_storage.count == 0U && lists.stale[0] && !lists.stale[1]);
    CHECK(oc_sidebar_patched(&lists, "agent:main:old", 0, 0, 1) == OC_SIDEBAR_ARCHIVE);
    CHECK(lists.stale[1]);
    /* A confirmed restore without an opened archive is harmless. */
    lists.archive = NULL;
    CHECK(oc_sidebar_patched(&lists, "x", 0, 1, 1) == OC_SIDEBAR_ARCHIVE);
    CHECK(lists.stale[0]);
}

static void test_rows_of_roster(void)
{
    oc_session_roster roster;
    char text[OC_SESSION_TREE_TITLE_CAPACITY];
    char key[OC_CHAT_SESSION_CAPACITY];
    oc_session_roster_reset(&roster);
    /* No main row: "main". */
    oc_sidebar_main_key(&roster, key, sizeof(key));
    CHECK(strcmp(key, "main") == 0);
    entry(&roster.entries[0], "agent:x:chat", "", 0U);
    entry(&roster.entries[1], "agent:x:main", "", 0U);
    entry(&roster.entries[2], "flagged", "", OC_CHAT_SESSION_MAIN);
    roster.count = 3U;
    /* The first main row in roster order, by key or flag. */
    oc_sidebar_main_key(&roster, key, sizeof(key));
    CHECK(strcmp(key, "agent:x:main") == 0);
    entry(&roster.entries[0], "flagged-first", "", OC_CHAT_SESSION_MAIN);
    oc_sidebar_main_key(&roster, key, sizeof(key));
    CHECK(strcmp(key, "flagged-first") == 0);
    oc_sidebar_main_key(&roster, key, 5U);
    CHECK(strcmp(key, "flag") == 0);
    /* Keys compare like the sidebar ("main" = "agent:main:main"). */
    entry(&roster.entries[0], "agent:main:main", "", 0U);
    CHECK(oc_sidebar_find(&roster, "main") == &roster.entries[0]);
    CHECK(oc_sidebar_find(&roster, "nope") == NULL);
    /* Local rename after a confirmed patch without a reloaded list. */
    CHECK(oc_sidebar_rename_local(&roster, "agent:x:main", "Neu"));
    CHECK(strcmp(roster.entries[1].label, "Neu") == 0);
    CHECK((roster.entries[1].flags & OC_CHAT_SESSION_TITLED) != 0U);
    CHECK(!oc_sidebar_rename_local(&roster, "nope", "X"));
    /* Title: the row's display title, else derived from the key. */
    oc_sidebar_title(&roster, "agent:x:main", text, sizeof(text));
    CHECK(strcmp(text, "Neu") == 0);
    {
        char derived[OC_SESSION_TREE_TITLE_CAPACITY];
        oc_session_key_title("agent:x:unknown", derived, sizeof(derived));
        oc_sidebar_title(&roster, "agent:x:unknown", text, sizeof(text));
        CHECK(strcmp(text, derived) == 0);
    }
}

static void test_modes(void)
{
    unsigned int i;
    char id[32];
    oc_sidebar_modes_init(&modes);
    CHECK(oc_sidebar_mode_find(&modes, "a") == -1);
    oc_sidebar_mode_remember(&modes, "a", 1);
    oc_sidebar_mode_remember(&modes, "b", 0);
    CHECK(modes.count == 2U && oc_sidebar_mode_find(&modes, "b") == 1);
    CHECK(modes.expanded[0] == 1U && modes.expanded[1] == 0U);
    /* An existing choice is updated in place. */
    oc_sidebar_mode_remember(&modes, "a", 0);
    CHECK(modes.count == 2U && modes.expanded[0] == 0U);
    oc_sidebar_mode_remember(&modes, "a", 7);
    CHECK(modes.expanded[0] == 1U);
    /* Full: the oldest choice is forgotten, the rest keep their order. */
    for (i = 2U; i < OC_SIDEBAR_MODES; i++) {
        id[0] = 'k';
        id[1] = (char)('0' + (int)(i / 10U));
        id[2] = (char)('0' + (int)(i % 10U));
        id[3] = '\0';
        if (i < 10U) {
            id[1] = id[2];
            id[2] = '\0';
        }
        oc_sidebar_mode_remember(&modes, id, (int)(i & 1U));
    }
    CHECK(modes.count == OC_SIDEBAR_MODES);
    oc_sidebar_mode_remember(&modes, "new", 1);
    CHECK(modes.count == OC_SIDEBAR_MODES);
    CHECK(oc_sidebar_mode_find(&modes, "a") == -1);
    CHECK(oc_sidebar_mode_find(&modes, "b") == 0 && modes.expanded[0] == 0U);
    CHECK(oc_sidebar_mode_find(&modes, "k95") == 94 && modes.expanded[94] == 1U);
    CHECK(oc_sidebar_mode_find(&modes, "new") == 95 && modes.expanded[95] == 1U);
}

static void test_tree_rows(void)
{
    oc_session_roster roster;
    char buffer[OC_CHAT_SESSION_CAPACITY];
    int parent_row;
    int child_row;
    unsigned int row;
    oc_session_roster_reset(&roster);
    entry(&roster.entries[0], "agent:main:main", "", OC_CHAT_SESSION_MAIN);
    entry(&roster.entries[1], "agent:main:p", "", 0U);
    entry(&roster.entries[2], "agent:main:c", "agent:main:p", 0U);
    roster.count = 3U;
    CHECK(oc_session_tree_build(&tree, roster.entries, roster.count, "agent:main:c", "") == OC_OK);
    parent_row = -1;
    child_row = -1;
    for (row = 0U; row < tree.row_count; row++) {
        if (tree.rows[row].kind != OC_SESSION_ROW_SESSION) continue;
        if (tree.rows[row].entry == 1U) parent_row = (int)row;
        if (tree.rows[row].entry == 2U) child_row = (int)row;
    }
    CHECK(parent_row >= 0 && child_row >= 0);
    if (parent_row < 0 || child_row < 0) return;
    /* A session's choice is remembered under its key. */
    CHECK(strcmp(oc_sidebar_row_mode_id(&tree, &roster, (unsigned int)parent_row, buffer,
        sizeof(buffer)), "agent:main:p") == 0);
    oc_sidebar_modes_init(&modes);
    /* Leads to the current chat: unfolded until the user folds it. */
    CHECK(tree.rows[parent_row].contains_current);
    CHECK(oc_sidebar_row_expanded(&modes, &tree, &roster, (unsigned int)parent_row));
    oc_sidebar_mode_remember(&modes, "agent:main:p", 0);
    CHECK(!oc_sidebar_row_expanded(&modes, &tree, &roster, (unsigned int)parent_row));
    /* No children: never unfolded, whatever was remembered. */
    oc_sidebar_mode_remember(&modes, "agent:main:c", 1);
    CHECK(!oc_sidebar_row_expanded(&modes, &tree, &roster, (unsigned int)child_row));
    CHECK(oc_sidebar_row_flags(&tree.rows[parent_row], 1) ==
        (OC_SIDEBAR_ROW_HAS_CHILDREN | OC_SIDEBAR_ROW_SHOW_CHILDREN));
    CHECK(oc_sidebar_row_flags(&tree.rows[parent_row], 0) == OC_SIDEBAR_ROW_HAS_CHILDREN);
    CHECK(oc_sidebar_row_flags(&tree.rows[child_row], 1) == 0U);
    /* Sections: remembered as "\001" + title; unfolded by default. */
    tree.rows[0].kind = OC_SESSION_ROW_SECTION;
    strcpy(tree.rows[0].title, "Pinned");
    tree.rows[0].has_children = 1;
    tree.rows[0].collapsible = 0;
    tree.rows[0].contains_current = 0;
    CHECK(strcmp(oc_sidebar_row_mode_id(&tree, &roster, 0U, buffer, sizeof(buffer)), "\001Pinned") == 0);
    CHECK(strcmp(oc_sidebar_row_mode_id(&tree, &roster, 0U, buffer, 4U), "\001Pi") == 0);
    CHECK(oc_sidebar_row_expanded(&modes, &tree, &roster, 0U));
    oc_sidebar_mode_remember(&modes, "\001Pinned", 0);
    CHECK(!oc_sidebar_row_expanded(&modes, &tree, &roster, 0U));
    /* A fixed header is read-only, a category header is selectable. */
    CHECK(oc_sidebar_row_flags(&tree.rows[0], 0) ==
        (OC_SIDEBAR_ROW_HAS_CHILDREN | OC_SIDEBAR_ROW_READ_ONLY));
    tree.rows[0].collapsible = 1;
    CHECK(oc_sidebar_row_flags(&tree.rows[0], 1) ==
        (OC_SIDEBAR_ROW_HAS_CHILDREN | OC_SIDEBAR_ROW_SHOW_CHILDREN));
    tree.rows[0].has_children = 0;
    tree.rows[0].collapsible = 0;
    CHECK(oc_sidebar_row_flags(&tree.rows[0], 1) == OC_SIDEBAR_ROW_READ_ONLY);
}

/* #30: a fold made before a roster merge belongs to the row's own session,
 * not to the one the merge moved into the row's entry slot. */
static void test_modes_after_reorder(void)
{
    static oc_session_roster roster;
    static oc_sidebar_row_id ids[OC_SESSION_TREE_MAX_ROWS];
    oc_chat_session_entry swap;
    char buffer[OC_CHAT_SESSION_CAPACITY];
    const char *id;
    int p_row;
    unsigned int row;
    oc_session_roster_reset(&roster);
    entry(&roster.entries[0], "agent:main:main", "", OC_CHAT_SESSION_MAIN);
    entry(&roster.entries[1], "agent:main:p", "", 0U);
    entry(&roster.entries[2], "agent:main:c", "agent:main:p", 0U);
    entry(&roster.entries[3], "agent:main:q", "", 0U);
    entry(&roster.entries[4], "agent:main:d", "agent:main:q", 0U);
    roster.count = 5U;
    CHECK(oc_session_tree_build(&tree, roster.entries, roster.count, "agent:main:c", "") == OC_OK);
    oc_sidebar_modes_init(&modes);
    p_row = -1;
    for (row = 0U; row < tree.row_count; row++) {
        oc_sidebar_row_id_of(&tree, &roster, row, &ids[row]);
        if (tree.rows[row].kind == OC_SESSION_ROW_SESSION && tree.rows[row].entry == 1U)
            p_row = (int)row;
    }
    CHECK(p_row >= 0);
    if (p_row < 0) return;
    CHECK(tree.rows[p_row].has_children && oc_sidebar_row_expanded(&modes, &tree, &roster,
        (unsigned int)p_row));
    /* The Gateway sorts by activity: p and q trade places in the roster
     * while the old rows are still shown. */
    swap = roster.entries[1];
    roster.entries[1] = roster.entries[3];
    roster.entries[3] = swap;
    swap = roster.entries[2];
    roster.entries[2] = roster.entries[4];
    roster.entries[4] = swap;
    /* The old way names the other session ... */
    CHECK(strcmp(oc_sidebar_row_mode_id(&tree, &roster, (unsigned int)p_row, buffer,
        sizeof(buffer)), "agent:main:q") == 0);
    /* ... the kept identity the row's own. The user folded p. */
    id = oc_sidebar_row_mode_id_kept(&tree, &roster, (unsigned int)p_row, &ids[p_row], buffer,
        sizeof(buffer));
    CHECK(id != NULL && strcmp(id, "agent:main:p") == 0);
    if (id != NULL) oc_sidebar_mode_remember(&modes, id, 0);
    CHECK(oc_sidebar_mode_find(&modes, "agent:main:q") < 0);
    /* Rebuilt from the merged roster: p stays folded, q has its default. */
    CHECK(oc_session_tree_build(&tree, roster.entries, roster.count, "agent:main:c", "") == OC_OK);
    for (row = 0U; row < tree.row_count; row++) {
        const char *key;
        if (tree.rows[row].kind != OC_SESSION_ROW_SESSION) continue;
        key = roster.entries[tree.rows[row].entry].key;
        if (strcmp(key, "agent:main:p") == 0)
            CHECK(!oc_sidebar_row_expanded(&modes, &tree, &roster, row));
        if (strcmp(key, "agent:main:q") == 0)
            CHECK(!oc_sidebar_row_expanded(&modes, &tree, &roster, row) &&
                oc_sidebar_mode_find(&modes, key) < 0);
    }
    /* A session that left the roster keeps no choice; sections by title. */
    for (row = 0U; row < tree.row_count; row++) oc_sidebar_row_id_of(&tree, &roster, row, &ids[row]);
    for (row = 0U; row < tree.row_count; row++)
        if (tree.rows[row].kind == OC_SESSION_ROW_SESSION &&
            strcmp(roster.entries[tree.rows[row].entry].key, "agent:main:q") == 0)
            p_row = (int)row;
    CHECK(oc_session_roster_remove(&roster, "agent:main:q"));
    CHECK(oc_sidebar_row_mode_id_kept(&tree, &roster, (unsigned int)p_row, &ids[p_row], buffer,
        sizeof(buffer)) == NULL);
    oc_session_roster_reset(&roster);
    CHECK(oc_sidebar_row_mode_id_kept(&tree, &roster, (unsigned int)p_row, &ids[p_row], buffer,
        sizeof(buffer)) == NULL);
    tree.rows[0].kind = OC_SESSION_ROW_SECTION;
    strcpy(tree.rows[0].title, "Pinned");
    CHECK(strcmp(oc_sidebar_row_mode_id_kept(&tree, &roster, 0U, &ids[0], buffer, sizeof(buffer)),
        "\001Pinned") == 0);
}

static void test_texts(void)
{
    oc_session_row item;
    oc_session_roster roster;
    char text[OC_SESSION_TREE_TITLE_CAPACITY];
    char expected[OC_SESSION_TREE_TITLE_CAPACITY];
    memset(&item, 0, sizeof(item));
    strcpy(item.title, "Gr\xC3\xBC\xC3\x9F" "e");
    oc_sidebar_row_text(&item, text, sizeof(text));
    CHECK(strcmp(text, "Gr\xFC\xDF" "e") == 0);
    /* Too long for the buffer: "?" rather than a cut title. */
    oc_sidebar_row_text(&item, text, 3U);
    CHECK(strcmp(text, "?") == 0);
    CHECK(oc_sidebar_archive_note(1, 1, "x") == MSG_ARCHIVE_UNAVAILABLE);
    CHECK(oc_sidebar_archive_note(1, 0, "") == MSG_ARCHIVE_UNAVAILABLE);
    CHECK(oc_sidebar_archive_note(0, 0, "x") == MSG_LOADING_ARCHIVE);
    CHECK(oc_sidebar_archive_note(0, 1, "x") == MSG_ARCHIVE_NO_MATCH);
    CHECK(oc_sidebar_archive_note(0, 1, "") == MSG_ARCHIVE_EMPTY);
    oc_session_roster_reset(&roster);
    CHECK(!oc_sidebar_more_text(NULL, text, sizeof(text)));
    CHECK(!oc_sidebar_more_text(&roster, text, sizeof(text)));
    roster.more = 1;
    roster.count = 64U;
    roster.total = 0UL;
    CHECK(oc_sidebar_more_text(&roster, text, sizeof(text)));
    CHECK(strcmp(text, oc_text(MSG_MORE)) == 0);
    /* The total only counts when it is above what is loaded. */
    roster.total = 64UL;
    CHECK(oc_sidebar_more_text(&roster, text, sizeof(text)) && strcmp(text, oc_text(MSG_MORE)) == 0);
    roster.total = 300UL;
    CHECK(oc_sidebar_more_text(&roster, text, sizeof(text)));
    (void)oc_text_format(expected, sizeof(expected), MSG_MORE_COUNT, "64", "300");
    CHECK(strcmp(text, expected) == 0);
    /* A full roster has no more row. */
    roster.count = OC_SESSION_TREE_MAX_SESSIONS;
    CHECK(!oc_sidebar_more_text(&roster, text, sizeof(text)));
}

static void test_painting(void)
{
    oc_sidebar_box box;
    oc_sidebar_place place;
    int row;
    int column;
    int from;
    int to;
    CHECK(oc_sidebar_row_height(0U, 0U, 0U, 0U) == 8U);
    CHECK(oc_sidebar_row_height(11U, 0U, 0U, 0U) == 11U);
    CHECK(oc_sidebar_row_height(11U, 15U, 13U, 0U) == 15U);
    CHECK(oc_sidebar_row_height(8U, 8U, 16U, 0U) == 16U);
    CHECK(oc_sidebar_row_height(8U, 8U, 8U, 18U) == 18U);
    CHECK(oc_sidebar_row_height(6U, 5U, 4U, 3U) == 8U);
    box.min_x = 20;
    box.min_y = 10;
    box.max_x = 119;
    box.max_y = 25;
    oc_sidebar_place_row(&box, 0, &place);
    CHECK(place.text_x == 20 && place.text_width == 100);
    oc_sidebar_place_row(&box, 1, &place);
    CHECK(place.glyph_x == 20 && place.glyph_y == 14);
    CHECK(place.text_x == 31 && place.text_width == 89);
    CHECK(oc_sidebar_text_top(&box, 8) == 14);
    CHECK(oc_sidebar_text_top(&box, 15) == 10);
    CHECK(oc_sidebar_text_top(&box, 16) == 10);
    CHECK(oc_sidebar_text_top(&box, 20) == 10);
    /* A row lower than the symbol: the symbol starts at the top. */
    box.max_y = 14;
    oc_sidebar_place_row(&box, 1, &place);
    CHECK(place.glyph_y == 10);
    /* Too narrow for the name: width 0, never negative. */
    box.max_x = 27;
    oc_sidebar_place_row(&box, 1, &place);
    CHECK(place.text_width == 0);
    /* The spans rebuild the symbol exactly. */
    for (row = 0; row < OC_SIDEBAR_GLYPH_H; row++) {
        unsigned int bits;
        bits = 0U;
        column = 0;
        while (oc_sidebar_glyph_span(row, &column, 0, 100, &from, &to)) {
            int x;
            for (x = from; x <= to; x++) bits |= 0x40U >> x;
        }
        CHECK(bits == (unsigned int)(row == 0 || row == 6 ? 0x7F : row == 1 ? 0x22 : row == 2 ? 0x1C
            : row == 3 ? 0x08 : row == 4 ? 0x14 : 0x2A));
    }
    /* Clipped on the right: the full row is cut, later runs vanish. */
    column = 0;
    CHECK(oc_sidebar_glyph_span(0, &column, 10, 13, &from, &to) && from == 10 && to == 13);
    CHECK(!oc_sidebar_glyph_span(0, &column, 10, 13, &from, &to));
    column = 0;
    CHECK(oc_sidebar_glyph_span(1, &column, 10, 13, &from, &to) && from == 11 && to == 11);
    CHECK(!oc_sidebar_glyph_span(1, &column, 10, 13, &from, &to));
    column = 0;
    CHECK(!oc_sidebar_glyph_span(3, &column, 10, 12, &from, &to));
    /* Outside the symbol: nothing. */
    column = 0;
    CHECK(!oc_sidebar_glyph_span(7, &column, 0, 100, &from, &to));
    CHECK(!oc_sidebar_glyph_span(-1, &column, 0, 100, &from, &to));
    /* #116: the outline (no sand) for activity without a known run, same
     * frame and size, differing exactly in the sand rows. */
    for (row = 0; row < OC_SIDEBAR_GLYPH_H; row++) {
        unsigned int bits;
        bits = 0U;
        column = 0;
        while (oc_sidebar_glyph_span_unidentified(row, &column, 0, 100, &from, &to)) {
            int x;
            for (x = from; x <= to; x++) bits |= 0x40U >> x;
        }
        CHECK(bits == (unsigned int)(row == 0 || row == 6 ? 0x7F : row == 1 || row == 5 ? 0x22
            : row == 3 ? 0x08 : 0x14));
    }
    column = 0;
    CHECK(!oc_sidebar_glyph_span_unidentified(7, &column, 0, 100, &from, &to));
}

static oc_sidebar_marks marks;
static oc_chat_outbox marks_outbox;
static oc_session_roster marks_roster;

static void test_marks_unread(void)
{
    memset(&marks, 0x5A, sizeof(marks));
    oc_sidebar_marks_init(&marks);
    CHECK(!marks.open_shown && !marks.dirty && marks.unread.count == 0U);
    CHECK(marks.redraws == 0UL && marks.check_failed == 0UL && marks.title_updates == 0UL);
    CHECK(!oc_sidebar_marks_wants_clock(&marks));
    /* Another chat's reply is marked once; a repeat only keeps the seq. */
    CHECK(oc_sidebar_marks_reply(&marks, "agent:main:b", 3UL, 0, "agent:main:a", 1));
    CHECK(!oc_sidebar_marks_reply(&marks, "agent:main:b", 5UL, 0, "agent:main:a", 1));
    CHECK(oc_chat_unread_is(&marks.unread, "agent:main:b") && marks.unread.entries[0].seq == 5UL);
    /* The open chat while its history is still loading (after a switch):
     * the reply is not shown there yet, so it stays marked. */
    CHECK(oc_sidebar_marks_reply(&marks, "agent:main:a", 6UL, 1, "agent:main:a", 1));
    /* Its newest page (requested at 6) is shown: read. A page of another
     * chat arriving late after the switch changes nothing. */
    CHECK(!oc_sidebar_marks_page_shown(&marks, "agent:main:b", "agent:main:a", 9UL));
    CHECK(!marks.open_shown && oc_chat_unread_is(&marks.unread, "agent:main:b"));
    CHECK(oc_sidebar_marks_page_shown(&marks, "agent:main:a", "agent:main:a", 6UL));
    CHECK(marks.open_shown && !oc_chat_unread_is(&marks.unread, "agent:main:a"));
    /* Shown: an own reply or one in the live view is not marked ... */
    CHECK(!oc_sidebar_marks_reply(&marks, "agent:main:a", 7UL, 1, "agent:main:a", 0));
    CHECK(!oc_sidebar_marks_reply(&marks, "agent:main:a", 8UL, 0, "agent:main:a", 1));
    /* ... a foreign one without the live view is. */
    CHECK(oc_sidebar_marks_reply(&marks, "agent:main:a", 9UL, 0, "agent:main:a", 0));
    /* An older page request does not read a newer reply. */
    CHECK(!oc_sidebar_marks_page_shown(&marks, "main", "agent:main:a", 8UL));
    CHECK(oc_chat_unread_is(&marks.unread, "agent:main:a"));
    /* A switch or a new thread hides the open chat again. */
    oc_sidebar_marks_open_hidden(&marks);
    CHECK(!marks.open_shown);
    CHECK(oc_sidebar_marks_reply(&marks, "agent:main:c", 10UL, 1, "agent:main:c", 1));
    oc_sidebar_marks_open_settled(&marks);
    CHECK(marks.open_shown);
    /* Keys compare like the tree: "main" is the agent's main chat. */
    CHECK(oc_sidebar_marks_reply(&marks, "main", 11UL, 0, "agent:main:a", 0));
    CHECK(oc_sidebar_marks_page_shown(&marks, "agent:main:main", "main", 11UL));
    CHECK(!oc_chat_unread_is(&marks.unread, "main"));
}

static void test_marks_activity(void)
{
    oc_chat_session_entry rows[2];
    oc_sidebar_marks_init(&marks);
    oc_chat_outbox_init(&marks_outbox);
    /* Nothing changed: the first sync is due only for a WAITING change. */
    CHECK(!oc_sidebar_marks_sync_due(&marks, &marks_outbox));
    /* A foreign chat's run: a fact, dirty, the clock is needed. */
    CHECK(oc_sidebar_marks_signal(&marks, "agent:main:x", "r1", OC_CHAT_RUN_SIGNAL_ACTIVE, 1UL,
        100UL));
    CHECK(marks.dirty && oc_sidebar_marks_wants_clock(&marks));
    CHECK(oc_chat_activity_foreign(&marks.activity, "agent:main:x"));
    /* The window asks whether the open chat's reply may still grow. */
    CHECK(oc_sidebar_marks_running(&marks, &marks_outbox, "agent:main:x"));
    CHECK(!oc_sidebar_marks_running(&marks, &marks_outbox, "agent:main:y"));
    CHECK(oc_sidebar_marks_sync_due(&marks, &marks_outbox) && !marks.dirty);
    CHECK(!oc_sidebar_marks_sync_due(&marks, &marks_outbox));
    /* The same report again changes nothing and asks for no sync. */
    CHECK(!oc_sidebar_marks_signal(&marks, "agent:main:x", "r1", OC_CHAT_RUN_SIGNAL_ACTIVE, 1UL,
        101UL));
    CHECK(!marks.dirty);
    /* An own run acknowledged (WAITING) changes the remembered set once. */
    marks_outbox.entries[2].state = OC_CHAT_OUTBOX_WAITING;
    marks_outbox.entries[2].order = 4UL;
    CHECK(oc_sidebar_marks_sync_due(&marks, &marks_outbox));
    CHECK(marks.waiting[2] == 5UL);
    CHECK(!oc_sidebar_marks_sync_due(&marks, &marks_outbox));
    /* Another message in the same slot (a new order) is a change too. */
    marks_outbox.entries[2].order = 7UL;
    CHECK(oc_sidebar_marks_sync_due(&marks, &marks_outbox) && marks.waiting[2] == 8UL);
    marks_outbox.entries[2].state = OC_CHAT_OUTBOX_UNCERTAIN;
    CHECK(oc_sidebar_marks_sync_due(&marks, &marks_outbox) && marks.waiting[2] == 0UL);
    /* The sync's result: only changed rows count, a redraw is counted. */
    CHECK(!oc_sidebar_marks_synced(&marks, 0U, 1) && marks.redraws == 0UL);
    CHECK(oc_sidebar_marks_synced(&marks, 2U, 0) && marks.redraws == 0UL);
    CHECK(oc_sidebar_marks_synced(&marks, 1U, 1) && marks.redraws == 1UL);

    /* An own run's end is remembered: its late ACTIVE is no foreign fact. */
    oc_sidebar_marks_own_end(&marks, "agent:main:own", "r9", 2UL);
    CHECK(!oc_sidebar_marks_signal(&marks, "agent:main:own", "r9", OC_CHAT_RUN_SIGNAL_ACTIVE, 3UL,
        102UL));
    CHECK(!oc_chat_activity_foreign(&marks.activity, "agent:main:own"));

    /* Silence is not an end: the quiet check comes CHECK_S after the last
     * evidence (the repeated report at 101 refreshed it), only while the
     * session is linked and idle. */
    CHECK(!oc_sidebar_marks_check(&marks, 101UL + OC_CHAT_ACTIVITY_CHECK_S - 1UL, 1));
    CHECK(!oc_sidebar_marks_check(&marks, 101UL + OC_CHAT_ACTIVITY_CHECK_S, 0));
    CHECK(marks.activity.checks == 0UL);
    CHECK(oc_sidebar_marks_check(&marks, 101UL + OC_CHAT_ACTIVITY_CHECK_S, 1));
    CHECK(marks.activity.checks == 1UL);
    CHECK(!oc_sidebar_marks_check(&marks, 101UL + OC_CHAT_ACTIVITY_CHECK_S + 1UL, 1));
    /* The check failed: counted, the fact stays. */
    CHECK(!oc_sidebar_marks_check_done(&marks, 0, &marks_roster, NULL, 0U, 3UL, 150UL));
    CHECK(marks.check_failed == 1UL && oc_chat_activity_foreign(&marks.activity, "agent:main:x"));
    /* The roster says the chat is idle: the fact ends, rows are synced. */
    memset(rows, 0, sizeof(rows));
    strcpy(rows[0].key, "agent:main:x");
    rows[0].flags = OC_CHAT_SESSION_IDLE;
    oc_session_roster_reset(&marks_roster);
    CHECK(!oc_sidebar_marks_check_done(&marks, 1, &marks_roster, rows, 1U, 3UL, 160UL));
    CHECK(marks.dirty && !oc_chat_activity_foreign(&marks.activity, "agent:main:x"));
    CHECK(marks.check_failed == 1UL && marks.title_updates == 0UL);
    CHECK(!oc_sidebar_marks_wants_clock(&marks));

    /* A merged page of the active list starts a fact for a running row. */
    marks.dirty = 0;
    rows[1] = rows[0];
    strcpy(rows[1].key, "agent:main:y");
    rows[1].flags = OC_CHAT_SESSION_RUNNING;
    CHECK(oc_sidebar_marks_page(&marks, rows, 2U, 3UL, 170UL));
    CHECK(marks.dirty && oc_chat_activity_foreign(&marks.activity, "agent:main:y"));
    marks.dirty = 0;
    CHECK(!oc_sidebar_marks_page(&marks, rows, 2U, 3UL, 171UL) && !marks.dirty);
    /* Expiry without evidence, as a last resort. */
    CHECK(!oc_sidebar_marks_tick(&marks, 170UL + OC_CHAT_ACTIVITY_STALE_S - 1UL));
    CHECK(oc_sidebar_marks_tick(&marks, 171UL + OC_CHAT_ACTIVITY_STALE_S) && marks.dirty);
    /* The connection was lost: foreign facts are unknown and dropped. */
    marks.dirty = 0;
    CHECK(!oc_sidebar_marks_link_lost(&marks) && !marks.dirty);
    CHECK(oc_sidebar_marks_signal(&marks, "agent:main:z", "r2", OC_CHAT_RUN_SIGNAL_ACTIVE, 4UL,
        200UL));
    marks.dirty = 0;
    CHECK(oc_sidebar_marks_link_lost(&marks) && marks.dirty);
    CHECK(oc_chat_activity_count(&marks.activity) == 0U);
    /* Back: a check is wanted at once and needs the clock. */
    oc_sidebar_marks_check_soon(&marks);
    CHECK(oc_sidebar_marks_wants_clock(&marks));
    CHECK(!oc_sidebar_marks_check(&marks, 201UL, 0));
    CHECK(oc_sidebar_marks_check(&marks, 201UL, 1));
    CHECK(!oc_sidebar_marks_wants_clock(&marks));
}

static void test_marks_titles_and_reset(void)
{
    oc_chat_session_entry named;
    oc_chat_sessions_page facts;
    oc_sidebar_marks_init(&marks);
    oc_session_roster_reset(&marks_roster);
    memset(&facts, 0, sizeof(facts));
    memset(&named, 0, sizeof(named));
    strcpy(named.key, "agent:main:ios-1");
    oc_session_roster_merge(&marks_roster, &named, 1U, &facts, 0);
    /* Keys the Gateway never names are not watched. */
    CHECK(!oc_sidebar_marks_title_sent(&marks, &marks_roster, "agent:main:amiga-1", 10UL));
    /* An unnamed row: watched; the timer is needed. */
    CHECK(oc_sidebar_marks_title_sent(&marks, &marks_roster, "agent:main:ios-1", 10UL));
    CHECK(oc_sidebar_marks_wants_clock(&marks));
    /* A row without a roster entry is watched too. */
    CHECK(oc_sidebar_marks_title_sent(&marks, &marks_roster, "agent:main:ios-2", 10UL));
    CHECK(oc_chat_title_count(&marks.titles) == 2U);
    /* Not due before FIRST_S, unless the run ends. */
    CHECK(!oc_sidebar_marks_check(&marks, 10UL + OC_CHAT_TITLE_FIRST_S - 1UL, 1));
    oc_sidebar_marks_title_run_end(&marks, "agent:main:ios-1", 12UL);
    CHECK(oc_sidebar_marks_check(&marks, 12UL + OC_CHAT_TITLE_AFTER_END_S, 1));
    /* The roster now names it: the title changes in place, counted. */
    named.flags = OC_CHAT_SESSION_NAMED;
    strcpy(named.label, "Reise");
    CHECK(oc_sidebar_marks_check_done(&marks, 1, &marks_roster, &named, 1U, 0UL, 20UL));
    CHECK(marks.title_updates == 1UL && !oc_chat_title_watching(&marks.titles, "agent:main:ios-1"));
    CHECK(strcmp(marks_roster.entries[0].label, "Reise") == 0);
    CHECK(!oc_sidebar_marks_check_done(&marks, 1, &marks_roster, &named, 1U, 0UL, 21UL));
    CHECK(marks.title_updates == 1UL);
    /* A named row in a merged page ends its watch quietly. */
    CHECK(oc_sidebar_marks_title_sent(&marks, &marks_roster, "agent:main:ios-3", 30UL));
    strcpy(named.key, "agent:main:ios-3");
    (void)oc_sidebar_marks_page(&marks, &named, 1U, 0UL, 31UL);
    CHECK(!oc_chat_title_watching(&marks.titles, "agent:main:ios-3"));
    /* A watch past its limit is given up by the tick. */
    CHECK(!oc_sidebar_marks_title_tick(&marks, 10UL + OC_CHAT_TITLE_LIMIT_S - 1UL));
    CHECK(oc_sidebar_marks_title_tick(&marks, 10UL + OC_CHAT_TITLE_LIMIT_S));
    CHECK(oc_chat_title_count(&marks.titles) == 0U);

    /* Another Gateway: markers, facts and watches go, counters stay, and
     * the rows are synced. */
    CHECK(oc_sidebar_marks_reply(&marks, "agent:main:b", 1UL, 0, "agent:main:a", 0));
    CHECK(oc_sidebar_marks_signal(&marks, "agent:main:x", "r", OC_CHAT_RUN_SIGNAL_ACTIVE, 1UL, 40UL));
    CHECK(oc_sidebar_marks_title_sent(&marks, &marks_roster, "agent:main:ios-4", 40UL));
    marks.dirty = 0;
    marks.redraws = 3UL;
    marks.open_shown = 1;
    oc_sidebar_marks_reset(&marks);
    CHECK(marks.unread.count == 0U && oc_chat_activity_count(&marks.activity) == 0U);
    CHECK(oc_chat_title_count(&marks.titles) == 0U && marks.dirty);
    CHECK(marks.redraws == 3UL && marks.title_updates == 1UL && marks.open_shown);
    CHECK(!oc_sidebar_marks_wants_clock(&marks));
}

int main(void)
{
    test_lists();
    test_patched();
    test_rows_of_roster();
    test_modes();
    test_tree_rows();
    test_modes_after_reorder();
    test_texts();
    test_painting();
    test_marks_unread();
    test_marks_activity();
    test_marks_titles_and_reset();
    if (failures != 0U) {
        printf("test_sidebar: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_sidebar: all %u checks passed\n", checks);
    return 0;
}
