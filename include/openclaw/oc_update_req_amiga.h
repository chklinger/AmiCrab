#ifndef OPENCLAW_OC_UPDATE_REQ_AMIGA_H
#define OPENCLAW_OC_UPDATE_REQ_AMIGA_H

#include <stddef.h>

#include <exec/lists.h>
#include <exec/types.h>
#include <intuition/classusr.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>

#include "openclaw/oc_update_manifest.h"
#include "openclaw/oc_update_prefs.h"

/*
 * The online update's small ReAction window (0.9.38), nonblocking in the
 * chat window's event loop like the screenshot requester. One of:
 *
 *   OFFER     the verified update: three plain (borderless) header lines
 *             (version and build, what is installed, the download size
 *             and date with the source), then all signed release notes in
 *             one read-only, scrollable, word-wrapping text field (one
 *             manifest note line per line, empty lines kept as paragraph
 *             breaks), the test-build warning (test builds only), the
 *             consent hint; Update (the only consent to download and
 *             install), Later, Ignore.
 *   PROGRESS  the step and the bytes downloaded, a gauge; Cancel.
 *   OPTIONS   when to check (start, daily, weekly, only from the menu),
 *             the source (GitHub, a web server URL, a drawer), the
 *             ignored update with Reset; Check now, Save, Cancel.
 *   INFO      one or two plain lines (up to date, updated, an error); OK.
 *
 * All text comes from the locale catalog. Nothing here reads or writes a
 * file or starts a download: the window only reports what was chosen.
 */

typedef enum oc_update_req_kind {
    OC_UPDATE_REQ_NONE = 0,
    OC_UPDATE_REQ_OFFER = 1,
    OC_UPDATE_REQ_PROGRESS = 2,
    OC_UPDATE_REQ_OPTIONS = 3,
    OC_UPDATE_REQ_INFO = 4
} oc_update_req_kind;

typedef enum oc_update_req_action {
    OC_UPDATE_REQ_ACTION_NONE = 0,
    OC_UPDATE_REQ_ACTION_UPDATE = 1,
    OC_UPDATE_REQ_ACTION_LATER = 2,     /* also the close gadget of the offer */
    OC_UPDATE_REQ_ACTION_IGNORE = 3,
    OC_UPDATE_REQ_ACTION_CANCEL = 4,    /* progress, options (and their close gadget) */
    OC_UPDATE_REQ_ACTION_OK = 5,        /* info (and its close gadget) */
    OC_UPDATE_REQ_ACTION_SAVE = 6,
    OC_UPDATE_REQ_ACTION_CHECK_NOW = 7,
    OC_UPDATE_REQ_ACTION_RESET = 8
} oc_update_req_action;

enum {
    OC_UPDATE_REQ_GID_UPDATE = 1,
    OC_UPDATE_REQ_GID_LATER,
    OC_UPDATE_REQ_GID_IGNORE,
    OC_UPDATE_REQ_GID_STATUS,
    OC_UPDATE_REQ_GID_GAUGE,
    OC_UPDATE_REQ_GID_CANCEL,
    OC_UPDATE_REQ_GID_OK,
    OC_UPDATE_REQ_GID_CHECK,
    OC_UPDATE_REQ_GID_SOURCE,
    OC_UPDATE_REQ_GID_URL,
    OC_UPDATE_REQ_GID_DRAWER,
    OC_UPDATE_REQ_GID_IGNORED,
    OC_UPDATE_REQ_GID_RESET,
    OC_UPDATE_REQ_GID_SAVE,
    OC_UPDATE_REQ_GID_CHECK_NOW,
    OC_UPDATE_REQ_GID_NOTES,            /* the release notes (texteditor.gadget, read-only) */
    OC_UPDATE_REQ_GID_NOTES_SCROLL,     /* its scroller */
    OC_UPDATE_REQ_GID_LAST
};

#define OC_UPDATE_REQ_LINE 128U
/* Every note line of a manifest, each ended by LF, plus the NUL. */
#define OC_UPDATE_REQ_NOTES_TEXT (OC_UPDATE_NOTES_MAX * OC_UPDATE_NOTE_MAX + 1U)

typedef struct oc_update_req {
    Object *window_object;
    struct Window *window;
    oc_update_req_kind kind;
    struct Gadget *gadgets[OC_UPDATE_REQ_GID_LAST];
    struct List checks;
    struct List sources;
    int lists_ready;
    /* Stable gadget texts. */
    char lines[6][OC_UPDATE_REQ_LINE];
    char notes[OC_UPDATE_REQ_NOTES_TEXT];
    char status[OC_UPDATE_REQ_LINE];
    char url[OC_UPDATE_URL_MAX];
    char drawer[OC_UPDATE_DRAWER_MAX];
    int has_gauge;
} oc_update_req;

void oc_update_req_init(oc_update_req *req);

/* The offer of a verified update; installed is the running version. */
int oc_update_req_open_offer(oc_update_req *req, struct Screen *screen, int custom_screen,
    const oc_update_offer *offer, const oc_update_version *installed, oc_update_source_kind source);
/* The progress of the update to `version_line` (already formatted). */
int oc_update_req_open_progress(oc_update_req *req, struct Screen *screen, int custom_screen,
    const char *version_line);
/* Step and bytes (0 total: no gauge level). */
void oc_update_req_set_progress(oc_update_req *req, const char *status, unsigned long done, unsigned long total);
int oc_update_req_open_options(oc_update_req *req, struct Screen *screen, int custom_screen,
    const oc_update_prefs *prefs);
/* The options window's values into prefs (schedule, source, URL, drawer). */
void oc_update_req_read_options(oc_update_req *req, oc_update_prefs *prefs);
/* After Reset: the ignored line says none. */
void oc_update_req_options_reset_shown(oc_update_req *req);
int oc_update_req_open_info(oc_update_req *req, struct Screen *screen, int custom_screen, const char *first,
    const char *second);

ULONG oc_update_req_sigmask(const oc_update_req *req);
/* Drains the input; the window stays open (the caller closes it). */
oc_update_req_action oc_update_req_handle(oc_update_req *req);
/* Proof: "updNAME LEFT TOP WIDTH HEIGHT" lines of the open window's buttons
 * (and of the offer's notes field and its scroller). */
int oc_update_req_geometry(const oc_update_req *req, char *text, size_t capacity);
void oc_update_req_close(oc_update_req *req);

#endif
