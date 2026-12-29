#ifndef OPENCLAW_OC_ROSTER_FILL_H
#define OPENCLAW_OC_ROSTER_FILL_H

#include <stddef.h>

#include "openclaw/oc_session_tree.h"

/*
 * #123: how many sessions.list pages the active sidebar list loads by
 * itself, so other main chats stay reachable when one main chat has many
 * subchats. Platform-free and host-tested (tests/test_roster_fill.c); the
 * window keeps one oc_roster_fill, oc_roster_fill_amiga reads and writes
 * the store.
 *
 * - Pages stay small (OC_ROSTER_FILL_PAGE rows, Amiga RAM); the roster
 *   keeps at most OC_SESSION_TREE_MAX_SESSIONS rows, so at most
 *   OC_ROSTER_FILL_MAX_PAGES pages are ever loaded by themselves.
 * - Remembered depth: the deepest page the user needed in the active list
 *   ("Weitere laden" pressed, or a chat opened that came from that page)
 *   is kept per Gateway (oc_config_gateway_id: host:port) and survives a
 *   restart. It only grows by use; it is never raised by the automatic
 *   pages themselves.
 * - Main chats first: while the loaded rows hold fewer than
 *   OC_ROSTER_FILL_MIN_ROOTS main chats (no parent, not a subagent run),
 *   one more page is loaded, at most OC_ROSTER_FILL_ROOT_PAGES pages for
 *   this reason alone. Subchats are counted, but do not count as main chats.
 * - Only after a reset (program start, another Gateway): a list refresh,
 *   a chat switch or a reconnect keep the loaded pages (the roster keeps
 *   its later rows) and load nothing more by themselves.
 * - A failed or refused page ends the automatic loading until the next
 *   reset; nothing is retried in a loop. Pages are only requested while
 *   the worker is idle, after user work.
 * - At OC_SESSION_TREE_MAX_SESSIONS rows nothing more fits; the sidebar
 *   says so (oc_sidebar_full_text) instead of hiding older chats silently.
 */

#define OC_ROSTER_FILL_PAGE 64U
#define OC_ROSTER_FILL_MAX_PAGES (OC_SESSION_TREE_MAX_SESSIONS / OC_ROSTER_FILL_PAGE)
#define OC_ROSTER_FILL_MIN_ROOTS 16U
#define OC_ROSTER_FILL_ROOT_PAGES 2U
/* Gateways remembered (most recently used first). */
#define OC_ROSTER_FILL_GATEWAYS 8U
#define OC_ROSTER_FILL_GATEWAY_CAPACITY 129U
/* Header line plus one line per Gateway. */
#define OC_ROSTER_FILL_STORE_TEXT_CAPACITY \
    (24U + OC_ROSTER_FILL_GATEWAYS * (OC_ROSTER_FILL_GATEWAY_CAPACITY + 4U))

/* --- Store: "AmiCrabRoster 1" then "<pages> <gateway id>" lines --------- */

typedef struct oc_roster_fill_store {
    unsigned int count;
    unsigned char pages[OC_ROSTER_FILL_GATEWAYS];
    char gateway[OC_ROSTER_FILL_GATEWAYS][OC_ROSTER_FILL_GATEWAY_CAPACITY];
} oc_roster_fill_store;

void oc_roster_fill_store_init(oc_roster_fill_store *store);
/* Reads what it understands: an unknown header, damaged lines, pages out
 * of 1..OC_ROSTER_FILL_MAX_PAGES and duplicates are skipped. Returns the
 * number of Gateways read. */
unsigned int oc_roster_fill_store_parse(oc_roster_fill_store *store, const char *text,
    size_t length);
/* The text to save; 0 when it does not fit. */
size_t oc_roster_fill_store_format(const oc_roster_fill_store *store, char *output,
    size_t capacity);
/* The Gateway's pages, 1 when unknown. */
unsigned int oc_roster_fill_store_get(const oc_roster_fill_store *store, const char *gateway);
/* Sets the Gateway's pages and moves it first (the oldest falls out). 0
 * for an empty/overlong id or pages out of range. */
int oc_roster_fill_store_put(oc_roster_fill_store *store, const char *gateway,
    unsigned int pages);

/* --- Fill state of the window's active list ------------------------------ */

typedef struct oc_roster_fill {
    char gateway[OC_ROSTER_FILL_GATEWAY_CAPACITY];
    /* The Gateway's remembered depth (as stored). */
    unsigned int remembered;
    /* Deepest page needed in this run (>= remembered). */
    unsigned int needed;
    /* Pages of the active list since the last first page without kept
     * rows (1 after a first page). */
    unsigned int loaded;
    /* After a reset: pages may still be loaded by themselves. */
    int armed;
    /* The next later page was asked for by the fill, not by the user. */
    int auto_pending;
    /* needed grew past remembered: oc_roster_fill_take_save. */
    int dirty;
} oc_roster_fill;

/* Program start or another Gateway: remembered pages (1..MAX) for gateway. */
void oc_roster_fill_reset(oc_roster_fill *fill, const char *gateway, unsigned int remembered);

/* Main chats in the loaded rows: no parent and not a subagent run. */
unsigned int oc_roster_fill_roots(const oc_session_roster *roster);

/*
 * A page joined the active roster (after oc_session_roster_merge).
 * later_page: a "Weitere laden"/automatic page. Returns 1 when the fill
 * wants the next page now (the window posts it once idle).
 */
int oc_roster_fill_page(oc_roster_fill *fill, const oc_session_roster *roster, int later_page);

/* A later page of the active list was posted: automatic (the window's idle
 * pump: the fill or AUTOMORE=) or by the user ("Weitere laden" clicked;
 * only that raises the remembered depth). */
void oc_roster_fill_posted(oc_roster_fill *fill, int automatic);

/* A later page failed, was refused or never started: no more automatic pages. */
void oc_roster_fill_failed(oc_roster_fill *fill);

/* A chat of the active roster was opened (key): its page counts as needed. */
void oc_roster_fill_opened(oc_roster_fill *fill, const oc_session_roster *roster,
    const char *key);

/* 1 with the Gateway and pages to store once when needed grew. */
int oc_roster_fill_take_save(oc_roster_fill *fill, const char **gateway, unsigned int *pages);

#endif
