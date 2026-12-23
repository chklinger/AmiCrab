#ifndef OPENCLAW_OC_APP_PROOF_H
#define OPENCLAW_OC_APP_PROOF_H

#include <stdio.h>

#include "openclaw/oc_chat_activity.h"
#include "openclaw/oc_chat_outbox.h"
#include "openclaw/oc_chat_title.h"
#include "openclaw/oc_chat_transcript.h"
#include "openclaw/oc_chat_unread.h"
#include "openclaw/oc_session_tree.h"

/*
 * Texts of the chat window's proof hooks (RESULT=, SCROLLLOG=, SIDEBARLOG=,
 * ROSTERLOG=, UNREADLOG=, ACTIVITYLOG=, LINKLOG=, LIVE=, PAGED=, STREAM=,
 * REFRESH=, LOCALELOG=, SCREENLOG=, PROOF=), as emulator proofs read them. Platform-free and
 * host-tested (tests/test_app_proof.c): every function writes one record
 * to an open stream. Which file, when, and under which lock is
 * oc_app_proof_amiga's business; what goes in is the window's.
 */

/* One clickable screen box ("<name> <left> <top> <width> <height>"). */
typedef struct oc_app_proof_box {
    const char *name;
    long left;
    long top;
    long width;
    long height;
} oc_app_proof_box;

void oc_app_proof_box_line(FILE *file, const oc_app_proof_box *box);

/* --- SCROLLLOG= --------------------------------------------------------- */

/* "<log>.geo": the transcript view, the boxes an input.device proof
 * clicks, and the window's counters. */
#define OC_APP_PROOF_VIEW_BOXES 6U
typedef struct oc_app_view_report {
    unsigned long first;
    unsigned long total;
    unsigned long visible;
    int older_loading;
    int follow;
    /* scroller, transcript, input, nodeled, send, search (in this order). */
    oc_app_proof_box boxes[OC_APP_PROOF_VIEW_BOXES];
    /* The painter knew the transcript box and its font (else 0). */
    int has_font;
    unsigned int font_height;
    long close_left;
    long close_top;
    long border_top;
    unsigned long edits;
    unsigned long replacements;
    unsigned long live_events;
    unsigned long live_draws;
    unsigned long paints;
    unsigned long lines;
    /* Composer cursor column/line, top line, line count, visible lines. */
    unsigned long composer[5];
    unsigned long layouts;
    unsigned long refreshes;
    unsigned long status_draws;
    const char *status_text;
    unsigned long jobs;
} oc_app_view_report;

void oc_app_proof_view_geometry(FILE *file, const oc_app_view_report *report);
/* One line per view change: reason, position, whether at the bottom. */
void oc_app_proof_view_line(FILE *file, const char *reason, unsigned long first,
    unsigned long total, unsigned long visible, int follow);
void oc_app_proof_composer_line(FILE *file, const unsigned long view[5], unsigned long layouts,
    unsigned long refreshes);

/* --- SIDEBARLOG= -------------------------------------------------------- */

/* "<what> <detail> view=<active|archive> active=<n> archive=<n>". */
void oc_app_proof_sidebar_line(FILE *file, const char *what, const char *detail,
    int archive_view, unsigned int active_count, unsigned int archive_count);
/* "<log>.geo" header: built view, list top, row count, popup open. */
void oc_app_proof_sidebar_header(FILE *file, int built_view, long top, unsigned int rows,
    int popup_open);
/* The open popup's entries: entry i of count at the popup's box. */
void oc_app_proof_popup_lines(FILE *file, long left, long top, long width, int line_height,
    unsigned int count);

/* --- one-shot markers --------------------------------------------------- */

void oc_app_proof_roster(FILE *file, const oc_session_roster *roster);
void oc_app_proof_unread(FILE *file, const oc_chat_unread *unread, unsigned long reports);

typedef struct oc_app_activity_report {
    const oc_chat_activity *activity;
    const oc_chat_title *titles;
    const oc_chat_outbox *outbox;
    /* Sidebar rows that show the symbol now. */
    unsigned int symbol_rows;
    unsigned long reports;
    unsigned long redraws;
    unsigned long check_failed;
    unsigned long title_updates;
    /* The title field as shown (Amiga charset). */
    const char *open_title;
} oc_app_activity_report;

/* Facts, watches and own runs; the sidebar's "row" lines follow. */
void oc_app_proof_activity(FILE *file, const oc_app_activity_report *report);

/* A command's result: CHAT_OK with the created key, the page or the
 * reply; CHAT_FAILED with the error. */
void oc_app_proof_result(FILE *file, int completed, int created, const char *session_key,
    const char *page_text, const char *response, const char *error);
/* A run's end: CHAT_OK/CHAT_FAILED and its text. */
void oc_app_proof_reply(FILE *file, int ok, const char *text);
/* header, and text on its own line when not empty (STREAM=, REFRESH=). */
void oc_app_proof_text(FILE *file, const char *header, const char *text);

typedef struct oc_app_link_counts {
    int job;
    unsigned long authentications;
    unsigned long drops;
    unsigned long requests;
    unsigned long commands;
} oc_app_link_counts;

void oc_app_proof_link(FILE *file, const char *what, unsigned long value,
    const oc_app_link_counts *counts);

/* PAGED=: the whole conversation once complete (the caller checks). */
void oc_app_proof_paged(FILE *file, const oc_chat_transcript *contents, const char *shown);
/* LIVE=: the transcript after a live tail merge. */
void oc_app_proof_live(FILE *file, unsigned long merges, const oc_chat_transcript *contents,
    unsigned long gaps, unsigned long lost, const char *shown);

/* --- LOCALELOG=, SCREENLOG=, PROOF= -------------------------------------- */

typedef struct oc_app_locale_report {
    int has_locale;
    const char *language;
    unsigned long strings;
    const char *status;
} oc_app_locale_report;

void oc_app_proof_locale(FILE *file, const oc_app_locale_report *report);

/* Screen decision lines (one per call, with the newline). */
/* "SCREEN_PLAN custom mode=<mode>", or "SCREEN_PLAN workbench" for NULL. */
void oc_app_proof_screen_plan(FILE *file, const char *mode_text);
void oc_app_proof_screen_open(FILE *file, unsigned long width, unsigned long height,
    unsigned long depth, unsigned long display_id);
void oc_app_proof_screen_fallback(FILE *file, int reason, long error);

typedef struct oc_app_window_report {
    int custom;
    long left;
    long top;
    long width;
    long height;
    long screen_width;
    long screen_height;
    unsigned long depth;
    unsigned long display_id;
    long bar_height;
    int front;
} oc_app_window_report;

void oc_app_proof_screen_window(FILE *file, const oc_app_window_report *report);

#endif
