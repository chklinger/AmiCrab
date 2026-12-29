#ifndef OPENCLAW_OC_SIDEBAR_ACTIONS_H
#define OPENCLAW_OC_SIDEBAR_ACTIONS_H

#include <stddef.h>

#include "openclaw/oc_chat_config.h"
#include "openclaw/oc_chat_outbox.h"
#include "openclaw/oc_session_archive.h"
#include "openclaw/oc_session_tree.h"
#include "openclaw/oc_sidebar.h"
#include "openclaw/oc_worker.h"

/*
 * Platform-free rules of what the session sidebar's actions do in the chat
 * window: opening a chat from the tree, "Weitere laden", switching between
 * the active list and the read-only archive, + (new chat), - (archive),
 * the right-click menu (new child chat, Wiederherstellen), renaming the
 * open chat, the search field, and the archive/restore result.
 *
 * Each rule takes the facts the window has (busy, identity, the view,
 * the clicked row) and returns what happens and which status text
 * follows; the window carries it out on its own state, posts the worker
 * job and sets the status line. The listbrowser, the requester and the
 * pop-up stay in oc_sidebar_amiga.c and oc_popup_amiga.c.
 * tests/test_sidebar_actions.c pins the rules.
 */

/* --- Mutations and the worker -------------------------------------------- */

typedef enum oc_sa_gate {
    /* The worker is free: post the job. */
    OC_SA_GO = 0,
    /* No identity yet: nothing happens, no text. */
    OC_SA_QUIET = 1,
    /* A command or a deferred switch is pending: MSG_WAIT_REQUEST. */
    OC_SA_WAIT = 2
} oc_sa_gate;

/* Every sidebar mutation needs the worker; nothing is queued blindly. */
oc_sa_gate oc_sa_mutation_gate(int need_identity, int busy, int switch_pending);

/* --- Opening a chat ------------------------------------------------------- */

typedef enum oc_sa_switch {
    /* Already open: a deferred switch is forgotten. */
    OC_SA_SWITCH_SAME = 0,
    /* No identity: the open chat's row is selected again. */
    OC_SA_SWITCH_RESELECT = 1,
    /* A command runs: remember the key, MSG_SWITCH_AFTER_REQUEST. */
    OC_SA_SWITCH_LATER = 2,
    /* Open it now (NAVIGATE). */
    OC_SA_SWITCH_OPEN = 3
} oc_sa_switch;

/* Navigation never waits for a reply; a running command (at most the
 * ACK wait of a send) finishes first. */
oc_sa_switch oc_sa_plan_switch(const char *key, const char *open_key, int need_identity, int busy);
/* Opening key keeps the restore fallback notice only for the main chat. */
int oc_sa_switch_keeps_notice(const char *key);

/* A release in the tree, as the listbrowser reported it. */
typedef struct oc_sa_click {
    /* A disclosure toggle (read back at the next rebuild). */
    int disclosure;
    /* A normal click or a double click. */
    int selected;
    /* LBNA_UserData of the selected node (0: none). */
    unsigned long data;
    /* data names a tree row of the built view. */
    int row_known;
    /* That row is a session (not a section or category header). */
    int session_row;
    /* The view the rows were built for (OC_SIDEBAR_*). */
    int built_view;
} oc_sa_click;

typedef enum oc_sa_click_action {
    OC_SA_CLICK_NONE = 0,
    /* "Weitere laden". */
    OC_SA_CLICK_MORE = 1,
    /* A header: the open chat's row is selected again. */
    OC_SA_CLICK_RESELECT = 2,
    /* A session row of the active tree: open it. */
    OC_SA_CLICK_OPEN = 3
} oc_sa_click_action;

/* The archive is read-only: a click only marks a row (Wiederherstellen is
 * on the right mouse button) and the open chat stays open. */
oc_sa_click_action oc_sa_plan_click(const oc_sa_click *click);

/* "Weitere laden" may load the roster's next page now. */
int oc_sa_can_load_more(const oc_session_roster *roster, int busy, int need_identity);
/* The status while a view's first page loads. */
unsigned long oc_sa_loading_text(int view);

/* --- Active list and archive ---------------------------------------------- */

typedef struct oc_sa_view_plan {
    /* The view button's text: the other view's name. */
    unsigned long label;
    /* The list is stale: load its first page (deferred_text when the
     * worker is busy). Otherwise status_text, or 0 for set_ready_status. */
    int load;
    unsigned long deferred_text;
    unsigned long status_text;
    /* SIDEBARLOG= detail of the VIEW line. */
    const char *log;
} oc_sa_view_plan;

int oc_sa_other_view(int view);
void oc_sa_plan_view(int view, int stale, oc_sa_view_plan *plan);

/* --- Archive and restore ---------------------------------------------------- */

typedef enum oc_sa_remove {
    /* Not on the active list: nothing happens, no text. */
    OC_SA_REMOVE_NOT_HERE = 0,
    /* The mutation gate refused (its text, if any). */
    OC_SA_REMOVE_GATE = 1,
    /* No session row selected: MSG_NO_CHAT_SELECTED. */
    OC_SA_REMOVE_NO_CHAT = 2,
    /* Check the selected row (oc_sa_prepare). */
    OC_SA_REMOVE_PREPARE = 3
} oc_sa_remove;

/* "-" archives exactly the selected chat of the active tree. */
oc_sa_remove oc_sa_plan_remove(int view, int built_view, oc_sa_gate gate, int session_row);
/*
 * oc_session_archive_prepare on the roster the action happens in; a chat
 * with messages still in the outbox (in flight or queued) counts as
 * pending when it is archived. outbox may be NULL (restore).
 */
oc_session_archive_verdict oc_sa_prepare(const oc_session_roster *roster, const char *key,
    int archive, const oc_chat_outbox *outbox, oc_session_archive_target *target);

/*
 * The archive question is not modal (A-30 #29, B-W19 #42): while it is
 * open the window keeps serving the worker, so the roster, the outbox and
 * the gate may change before the user answers. A "yes" is therefore
 * checked again against the state at that moment, for exactly the chat
 * that was asked about (same key and the same sessionId).
 */
typedef enum oc_sa_confirmed {
    /* Post the patch for *fresh. */
    OC_SA_CONFIRMED_GO = 0,
    /* The mutation gate refused now (MSG_WAIT_REQUEST for OC_SA_WAIT). */
    OC_SA_CONFIRMED_GATE = 1,
    /* oc_sa_prepare refused now: *verdict (oc_session_archive_message). */
    OC_SA_CONFIRMED_REFUSED = 2,
    /* The key now names another session (MSG_ARCHIVE_CHANGED). */
    OC_SA_CONFIRMED_CHANGED = 3
} oc_sa_confirmed;

oc_sa_confirmed oc_sa_confirm_archive(int same_link, oc_sa_gate gate,
    const oc_session_roster *roster, const oc_chat_outbox *outbox,
    const oc_session_archive_target *asked, oc_session_archive_target *fresh,
    oc_session_archive_verdict *verdict);
/*
 * same_link above: whether the connection is still the one the question was
 * asked on (#29/#42 follow-up). The window keeps a copy of its connection
 * and a counter it raises whenever the connection, the pairing or the
 * Gateway's lists change (Use/Save, Re-pair, another Gateway); a "yes" on
 * another link never archives, even when key and sessionId match: those
 * come from a roster that may belong to another server. Checked first.
 * Also refused (CHANGED): the same sessionId with another
 * lifecycleRevision (another incarnation than the one asked about).
 *
 * oc_sa_same_link compares what decides the server and the identity a
 * patch goes to and authenticates with: host, port, transport, pin,
 * Gateway id, identity, credential and token files (not the open chat).
 */
int oc_sa_same_link(const oc_chat_amiga_config *asked, const oc_chat_amiga_config *now);

/*
 * 1.0.22 #120: rows the window read while the question was open without
 * merging them into the roster (the quiet activity check reads the active
 * list's first page but only takes facts and titles from it). 1 when a row
 * of exactly the asked key carries another sessionId or lifecycleRevision
 * than asked: the change is known locally, so a "yes" is refused as
 * CHANGED before anything is posted. A row that is absent says nothing (a
 * first page is no complete list); 0 for NULL/empty input.
 */
int oc_sa_asked_changed(const oc_session_archive_target *asked,
    const oc_chat_session_entry *rows, unsigned int count);

/*
 * A SysReqHandler result of the archive question: -1 while it is still
 * open (-2, no gadget yet), 1 for the first gadget ("Archive"), 0 for
 * anything else (Cancel, an IDCMP end, a failure): never archived.
 */
int oc_sa_confirm_answer(long result);

typedef struct oc_sa_patch_texts {
    /* Status while the patch runs, and when it could not be posted. */
    unsigned long started;
    unsigned long start_failed;
    /* SIDEBARLOG= lines: posted, refused locally, declined (archive only). */
    const char *log;
    const char *refused_log;
    const char *declined_log;
} oc_sa_patch_texts;

void oc_sa_patch_texts_of(int archive, oc_sa_patch_texts *texts);

typedef enum oc_sa_result_status {
    /* oc_text(status_text). */
    OC_SA_RESULT_TEXT = 0,
    /* MSG_LIST_MISSING with oc_text(status_text) and turn.sessions_error. */
    OC_SA_RESULT_LIST_MISSING = 1,
    /* status_text with turn.error (native) as %s. */
    OC_SA_RESULT_ERROR = 2
} oc_sa_result_status;

typedef struct oc_sa_patch_result {
    /* The open chat was archived: open the main chat afterwards. */
    int open_main;
    /* The source list is shown and must be read again once idle. */
    int reload_view;
    oc_sa_result_status status;
    unsigned long status_text;
    /* SIDEBARLOG= line. */
    const char *log;
} oc_sa_patch_result;

/*
 * The ARCHIVE job's end, after oc_sidebar_patched applied it to the lists
 * (from_view: the source list it returned). Only a Gateway confirmation
 * removes the row; a refusal, failure, or cancel leaves every list as it
 * was, since a request that may have reached the Gateway has an unknown
 * result. target_open: the target is the open chat; reloaded: the
 * source list was read again after the patch.
 */
void oc_sa_plan_patch_result(int archive, oc_worker_outcome outcome, int reloaded,
    int target_open, int from_view, int shown_view, oc_sa_patch_result *result);

/* --- New chats and the context menu --------------------------------------- */

/* SIDEBARLOG= detail of a CREATE line: the parent, or "(root)". */
const char *oc_sa_create_log(const char *parent);
/* The context menu's one entry in a view (MSG_ id). */
unsigned long oc_sa_context_entry(int view);

typedef enum oc_sa_context_action {
    OC_SA_CONTEXT_CANCEL = 0,
    OC_SA_CONTEXT_RESTORE = 1,
    OC_SA_CONTEXT_NEW_CHILD = 2
} oc_sa_context_action;

/* The pop-up's choice (0: its one entry; anything else cancels). */
oc_sa_context_action oc_sa_context_choice(int view, int choice);

/* --- Rename and search --------------------------------------------------- */

typedef enum oc_sa_rename {
    OC_SA_RENAME_OK = 0,
    /* Only blanks: MSG_TITLE_EMPTY, the field shows the title again. */
    OC_SA_RENAME_EMPTY = 1,
    /* Does not fit as UTF-8: MSG_TITLE_TOO_LONG, likewise. */
    OC_SA_RENAME_TOO_LONG = 2
} oc_sa_rename;

/* Title field text (native, at most 255 characters taken) without leading
 * and trailing spaces and tabs, as UTF-8 into label. */
oc_sa_rename oc_sa_rename_label(const char *native, char *label, size_t capacity);
/* MSG_ id for a refused rename; 0 for OK. */
unsigned long oc_sa_rename_text(oc_sa_rename result);

/*
 * The search field's text (native; NULL when unreadable) as the view's
 * UTF-8 query and its native copy for the next time the view is shown;
 * both are empty when it cannot be converted.
 */
void oc_sa_search_text(const char *native, char *query, size_t query_capacity, char *copy,
    size_t copy_capacity);

/* --- The window's navigation state ---------------------------------------- */

/* Native characters of a view's search field (the window's gadget agrees). */
#define OC_SA_SEARCH_CAPACITY 64U

/*
 * What the sidebar is doing between events, owned by the chat window and
 * changed only through the oc_sa_nav_* steps below:
 *
 *  - the view shown (OC_SIDEBAR_*) and the list the SESSIONS job that
 *    is posted next (or now runs) reads; results still join the list the
 *    worker reports (oc_sidebar_merge), never the view shown when they
 *    arrive;
 *  - a first page of the shown view wanted once the worker is free, the
 *    "Weitere laden" page in flight (and its offset), and an AUTOMORE=
 *    page wanted once idle;
 *  - each view's search text (UTF-8 query and the native field text);
 *  - the ARCHIVE job's exact target, kept for its result;
 *  - a chat selected while a command ran, opened once the worker is free
 *    (the deferred switch);
 *  - the right-button trap over the tree and a context press waiting for
 *    the end of the window's input.
 *
 * Nothing here allocates or talks to the worker; tests/test_sidebar_actions.c
 * pins every step, including late results after a view change.
 */
typedef struct oc_sa_nav {
    int view;
    int list_view;
    int want_view_load;
    int sessions_more;
    unsigned long sessions_more_offset;
    int want_more;
    char query[2][OC_SA_SEARCH_CAPACITY * 2U];
    char search_native[2][OC_SA_SEARCH_CAPACITY];
    oc_session_archive_target archive_target;
    char pending_switch[OC_CHAT_SESSION_CAPACITY];
    int rmb_trapped;
    int context_pending;
    int context_x;
    int context_y;
} oc_sa_nav;

/* The active view, no search, nothing pending. */
void oc_sa_nav_init(oc_sa_nav *nav);

/* The UTF-8 filter and the native field text of a view. */
const char *oc_sa_nav_query(const oc_sa_nav *nav, int view);
const char *oc_sa_nav_search_field(const oc_sa_nav *nav, int view);
/* The search field changed (native; NULL when unreadable): only the shown
 * view's search follows (oc_sa_search_text). */
void oc_sa_nav_search(oc_sa_nav *nav, const char *native);

/* Archiv/Aktiv: shows view and plans its list (oc_sa_plan_view). */
void oc_sa_nav_show(oc_sa_nav *nav, int view, int stale, oc_sa_view_plan *plan);

/* --- deferred switch --- */

/*
 * A chat is chosen in the tree (oc_sa_plan_switch): SAME forgets a
 * deferred switch, LATER remembers key (the newest choice wins), OPEN
 * forgets it as the chat opens now, RESELECT changes nothing.
 */
oc_sa_switch oc_sa_nav_switch(oc_sa_nav *nav, const char *key, const char *open_key,
    int need_identity, int busy);
/* A switch waits for the worker. */
int oc_sa_nav_switch_pending(const oc_sa_nav *nav);
/* Takes the waiting switch into key (forgotten here); 0 when none. */
int oc_sa_nav_take_switch(oc_sa_nav *nav, char *key, size_t capacity);
/* The main chat of roster opens once the worker is free (the open chat
 * was archived, or the restored chat is gone). */
void oc_sa_nav_open_main_later(oc_sa_nav *nav, const oc_session_roster *roster);
/* The mutation gate with the deferred switch (oc_sa_mutation_gate). */
oc_sa_gate oc_sa_nav_gate(const oc_sa_nav *nav, int need_identity, int busy);

/* --- roster pages --- */

/*
 * "Weitere laden" on the shown view's roster: 1 when its next page may be
 * posted now (the SESSIONS job then reads the shown view from its next
 * offset); 0 leaves everything as it was.
 */
int oc_sa_nav_begin_more(oc_sa_nav *nav, const oc_session_roster *roster, int busy,
    int need_identity);
/* The first page of the shown view: 1 to post it now; 0 keeps it wanted
 * until the worker is free and the identity exists. */
int oc_sa_nav_begin_view_load(oc_sa_nav *nav, int busy, int need_identity);
/* The first page is wanted once idle. */
int oc_sa_nav_view_load_wanted(const oc_sa_nav *nav);
/* A posted job's roster inputs: only a SESSIONS job keeps "Weitere laden"
 * (its offset) and may read the archive. */
void oc_sa_nav_job(oc_sa_nav *nav, int sessions_job, unsigned long *offset, int *archived);
/* The SESSIONS job for "Weitere laden" did not start, or ended. */
void oc_sa_nav_more_done(oc_sa_nav *nav);
/* "Weitere laden" is in flight. */
int oc_sa_nav_loading_more(const oc_sa_nav *nav);
/* A page joined the active list: an AUTOMORE= count (*auto_more) asks for
 * the next page once idle while one exists. */
void oc_sa_nav_page_merged(oc_sa_nav *nav, int list_view, unsigned int *auto_more,
    int can_load_more);
/* #123: the roster fill wants (1) the next page once idle, or a page the
 * user just asked for makes a still waiting automatic one unneeded (0). */
void oc_sa_nav_want_more(oc_sa_nav *nav, int wanted);
/* AUTOMORE's page may be loaded now (on the active view; forgotten). */
int oc_sa_nav_take_more(oc_sa_nav *nav);
/* Another Gateway: the lists were forgotten (archive_dropped: the archive
 * had a list); a shown archive is read again once idle. */
void oc_sa_nav_lists_forgotten(oc_sa_nav *nav, int archive_dropped);

/* --- archive and restore --- */

/* The ARCHIVE job's exact target, before the job is posted. */
void oc_sa_nav_patch_begin(oc_sa_nav *nav, const oc_session_archive_target *target);
const oc_session_archive_target *oc_sa_nav_patch_target(const oc_sa_nav *nav);
/*
 * The ARCHIVE job ended: oc_sidebar_patched applies it to lists, and
 * oc_sa_plan_patch_result decides the rest. The open chat (open_key)
 * archived opens the main chat afterwards; a shown source list that
 * could not be confirmed is read again once idle.
 */
void oc_sa_nav_patch_done(oc_sa_nav *nav, oc_sidebar_lists *lists, oc_worker_outcome outcome,
    int reloaded, const char *open_key, oc_sa_patch_result *result);
/* 1.0.22 #120: the archive question was refused because the list changed:
 * the active list is stale and, when it is shown, read again once idle
 * (never a new patch). Returns 1 when a reload was planned. */
int oc_sa_nav_archive_changed(oc_sa_nav *nav, oc_sidebar_lists *lists);

/* --- right button --- */

/* The trap over the tree changed (WFLG_RMBTRAP set or cleared). */
void oc_sa_nav_trap(oc_sa_nav *nav, int trapped);
/* A right press over the tree at x/y: the menu opens after the input. */
void oc_sa_nav_context_press(oc_sa_nav *nav, int x, int y);
/* Takes the waiting press (forgotten here); 0 when none. */
int oc_sa_nav_take_context(oc_sa_nav *nav, int *x, int *y);
/* A reopened window starts without the trap and without a press. */
void oc_sa_nav_window_reopened(oc_sa_nav *nav);

#endif
