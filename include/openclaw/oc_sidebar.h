#ifndef OPENCLAW_OC_SIDEBAR_H
#define OPENCLAW_OC_SIDEBAR_H

#include <stddef.h>

#include "openclaw/oc_chat.h"
#include "openclaw/oc_chat_activity.h"
#include "openclaw/oc_chat_outbox.h"
#include "openclaw/oc_chat_title.h"
#include "openclaw/oc_chat_unread.h"
#include "openclaw/oc_session_tree.h"

/*
 * Platform-free rules of the chat window's session sidebar, next to the
 * tree projection (oc_session_tree.h):
 *
 *  - the two lists it shows (OC_SIDEBAR_ACTIVE and the read-only
 *    OC_SIDEBAR_ARCHIVE), each with its own roster, staleness and, for the
 *    archive, its loading state; results join the list the worker read;
 *  - the user's disclosure choices (folded/unfolded) by row identity;
 *  - what a listbrowser row carries (flags, the "Weitere laden" and empty
 *    archive rows);
 *  - how a session row is painted: its height, the activity symbol (a
 *    7x7 one-bit hourglass) and where the name goes;
 *  - the row marks and their coordination (oc_sidebar_marks): unread
 *    replies (bold), the activity symbol with the outbox's acknowledged
 *    runs, the automatic title watch, the quiet roster check they share,
 *    and when the window's timer is needed for them.
 *
 * oc_sidebar_amiga.c owns the listbrowser nodes, the render hook and the
 * archive roster's memory and applies these rules; the window decides when
 * a list is loaded or rebuilt. tests/test_sidebar.c pins the rules.
 */

#define OC_SIDEBAR_ACTIVE 0
#define OC_SIDEBAR_ARCHIVE 1
/* Remembered disclosure choices (sessions and section headers). */
#define OC_SIDEBAR_MODES 96U
/* LBNA_UserData of the "Weitere laden" row and of the archive's read-only
 * "empty" row; tree rows use 1..n. */
#define OC_SIDEBAR_MORE_ROW 0xFFFFUL
#define OC_SIDEBAR_EMPTY_ROW 0xFFFEUL

/* --- The lists ---------------------------------------------------------- */

typedef struct oc_sidebar_lists {
    oc_session_roster active;
    /* NULL until the archive view was first opened; the storage belongs
     * to the caller (oc_sidebar_archive_opened). */
    oc_session_roster *archive;
    int archive_loaded;
    /* The last archive list request failed (e.g. an older Gateway). */
    int archive_failed;
    /* A list changed on the Gateway (archive/restore): reload its first
     * page when it is shown. Indexed by view. */
    int stale[2];
} oc_sidebar_lists;

void oc_sidebar_lists_init(oc_sidebar_lists *lists);
/* The roster a view shows; NULL for the archive before it was opened. */
oc_session_roster *oc_sidebar_roster(oc_sidebar_lists *lists, int view);
/* The archive's storage arrives (first opening): empty, not loaded, stale. */
void oc_sidebar_archive_opened(oc_sidebar_lists *lists, oc_session_roster *storage);
/*
 * A sessions.list page joins the roster of the list the worker read
 * (view), whichever view is shown. later: a "Weitere laden" page. A first
 * page makes its list fresh; any archive page makes the archive loaded and
 * clears its failure. Returns 0 (nothing merged) while the archive was
 * never opened.
 */
int oc_sidebar_merge(oc_sidebar_lists *lists, int view, const oc_chat_session_entry *page,
    unsigned int count, const oc_chat_sessions_page *facts, int later);
/*
 * The result of an archive (archive = 1) or restore patch of key. Only a
 * confirmed patch removes the row from its source list; the other list
 * gained it and becomes stale. The source list becomes stale when the
 * patch was not confirmed, or when its reload after the patch failed
 * (reloaded = 0). Returns the source view.
 */
int oc_sidebar_patched(oc_sidebar_lists *lists, const char *key, int archive, int confirmed,
    int reloaded);
/* Another Gateway has other sessions: both lists forget every loaded
 * page; an opened archive starts over (not loaded, stale). Returns 1 when
 * the archive was opened. */
int oc_sidebar_forget(oc_sidebar_lists *lists);
/* The archive list cannot be read (older Gateway): loaded, failed, stale. */
void oc_sidebar_archive_unavailable(oc_sidebar_lists *lists);

/* The roster row of key, NULL when it is not loaded. */
const oc_chat_session_entry *oc_sidebar_find(const oc_session_roster *roster, const char *key);
/* The reserved main chat: the first row flagged main or with a main key,
 * else "main". */
void oc_sidebar_main_key(const oc_session_roster *roster, char *output, size_t capacity);
/* A rename the Gateway confirmed but the list could not be reloaded: the
 * row of key takes the label and counts as titled. 1 when found. */
int oc_sidebar_rename_local(oc_session_roster *roster, const char *key, const char *label);
/* Display title (UTF-8) of key: its roster row, else derived from the key. */
void oc_sidebar_title(const oc_session_roster *roster, const char *key, char *output,
    size_t capacity);

/* --- Disclosure choices ------------------------------------------------- */

typedef struct oc_sidebar_modes {
    /* "\001" + section title, or the session key. */
    char id[OC_SIDEBAR_MODES][OC_CHAT_SESSION_CAPACITY];
    unsigned char expanded[OC_SIDEBAR_MODES];
    unsigned int count;
} oc_sidebar_modes;

void oc_sidebar_modes_init(oc_sidebar_modes *modes);
/* Index of id, or -1. */
int oc_sidebar_mode_find(const oc_sidebar_modes *modes, const char *id);
/* Remembers a choice; when full, the oldest choice is forgotten. */
void oc_sidebar_mode_remember(oc_sidebar_modes *modes, const char *id, int expanded);
/* The identity a row's choice is remembered under. */
const char *oc_sidebar_row_mode_id(const oc_session_tree *tree, const oc_session_roster *roster,
    unsigned int row, char *buffer, size_t capacity);
/*
 * A session row's identity when it was built (#30): two independent hashes
 * of its key. The roster may be merged (reordered), shortened or reset
 * before the user's toggles are read back; the row's entry index then names
 * another session, its fingerprint does not. Sections keep their title in
 * the tree and need none (both 0).
 */
typedef struct oc_sidebar_row_id {
    unsigned long a;
    unsigned long b;
} oc_sidebar_row_id;

void oc_sidebar_row_id_of(const oc_session_tree *tree, const oc_session_roster *roster,
    unsigned int row, oc_sidebar_row_id *id);
/*
 * The identity of a row built with `kept`, resolved in the roster as it is
 * now: the session with that key wherever it moved, a section by its
 * title; NULL when the session left the roster.
 */
const char *oc_sidebar_row_mode_id_kept(const oc_session_tree *tree,
    const oc_session_roster *roster, unsigned int row, const oc_sidebar_row_id *kept,
    char *buffer, size_t capacity);
/*
 * Whether a row of the active tree starts unfolded: the user's choice when
 * one is remembered, else every section and every session that leads to
 * the current one. Rows without children are never unfolded.
 */
int oc_sidebar_row_expanded(const oc_sidebar_modes *modes, const oc_session_tree *tree,
    const oc_session_roster *roster, unsigned int row);

/* --- Row contents ------------------------------------------------------- */

#define OC_SIDEBAR_ROW_HAS_CHILDREN 1U
#define OC_SIDEBAR_ROW_SHOW_CHILDREN 2U
#define OC_SIDEBAR_ROW_READ_ONLY 4U

/* Flags of a tree row (mapped to LBFLG_* by the Amiga side): fixed
 * section headers are read-only, a category header is selectable. */
unsigned int oc_sidebar_row_flags(const oc_session_row *item, int expanded);
/* The row's title in the Amiga charset ("?" when it cannot be converted). */
void oc_sidebar_row_text(const oc_session_row *item, char *output, size_t capacity);
/* The archive's read-only row when it lists nothing (MSG_ id). */
unsigned long oc_sidebar_archive_note(int failed, int loaded, const char *query);
/* The "Weitere laden" row's text ("Load more (n of total)" when the
 * Gateway's total is known); 0 when the roster has no row for it. */
int oc_sidebar_more_text(const oc_session_roster *roster, char *output, size_t capacity);
/* #123: the read-only row at the end of a full list ("List full: n of
 * total chats"), so older chats are not missing silently; 0 when the
 * list is not full. Never shown together with the "Weitere laden" row. */
int oc_sidebar_full_text(const oc_session_roster *roster, char *output, size_t capacity);

/* --- Row painting ------------------------------------------------------- */

#define OC_SIDEBAR_GLYPH_W 7
#define OC_SIDEBAR_GLYPH_H 7
#define OC_SIDEBAR_GLYPH_GAP 4

/*
 * Height of a hook-drawn row: tall enough for every font the listbrowser
 * may draw it with (window, screen, DrawInfo, the tallest the hook was
 * given; 0 = unknown), at least 8 and the symbol's height.
 */
unsigned int oc_sidebar_row_height(unsigned int window_font, unsigned int screen_font,
    unsigned int draw_info_font, unsigned int seen_font);

typedef struct oc_sidebar_box {
    int min_x;
    int min_y;
    int max_x;
    int max_y;
} oc_sidebar_box;

typedef struct oc_sidebar_place {
    /* Top-left of the symbol (when running). */
    int glyph_x;
    int glyph_y;
    /* Where the name starts and how wide it may be (never negative). */
    int text_x;
    int text_width;
} oc_sidebar_place;

/* A running chat shows its symbol at the row's left edge, vertically
 * centred; the name follows after the gap and only it is cut. */
void oc_sidebar_place_row(const oc_sidebar_box *bounds, int running, oc_sidebar_place *place);
/* Top of a text_height line vertically centred in the row. */
int oc_sidebar_text_top(const oc_sidebar_box *bounds, int text_height);
/*
 * The next horizontal run of set pixels in symbol row row (0..H-1), with
 * the symbol's left edge at x and clipped at max_x. *column starts at 0
 * per row. Returns 0 when the row has no further visible run.
 */
int oc_sidebar_glyph_span(int row, int *column, int x, int max_x, int *from, int *to);
/* 1.0.22 #116: the same for the symbol of a chat whose activity rests only
 * on the Gateway's aggregate (OC_CHAT_ACTIVITY_UNIDENTIFIED): the hourglass
 * without sand, same size and place. */
int oc_sidebar_glyph_span_unidentified(int row, int *column, int x, int max_x, int *from,
    int *to);

/* --- Row marks: unread, activity and automatic titles --------------------- */

/*
 * What the rows show besides the roster, kept together because one quiet
 * roster read, one timer and one row sync serve all of them:
 *
 *  - unread markers (oc_chat_unread.h) with whether the open chat's
 *    history is shown (open_shown: 0 from a switch or new thread until its
 *    newest page was displayed, so a reply arriving meanwhile stays marked);
 *  - foreign run facts (oc_chat_activity.h); own runs come from the outbox,
 *    whose WAITING set (slot order values) is remembered between syncs, so
 *    unchanged events cost no row walk; dirty asks for a sync;
 *  - unnamed chats this window wrote to until the Gateway's automatic title
 *    arrives (oc_chat_title.h).
 *
 * The steps return what the window has to do (redraw rows, write a proof
 * marker, arm its timer); they never draw. Times are whole seconds of the
 * caller's clock. tests/test_sidebar.c pins the coordination.
 */
typedef struct oc_sidebar_marks {
    oc_chat_unread unread;
    int open_shown;
    oc_chat_activity activity;
    int dirty;
    unsigned long waiting[OC_CHAT_OUTBOX_CAPACITY];
    oc_chat_title titles;
    /* Proof counters (ACTIVITYLOG=): row redraws for the symbol, quiet
     * roster checks that could not be read, automatic titles shown. */
    unsigned long redraws;
    unsigned long check_failed;
    unsigned long title_updates;
} oc_sidebar_marks;

/* Nothing marked, watched or counted; the open chat not shown yet. */
void oc_sidebar_marks_init(oc_sidebar_marks *marks);
/* Another Gateway: markers, facts and title watches are forgotten (the
 * counters stay); the rows are synced again. */
void oc_sidebar_marks_reset(oc_sidebar_marks *marks);

/* --- unread --- */

/* Another chat (or a new thread) replaces what the window shows. */
void oc_sidebar_marks_open_hidden(oc_sidebar_marks *marks);
/* A new empty thread is shown at once. */
void oc_sidebar_marks_open_settled(oc_sidebar_marks *marks);
/*
 * A visible reply arrived in key (oc_chat_unread_note): the open chat is
 * not marked while its history is shown (open_key, live_view). Returns 1
 * when the rows must be redrawn; otherwise only the markers' proof changed.
 */
int oc_sidebar_marks_reply(oc_sidebar_marks *marks, const char *key, unsigned long seq,
    int tracked, const char *open_key, int live_view);
/*
 * A newest page of page_key was shown (or merged): only the open chat's
 * page counts; it is shown from now on and its replies requested with the
 * page (request_seq) are read. Returns 1 when a marker was cleared.
 */
int oc_sidebar_marks_page_shown(oc_sidebar_marks *marks, const char *page_key,
    const char *open_key, unsigned long request_seq);

/* --- activity and titles --- */

/* Facts or title watches need the window's timer (roster checks, expiry). */
int oc_sidebar_marks_wants_clock(const oc_sidebar_marks *marks);
/* Facts without evidence for too long are dropped; 1 on change. */
int oc_sidebar_marks_tick(oc_sidebar_marks *marks, unsigned long now);
/* A foreign run signal; 1 on change (the rows are synced next time). */
int oc_sidebar_marks_signal(oc_sidebar_marks *marks, const char *key, const char *run,
    oc_chat_run_signal_kind kind, unsigned long report, unsigned long now);
/* The connection was lost or ended: every foreign fact is dropped; 1 on
 * change. */
int oc_sidebar_marks_link_lost(oc_sidebar_marks *marks);
/* The link is back: check the roster as soon as possible. */
void oc_sidebar_marks_check_soon(oc_sidebar_marks *marks);
/* An own run ended; a late frame of it never shows as foreign. */
void oc_sidebar_marks_own_end(oc_sidebar_marks *marks, const char *key, const char *run,
    unsigned long report);
/* An own send to key was acknowledged; roster is the active list (its row
 * says whether the chat is named). Returns 1 when a title watch runs. */
int oc_sidebar_marks_title_sent(oc_sidebar_marks *marks, const oc_session_roster *roster,
    const char *key, unsigned long now);
/* The acknowledged run of key ended: its title check comes soon. */
void oc_sidebar_marks_title_run_end(oc_sidebar_marks *marks, const char *key, unsigned long now);
/*
 * A page of the active list was merged (stamp: report count when it was
 * requested): a named row ends its watch, the running rows confirm or end
 * facts. Returns 1 when facts changed (the clock may be needed).
 */
int oc_sidebar_marks_page(oc_sidebar_marks *marks, const oc_chat_session_entry *page,
    unsigned int count, unsigned long stamp, unsigned long now);
/* Title watches whose time ran out are given up; 1 when one ended. */
int oc_sidebar_marks_title_tick(oc_sidebar_marks *marks, unsigned long now);
/*
 * The quiet roster check, while the session is linked and idle (can_check):
 * 1 when the activity facts or a title watch want it now; both are then
 * marked as started and the window asks the worker for the roster.
 */
int oc_sidebar_marks_check(oc_sidebar_marks *marks, unsigned long now, int can_check);
/*
 * The quiet check's roster arrived (ok) or could not be read (counted;
 * the facts stay). Facts follow the rows; watched rows that now carry a
 * saved name change in roster. Returns 1 when titles changed (counted).
 */
int oc_sidebar_marks_check_done(oc_sidebar_marks *marks, int ok, oc_session_roster *roster,
    const oc_chat_session_entry *rows, unsigned int count, unsigned long stamp,
    unsigned long now);

/* --- the row sync --- */

/*
 * 1 when the rows' symbols must be synced: facts changed, or the outbox's
 * WAITING set differs from the last sync (always compared and remembered).
 * The request is taken.
 */
int oc_sidebar_marks_sync_due(oc_sidebar_marks *marks, const oc_chat_outbox *outbox);
/* The sync changed rows (changed) and redrew the gadget (redrawn): returns
 * 1 when the proof marker follows. */
int oc_sidebar_marks_synced(oc_sidebar_marks *marks, unsigned int changed, int redrawn);
/* A run of chat key is known (an own WAITING run, or another client's
 * fact): its reply may still grow (1.0.16, the stable reader position). */
int oc_sidebar_marks_running(const oc_sidebar_marks *marks, const oc_chat_outbox *outbox,
    const char *key);

#endif
