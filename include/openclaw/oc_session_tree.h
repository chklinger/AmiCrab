#ifndef OPENCLAW_OC_SESSION_TREE_H
#define OPENCLAW_OC_SESSION_TREE_H

#include <stddef.h>

#include "openclaw/oc_chat.h"

/*
 * Projects a sessions.list roster into the navigation tree the macOS
 * Companion sidebar shows (shared OpenClawChatUI ChatSessionSidebar):
 *
 * - subagent runs are never rows; their persistent descendants fold up to
 *   the run's own parent;
 * - a row nests under its parentSessionKey/spawnedBy parent when that parent
 *   is listed; a spawned row whose parent is not listed stays hidden unless
 *   it is the current session;
 * - pinned or categorized rows are placed independently as roots, and an
 *   operator-created root never nests under a main session;
 * - the main chat is always the first row; remaining roots fall into sections
 *   in macOS order: Pinned, categories (by name), Other, Groups, Coding;
 * - a non-empty query lists every matching row flat (title or key,
 *   case-insensitive ASCII), still sectioned, as the sidebar search does.
 *
 * Gateway order is kept within a level. Malformed parent cycles are broken
 * at their earliest row so no selectable row is lost. Titles are UTF-8.
 */

#define OC_SESSION_TREE_MAX_SESSIONS 256U
#define OC_SESSION_TREE_MAX_ROWS (OC_SESSION_TREE_MAX_SESSIONS * 2U + 4U)
#define OC_SESSION_TREE_TITLE_CAPACITY 80U

/* Section titles come from the catalog: MSG_TREE_PINNED, MSG_TREE_OTHER,
 * MSG_TREE_GROUPS and MSG_TREE_CODING (oc_text.h). */
/* The main and unnamed-new titles are MSG_TREE_MAIN and MSG_TREE_NEW. */
#define OC_SESSION_TREE_PREFIX_AUTOMATION "Automation:"

typedef enum oc_session_row_kind {
    OC_SESSION_ROW_SECTION = 0,
    OC_SESSION_ROW_SESSION = 1
} oc_session_row_kind;

typedef struct oc_session_row {
    oc_session_row_kind kind;
    /* Session rows: index into the entries passed to the build. */
    unsigned int entry;
    /* 1 = top level; a child is always exactly one deeper than its parent. */
    unsigned int generation;
    int has_children;
    /* The user may fold it: sessions with children and category sections
     * (macOS group headers carry a chevron; Pinned/Other/Groups/Coding do not). */
    int collapsible;
    /* A strict descendant is the current session (macOS auto-expands these). */
    int contains_current;
    int is_current;
    char title[OC_SESSION_TREE_TITLE_CAPACITY];
} oc_session_row;

typedef struct oc_session_tree {
    oc_session_row rows[OC_SESSION_TREE_MAX_ROWS];
    unsigned int row_count;
    /* Row of the current session, or -1 when it is not listed. */
    int current_row;
    /* Workspace, kept here so no caller stack is needed. */
    int parent[OC_SESSION_TREE_MAX_SESSIONS];
    unsigned char hidden[OC_SESSION_TREE_MAX_SESSIONS];
    unsigned char zone[OC_SESSION_TREE_MAX_SESSIONS];
    unsigned char ancestor[OC_SESSION_TREE_MAX_SESSIONS];
    unsigned int stack[OC_SESSION_TREE_MAX_SESSIONS];
    unsigned int stack_generation[OC_SESSION_TREE_MAX_SESSIONS];
} oc_session_tree;

/* Builds the rows; at most OC_SESSION_TREE_MAX_SESSIONS entries are used. */
oc_result oc_session_tree_build(
    oc_session_tree *tree,
    const oc_chat_session_entry *entries,
    unsigned int count,
    const char *current_key,
    const char *query);

/* Session keys as the sidebar compares them: trimmed, case-insensitive, "main" = "agent:main:main". */
int oc_session_keys_equal(const char *left, const char *right);

/* "subagent:..." or "agent:<id>:subagent:...". */
int oc_session_key_is_run(const char *key);

/* "main" or "agent:<id>:main": the reserved main chat of an agent. */
int oc_session_key_is_main(const char *key);

/*
 * The archive view: every row flat (generation 1), in Gateway order, no
 * sections, no nesting and no current row; a non-empty query filters like
 * the active tree's search. Archived children whose parent is active or
 * not loaded must stay visible, which a parent-linked tree would hide.
 */
oc_result oc_session_tree_build_flat(
    oc_session_tree *tree,
    const oc_chat_session_entry *entries,
    unsigned int count,
    const char *query);

/* The macOS sidebar display name: explicit title, else one derived from the key. */
void oc_session_display_title(
    const oc_chat_session_entry *entry,
    char *output,
    size_t capacity);

/* The same for a bare key (no roster row), e.g. a SESSION ToolType. */
void oc_session_key_title(const char *key, char *output, size_t capacity);


/*
 * The sidebar roster across sessions.list pages. A first page replaces the
 * roster; once later pages were loaded it instead keeps every earlier row
 * it does not contain behind it (no session vanishes when the Gateway order
 * moves). A later page is appended without duplicates. more/next/total describe the
 * Gateway window after the last loaded page. Keys stay unique and count
 * never exceeds OC_SESSION_TREE_MAX_SESSIONS.
 */
typedef struct oc_session_roster {
    oc_chat_session_entry entries[OC_SESSION_TREE_MAX_SESSIONS];
    unsigned int count;
    /* entries[extra..count) came from later pages. */
    unsigned int extra;
    int more;
    unsigned long next;
    unsigned long total;
    /* #123: a first page had to cut kept later rows at the end (the list
     * is full); they are still on the Gateway (more is then 1). */
    int dropped;
} oc_session_roster;

void oc_session_roster_reset(oc_session_roster *roster);

/* later_page: 0 for the first page (offset 0), 1 for a "Weitere laden" page. */
void oc_session_roster_merge(
    oc_session_roster *roster,
    const oc_chat_session_entry *page,
    unsigned int count,
    const oc_chat_sessions_page *facts,
    int later_page);

/* Room and Gateway rows left for "Weitere laden". */
int oc_session_roster_can_load_more(const oc_session_roster *roster);

/* #123: the Gateway has rows that do not fit any more (the roster holds
 * OC_SESSION_TREE_MAX_SESSIONS rows and more exist, or rows were cut). */
int oc_session_roster_full(const oc_session_roster *roster);

/*
 * Removes one row after the Gateway confirmed it left this list (archived
 * or restored). A first-page merge keeps earlier rows it does not contain,
 * so without this the confirmed row would stay. The Gateway window shrank
 * by one row: next and total follow, so "Weitere laden" skips nothing.
 * Returns 1 when the key was present.
 */
int oc_session_roster_remove(oc_session_roster *roster, const char *key);

#endif
