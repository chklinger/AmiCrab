#ifndef OPENCLAW_OC_SHOT_REQ_AMIGA_H
#define OPENCLAW_OC_SHOT_REQ_AMIGA_H

#include <stddef.h>

#include <exec/lists.h>
#include <exec/types.h>
#include <intuition/classusr.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <utility/hooks.h>

#include "openclaw/oc_shot.h"

/*
 * The two small ReAction windows of a screenshot (0.9.27), nonblocking in
 * the application's event loop like the Settings window:
 *
 *   options  what to capture (whole screen, one window, a rectangle), the
 *            delay in seconds and whether AmiCrab leaves the screen;
 *            Capture (once, nothing saved), Save (saved as the defaults,
 *            nothing captured; Apply in 0.9.37 to 0.9.39) or Cancel.
 *            Since 0.9.40 it holds only its controls: what they do is in
 *            the AmigaGuide. "Show hotkeys ..." opens a small window of
 *            the three hotkeys as they are set and whether each works now
 *            (switched off, invalid, the same key twice, paused in
 *            Exchange); it closes with OK, its close gadget or the
 *            options. Capture is off when nothing can be captured now.
 *   review   the captured picture as a preview with its size; Attach or
 *            Discard. Nothing is sent from here.
 *
 * At most one of them is open. All text comes from the locale catalog
 * (built-in English). The window owns nothing but its gadgets: the options
 * are copied in and out, the preview pixels stay the caller's and must
 * live until oc_shot_req_close.
 */

typedef enum oc_shot_req_kind {
    OC_SHOT_REQ_NONE = 0,
    OC_SHOT_REQ_OPTIONS = 1,
    OC_SHOT_REQ_REVIEW = 2
} oc_shot_req_kind;

typedef enum oc_shot_req_action {
    OC_SHOT_REQ_ACTION_NONE = 0,
    /* Capture (options) or Attach (review). */
    OC_SHOT_REQ_ACTION_CONFIRM = 1,
    /* Cancel, Discard or the close gadget. */
    OC_SHOT_REQ_ACTION_CANCEL = 2,
    /* Save (options only; Apply in 0.9.37 to 0.9.39). */
    OC_SHOT_REQ_ACTION_APPLY = 3
} oc_shot_req_action;

enum {
    OC_SHOT_REQ_GID_MODE = 1,
    OC_SHOT_REQ_GID_DELAY,
    OC_SHOT_REQ_GID_HIDE,
    OC_SHOT_REQ_GID_PREVIEW,
    OC_SHOT_REQ_GID_CONFIRM,
    OC_SHOT_REQ_GID_CANCEL,
    /* Options: Save, between Capture and Cancel (0.9.37 Apply). */
    OC_SHOT_REQ_GID_APPLY,
    /* Options: "Show hotkeys ..."; the hotkeys window's OK (0.9.40). */
    OC_SHOT_REQ_GID_KEYS,
    OC_SHOT_REQ_GID_KEYS_OK,
    OC_SHOT_REQ_GID_LAST
};

/* What the review shows. */
typedef struct oc_shot_req_picture {
    unsigned long width;
    unsigned long height;
    unsigned long bytes;
    /* thumb_width x thumb_height RGB triples, or NULL: no preview. */
    const unsigned char *thumb;
    unsigned long thumb_width;
    unsigned long thumb_height;
} oc_shot_req_picture;

typedef struct oc_shot_req {
    Object *window_object;
    struct Window *window;
    oc_shot_req_kind kind;
    struct Gadget *gadgets[OC_SHOT_REQ_GID_LAST];
    /* The chooser's labels (options). */
    struct List modes;
    int modes_ready;
    /* The review's picture and its drawing. */
    struct Screen *screen;
    struct Hook preview_hook;
    oc_shot_req_picture picture;
    /* Stable gadget text. */
    char info[96];
    /* Options: Capture may be used. */
    int capture_allowed;
    /* The hotkeys window (0.9.40): its rows (rectangle, screen, window)
     * as the options found them, and the screen it opens on. */
    char key_rows[OC_SHOT_MODES][128];
    Object *keys_object;
    struct Window *keys_window;
    int custom_screen;
    struct Screen *options_screen;
    /* What the last oc_shot_req_handle did to it (OC_SHOT_REQ_KEYS_*). */
    int keys_event;
} oc_shot_req;

enum {
    OC_SHOT_REQ_KEYS_NONE = 0,
    OC_SHOT_REQ_KEYS_SHOWN = 1,
    OC_SHOT_REQ_KEYS_CLOSED = 2,
    OC_SHOT_REQ_KEYS_FAILED = 3
};

void oc_shot_req_init(oc_shot_req *req);

/* Opens the options with `options` as start values on screen
 * (custom_screen: the chat's private screen); Capture is ghosted unless
 * capture_allowed; the hotkeys window's rows come from options' hotkey
 * fields and the broker's report (NULL: no broker). 0 when it cannot
 * open. */
int oc_shot_req_open_options(oc_shot_req *req, struct Screen *screen, int custom_screen,
    const oc_shot_options *options, int capture_allowed, const oc_shot_key_report *report);

/* Proof: the options window's gadgets in screen coordinates, one
 * "shotNAME LEFT TOP WIDTH HEIGHT" line each (mode, delay, hide, keys,
 * capture, save, cancel; with the hotkeys window also "keysok" and
 * "keyswindow") into text; 0 when no options window is open. */
int oc_shot_req_geometry(const oc_shot_req *req, char *text, size_t capacity);
/* Opens the review of a picture; 0 when it cannot open. */
int oc_shot_req_open_review(oc_shot_req *req, struct Screen *screen, int custom_screen,
    const oc_shot_req_picture *picture);

ULONG oc_shot_req_sigmask(const oc_shot_req *req);
/*
 * Drains the open window's input. A CONFIRM or APPLY of the options writes
 * mode, delay and hide into *options (the hotkey fields are not touched).
 * A CONFIRM while Capture is ghosted is not reported. The window stays
 * open: the caller closes it. The hotkeys window is opened and closed
 * here; keys_event says what happened to it.
 */
oc_shot_req_action oc_shot_req_handle(oc_shot_req *req, oc_shot_options *options);
/* Safe when nothing is open; another window can be opened afterwards. */
void oc_shot_req_close(oc_shot_req *req);

#endif
