#ifndef OPENCLAW_OC_APP_PROOF_AMIGA_H
#define OPENCLAW_OC_APP_PROOF_AMIGA_H

#include <stdio.h>

#include "openclaw/oc_app_options.h"
#include "openclaw/oc_app_proof.h"
#include "openclaw/oc_chat_amiga.h"
#include "openclaw/oc_sidebar_amiga.h"

/*
 * The chat window's proof hook files (oc_app_proof.h for their texts). It
 * owns the two logs kept open for the window's life (SCROLLLOG=,
 * SIDEBARLOG=: append mode does not work on every AmigaOS 3.2.x
 * dos.library, and reopening for write would truncate them), the
 * change-detection of the composer line and the sidebar geometry, and
 * how each file is written: under the chat worker's stdio lock
 * (oc_chat_amiga_files_obtain) where the window did so before, replaced
 * by rename where a proof reads it while it changes.
 *
 * Every function returns at once when its hook is off. The paths belong
 * to the window's oc_app_options and must outlive this state.
 */

typedef struct oc_app_proof_amiga {
    const oc_app_proof_paths *paths;
    FILE *scroll_log;
    FILE *sidebar_log;
    /* COMPOSERLOG=: opened at the first record, kept for the window's life. */
    FILE *composer_log;
    int composer_log_failed;
    unsigned long composer_traced[5];
    int composer_traced_valid;
    int screen_log_started;
    /* The composer view last logged. */
    unsigned long composer_seen[5];
    /* SCROLLLOG=: "history" view changes so far (the geometry's
     * "historyviews" line: a proof waits for a refresh with it). */
    unsigned long history_views;
    /* The sidebar geometry last written (oc_sidebar_amiga_signature). */
    unsigned long sidebar_signature;
} oc_app_proof_amiga;

void oc_app_proof_amiga_init(oc_app_proof_amiga *proof, const oc_app_proof_paths *paths);
/* Closes the kept-open logs (exit). */
void oc_app_proof_amiga_close(oc_app_proof_amiga *proof);

/* SCROLLLOG=: "<log>.geo" (replaced by rename) and one line per change. */
int oc_app_proof_amiga_wants_view(const oc_app_proof_amiga *proof);
void oc_app_proof_amiga_view(oc_app_proof_amiga *proof, const oc_app_view_report *report,
    const char *reason);
/* One line whenever the composer's view changed. */
void oc_app_proof_amiga_composer(oc_app_proof_amiga *proof, const unsigned long view[5],
    unsigned long layouts, unsigned long refreshes);

/* COMPOSERLOG= (oc_app_proof_composer_trace*): numbers only. */
int oc_app_proof_amiga_wants_composer_trace(const oc_app_proof_amiga *proof);
void oc_app_proof_amiga_composer_trace_start(oc_app_proof_amiga *proof, unsigned int gadget_version,
    unsigned int gadget_revision, unsigned int font_height, long box_width, long box_height);
/* look records are written only when the view changed since the last
 * record of any kind. */
void oc_app_proof_amiga_composer_trace(oc_app_proof_amiga *proof, const char *event,
    const unsigned long view[5], unsigned int present);
void oc_app_proof_amiga_composer_trace_point(oc_app_proof_amiga *proof, const char *event,
    long x, long y);

/* SIDEBARLOG=: one line per action; "<log>.geo" with the clickable boxes,
 * the drawn rows and an open popup's entries (replaced by rename). */
int oc_app_proof_amiga_wants_sidebar(const oc_app_proof_amiga *proof);
void oc_app_proof_amiga_sidebar(oc_app_proof_amiga *proof, const char *what, const char *detail,
    int archive_view, unsigned int active_count, unsigned int archive_count);
typedef struct oc_app_sidebar_report {
    int built_view;
    long top;
    unsigned int rows;
    /* archiveview, add, remove, tree, search, input, send. */
    oc_app_proof_box boxes[7];
    oc_sidebar_amiga *sidebar;
    const struct Window *window;
    const struct Window *popup;
    int popup_line;
    unsigned int popup_count;
} oc_app_sidebar_report;
void oc_app_proof_amiga_sidebar_geometry(oc_app_proof_amiga *proof, const oc_app_sidebar_report *report);
/* Whether the drawn rows or the scroll moved since the last geometry. */
int oc_app_proof_amiga_sidebar_moved(oc_app_proof_amiga *proof, unsigned long signature);

/* One-shot markers (rewritten each time). */
void oc_app_proof_amiga_roster(oc_app_proof_amiga *proof, const oc_session_roster *roster);
void oc_app_proof_amiga_unread(oc_app_proof_amiga *proof, const oc_chat_unread *unread,
    unsigned long reports);
void oc_app_proof_amiga_activity(oc_app_proof_amiga *proof, const oc_app_activity_report *report,
    oc_sidebar_amiga *sidebar);
void oc_app_proof_amiga_result(oc_app_proof_amiga *proof, int completed, const oc_chat_amiga_turn *turn);
void oc_app_proof_amiga_reply(oc_app_proof_amiga *proof, int ok, const char *text);
/* STREAM=/REFRESH= (path is one of the window's paths). */
void oc_app_proof_amiga_text_marker(const char *path, const char *header, const char *text);
/* LINKLOG=: appended. */
void oc_app_proof_amiga_link(oc_app_proof_amiga *proof, const char *what, unsigned long value,
    const oc_chat_amiga_turn *turn);
/* SHOTLOG=: one line per screenshot step, appended. */
void oc_app_proof_amiga_shot(oc_app_proof_amiga *proof, const char *line);
/* SHOTLOG=: the Screenshot options' gadget boxes into <SHOTLOG>.geo
 * (replaced each time the window opens, 0.9.37). */
void oc_app_proof_amiga_shot_geometry(oc_app_proof_amiga *proof, const char *text);
/* SHOTLOG= with ".text": the shown transcript as it is now, markers
 * included (0.9.30 previews; replaced on every call). */
void oc_app_proof_amiga_shot_text(oc_app_proof_amiga *proof, const char *shown);
/* PAGED=: 1 when written (the conversation is complete and shown). */
int oc_app_proof_amiga_paged(oc_app_proof_amiga *proof, const oc_chat_transcript *contents,
    const char *shown);
void oc_app_proof_amiga_live(oc_app_proof_amiga *proof, unsigned long merges,
    const oc_chat_transcript *contents, const oc_chat_amiga_turn *turn, const char *shown);

/* LOCALELOG=, the PROOF= ".startup" stage and window marker, SCREENLOG=. */
void oc_app_proof_amiga_locale(oc_app_proof_amiga *proof, const oc_app_locale_report *report);
void oc_app_proof_amiga_startup(oc_app_proof_amiga *proof, const char *stage);
void oc_app_proof_amiga_window_open(oc_app_proof_amiga *proof);
int oc_app_proof_amiga_wants_screen(const oc_app_proof_amiga *proof);
/* Opens the screen log (first line truncates); NULL when off or failed.
 * Close it with fclose after one line. */
FILE *oc_app_proof_amiga_screen_file(oc_app_proof_amiga *proof);
void oc_app_proof_amiga_screen_line(oc_app_proof_amiga *proof, const char *line);

#endif
