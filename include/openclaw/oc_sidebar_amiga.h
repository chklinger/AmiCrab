#ifndef OPENCLAW_OC_SIDEBAR_AMIGA_H
#define OPENCLAW_OC_SIDEBAR_AMIGA_H

#include <stdio.h>

#include <exec/types.h>
#include <exec/lists.h>
#include <intuition/intuition.h>
#include <utility/hooks.h>

#include "openclaw/oc_chat_activity.h"
#include "openclaw/oc_chat_outbox.h"
#include "openclaw/oc_chat_unread.h"
#include "openclaw/oc_session_tree.h"
#include "openclaw/oc_sidebar.h"
#include "openclaw/oc_sidebar_actions.h"

/*
 * The session sidebar's listbrowser.gadget (hierarchical) and what it
 * shows: the rows of one view, built from that view's roster
 * (oc_session_tree), each session row drawn by a render hook (bold for an
 * unread reply, the activity symbol for a running chat), and the rosters
 * themselves (oc_sidebar_lists, the rules in oc_sidebar.h).
 *
 * Resources and who owns them:
 *  - the listbrowser node list (AllocListBrowserNode; rebuilt detached,
 *    freed by oc_sidebar_amiga_dispose after the window object is gone);
 *  - the row titles in the Amiga charset the nodes point into, and the
 *    per-row bold/running/disclosure state;
 *  - the archive roster (AllocVec on first opening, FreeVec in dispose);
 *  - the render hook, which may run on input.device's task: it only reads
 *    the rows and stores where it drew them (the right-click hit test and
 *    the SIDEBARLOG= proof read these records).
 * The list gadget itself belongs to the window, which hands it over once
 * it exists (oc_sidebar_amiga_attach); every call that changes the gadget
 * gets the window (NULL while iconified: attributes change, nothing draws).
 *
 * `lists` is the one public member: the window merges results and reads
 * rows through the oc_sidebar_* rules. The other fields are private to
 * src/oc_sidebar_amiga.c; the struct is public so that the window can
 * embed it without an allocation.
 */

/* #123 (oc_roster_fill.h; kept out of the window's headers: amake's name
 * budget). */
struct oc_roster_fill;

typedef struct oc_sidebar_amiga {
    oc_sidebar_lists lists;
    /* #123: the active list's automatic pages (the process's one instance,
     * set by oc_sidebar_amiga_init). */
    struct oc_roster_fill *fill;
    oc_sidebar_modes modes;
    struct Gadget *gadget;
    struct Hook render_hook;
    oc_session_tree tree;
    /* The view the nodes were built for (OC_SIDEBAR_*). */
    int tree_view;
    struct List nodes;
    char text[OC_SESSION_TREE_MAX_ROWS][OC_SESSION_TREE_TITLE_CAPACITY];
    /* Disclosure state each row was built with, to notice user toggles. */
    unsigned char expanded[OC_SESSION_TREE_MAX_ROWS];
    /* Which session each row was built for (#30): the roster may change
     * order before the toggles are read back. */
    oc_sidebar_row_id row_id[OC_SESSION_TREE_MAX_ROWS];
    /* Bold (unread) per row, fixed while the nodes are attached. */
    unsigned char bold[OC_SESSION_TREE_MAX_ROWS];
    /* Activity symbol per row; changed in place with one redraw. */
    unsigned char running[OC_SESSION_TREE_MAX_ROWS];
    unsigned int running_rows;
    /* Where the hook last drew each row, under which LISTBROWSER_Top, the
     * right edge, and how many characters of the name fitted. */
    WORD drawn_y[OC_SESSION_TREE_MAX_ROWS];
    WORD drawn_h[OC_SESSION_TREE_MAX_ROWS];
    LONG drawn_top[OC_SESSION_TREE_MAX_ROWS];
    WORD drawn_right;
    UWORD drawn_fit[OC_SESSION_TREE_MAX_ROWS];
    /*
     * The listbrowser draws with its own font (the screen font), which
     * need not be the window's RastPort font: hook_height is the
     * LBNCA_HookHeight of the current nodes; the hook records the tallest
     * font it was given in font_height and asks for one rebuild
     * (height_stale) when that does not fit.
     */
    UWORD hook_height;
    UWORD font_height;
    int height_stale;
    char more_text[OC_SESSION_TREE_TITLE_CAPACITY];
} oc_sidebar_amiga;

/* What a rebuild shows; nothing here is kept beyond the call. */
typedef struct oc_sidebar_amiga_view {
    int view;
    /* The open chat (active view: selected, its ancestors unfolded). */
    const char *current_key;
    /* The view's search text (UTF-8). */
    const char *query;
    const oc_chat_unread *unread;
    const oc_chat_activity *activity;
    const oc_chat_outbox *outbox;
} oc_sidebar_amiga_view;

void oc_sidebar_amiga_init(oc_sidebar_amiga *sidebar);
/* The node list for LISTBROWSER_Labels when the gadget is created. */
struct List *oc_sidebar_amiga_labels(oc_sidebar_amiga *sidebar);
/* The window's list gadget, once created. */
void oc_sidebar_amiga_attach(oc_sidebar_amiga *sidebar, struct Gadget *gadget);
/* Frees the nodes and the archive roster (after the window object). */
void oc_sidebar_amiga_dispose(oc_sidebar_amiga *sidebar);

/*
 * #123: the active list's automatic pages and the depth each Gateway
 * needed (oc_roster_fill.h; stored by oc_roster_fill_amiga.c). The window
 * calls these; a grown depth is saved at once.
 */
/* Program start or another Gateway (its remembered depth applies). */
void oc_sidebar_amiga_fill_reset(oc_sidebar_amiga *sidebar, const char *gateway);
/* A page joined the active roster; 1 when the next page is wanted once idle. */
int oc_sidebar_amiga_fill_page(oc_sidebar_amiga *sidebar, int later_page);
/* A later page of the active list was posted (automatic: by the idle pump). */
void oc_sidebar_amiga_fill_posted(oc_sidebar_amiga *sidebar, int automatic);
/* A later page failed or did not start: no more automatic pages. */
void oc_sidebar_amiga_fill_failed(oc_sidebar_amiga *sidebar);
/* A chat of the active list was opened. */
void oc_sidebar_amiga_fill_opened(oc_sidebar_amiga *sidebar, const char *key);
/* The archive's storage on first opening; 0 when memory is short. */
int oc_sidebar_amiga_open_archive(oc_sidebar_amiga *sidebar);

/*
 * Rebuilds the rows of view->view (detached; user disclosure toggles since
 * the last build are remembered first) and selects the open chat's row.
 */
void oc_sidebar_amiga_rebuild(oc_sidebar_amiga *sidebar, struct Window *window,
    const oc_sidebar_amiga_view *view);
/* LISTBROWSER_Top, and setting it (rebuilds keep the scroll position). */
ULONG oc_sidebar_amiga_top(const oc_sidebar_amiga *sidebar);
void oc_sidebar_amiga_set_top(oc_sidebar_amiga *sidebar, struct Window *window, ULONG top);
/* The hook saw a taller font than the rows were made for: take the flag. */
int oc_sidebar_amiga_take_height_stale(oc_sidebar_amiga *sidebar);
UWORD oc_sidebar_amiga_hook_height(const oc_sidebar_amiga *sidebar);
/*
 * The activity symbol of every session row follows activity and outbox,
 * changed in place (nodes stay attached). Returns how many rows changed;
 * the gadget is redrawn once when any did and the window is open
 * (*redrawn = 1).
 */
unsigned int oc_sidebar_amiga_sync_running(oc_sidebar_amiga *sidebar, struct Window *window,
    const oc_chat_activity *activity, const oc_chat_outbox *outbox, int *redrawn);
unsigned int oc_sidebar_amiga_running_rows(const oc_sidebar_amiga *sidebar);
/* Selects the open chat's row again (or nothing). */
void oc_sidebar_amiga_reselect(oc_sidebar_amiga *sidebar, struct Window *window);
/* LISTBROWSER_RelEvent of the last release. */
ULONG oc_sidebar_amiga_release_event(const oc_sidebar_amiga *sidebar);
/* LBNA_UserData of the selected node (rows 1..n, OC_SIDEBAR_*_ROW); 0
 * when nothing is selected. */
ULONG oc_sidebar_amiga_selected(const oc_sidebar_amiga *sidebar);

/* The rows as built: their view, count, rows, titles and keys. */
int oc_sidebar_amiga_built_view(const oc_sidebar_amiga *sidebar);
unsigned int oc_sidebar_amiga_row_count(const oc_sidebar_amiga *sidebar);
/* Row index (0-based) of a node's user data, or -1 for other rows. */
int oc_sidebar_amiga_row_of(const oc_sidebar_amiga *sidebar, ULONG data);
const char *oc_sidebar_amiga_row_title(const oc_sidebar_amiga *sidebar, unsigned int row);
/* Session key of a session row of the built view; NULL for other rows. */
const char *oc_sidebar_amiga_row_key(oc_sidebar_amiga *sidebar, unsigned int row);

/* The last release in the tree as oc_sa_plan_click reads it. */
void oc_sidebar_amiga_click(const oc_sidebar_amiga *sidebar, oc_sa_click *click);
/* Row index of the selected node when it is a session row, else -1. */
int oc_sidebar_amiga_selected_session(const oc_sidebar_amiga *sidebar);

/*
 * The session row under a right click (window coordinates), or -1
 * (oc_popup_hit_*): only rows the hook drew under the current
 * LISTBROWSER_Top count, at a visible position of the current node order,
 * on one common pitch, and exactly one may contain y.
 */
int oc_sidebar_amiga_hit(oc_sidebar_amiga *sidebar, WORD x, WORD y);

/*
 * The exact target of a right click: the hit row's key and title, copied
 * before the pop-up opens (they stay valid if the rows change). 0 when no
 * session row is under the pointer.
 */
int oc_sidebar_amiga_target(oc_sidebar_amiga *sidebar, WORD x, WORD y, char *key,
    size_t key_capacity, char *title, size_t title_capacity);
/*
 * A question in an EasyRequest that is not modal (A-30 #29, B-W19 #42):
 * BuildEasyRequestArgs opens it, the window's own event loop waits for its
 * signal and reads it with SysReqHandler, so the worker, the timers, the
 * terminal and the hotkeys keep being served while it is open (a modal
 * EasyRequestArgs held the window's task, and with it every reply the
 * worker waits for). The body is shown as an argument, never as the
 * format; body, buttons and the EasyStruct are kept here while it is open.
 *
 * Main task only. The requester window lives on the parent's screen and
 * must be closed (oc_sidebar_amiga_ask_close) before that screen closes;
 * the caller also closes it when its window goes away.
 */
typedef struct oc_sidebar_amiga_ask {
    struct Window *window;
    struct EasyStruct easy;
    ULONG arguments[1];
    char body[OC_SESSION_TREE_TITLE_CAPACITY + 200U];
    char buttons[64];
} oc_sidebar_amiga_ask;

/* 1 when the requester is open now. 0 when one is open already or it
 * could not be opened (no memory; an alert shown instead): nothing to
 * answer then, the caller treats it as declined. */
int oc_sidebar_amiga_ask_open(oc_sidebar_amiga_ask *ask, struct Window *parent,
    const char *body, const char *buttons);
int oc_sidebar_amiga_ask_is_open(const oc_sidebar_amiga_ask *ask);
/* Its window's signal; 0 while none is open. */
ULONG oc_sidebar_amiga_ask_sigmask(const oc_sidebar_amiga_ask *ask);
/* After its signal: -1 still open or none open (a stale signal of one
 * already closed answers nothing); else 1 (first button) or 0 (any other
 * end), and the requester is freed. Freeing it also clears a signal of its
 * window still pending, so no later Wait() wakes for it. */
int oc_sidebar_amiga_ask_take(oc_sidebar_amiga_ask *ask);
/* Shows the open requester in front (a second "-" while it is open). */
void oc_sidebar_amiga_ask_front(oc_sidebar_amiga_ask *ask);
/* Frees an open requester without an answer; safe when none is open. */
void oc_sidebar_amiga_ask_close(oc_sidebar_amiga_ask *ask);

/* Proof hooks. The drawn session rows as SIDEBARLOG= geometry lines. */
void oc_sidebar_amiga_write_rows(oc_sidebar_amiga *sidebar, FILE *marker,
    const struct Window *window);
/* What the geometry proof depends on (scroll, rows drawn, window box). */
unsigned long oc_sidebar_amiga_signature(const oc_sidebar_amiga *sidebar,
    const struct Window *window);
/* ACTIVITYLOG= lines of the rows showing the symbol. */
void oc_sidebar_amiga_write_running(oc_sidebar_amiga *sidebar, FILE *marker);

#endif
