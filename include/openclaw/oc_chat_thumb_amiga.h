#ifndef OPENCLAW_OC_CHAT_THUMB_AMIGA_H
#define OPENCLAW_OC_CHAT_THUMB_AMIGA_H

#include <exec/ports.h>
#include <exec/semaphores.h>
#include <exec/types.h>
#include <graphics/rastport.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <utility/hooks.h>
#include <workbench/workbench.h>

#include "openclaw/oc_chat.h"
#include "openclaw/oc_chat_attach.h"
#include "openclaw/oc_chat_config.h"
#include "openclaw/oc_chat_thumbs.h"
#include "openclaw/oc_worker_amiga.h"

/*
 * The transcript's previews on the Amiga: drawing them (0.9.30, below)
 * and loading history pictures from the Gateway (0.9.31, the second half;
 * src/oc_media_amiga.c).
 *
 * Drawing the transcript's screenshot previews (0.9.30). The window calls
 * oc_chat_thumb_amiga_prepare on its own task whenever the shown text or
 * the screen changed; the transcript's painter (oc_transcript_amiga, also
 * from its render hook, which Intuition may call on another task) calls
 * oc_chat_thumb_amiga_draw for every visible row of a figure.
 *
 * Resources and who owns them:
 *  - one render copy per figure of the shown text, made by prepare from
 *    the preview in oc_chat_thumbs: on a screen deeper than 8 bits the RGB
 *    pixels (drawn with cybergraphics.library's WritePixelArray), else one
 *    pen per pixel, the nearest colour the screen's palette already has
 *    among its 2^depth pens (FindColor; no pen is allocated or changed);
 *  - cybergraphics.library, opened by prepare on a deep RTG screen and
 *    closed by release; its base is private to this module (the capture
 *    in oc_screen_grab_amiga keeps its own);
 *  - a semaphore that guards the copies: prepare and release obtain it,
 *    draw only attempts it and draws nothing when it is taken.
 * The copies never refer to the cache's pixels, so the cache may free a
 * preview at any time. At most OC_CHAT_THUMBS_CAPACITY copies of at most
 * OC_CHAT_THUMB_BYTES_MAX bytes exist. Nothing is written to disk.
 */

typedef struct oc_chat_thumb_copy {
    unsigned long id;
    unsigned int width;
    unsigned int height;
    /* width x height pens, or width x height x 3 RGB bytes (deep). */
    UBYTE *pixels;
    ULONG bytes;
} oc_chat_thumb_copy;

typedef struct oc_chat_thumb_amiga {
    struct SignalSemaphore lock;
    struct Screen *screen;
    struct Library *cgx;
    int deep;
    unsigned int depth;
    oc_chat_thumb_copy copies[OC_CHAT_THUMBS_CAPACITY];
    /* Proof counters: rows drawn, and rows refused for lack of a copy. */
    unsigned long rows_drawn;
    unsigned long rows_missing;
} oc_chat_thumb_amiga;

void oc_chat_thumb_amiga_init(oc_chat_thumb_amiga *painter);

/*
 * The shown text (or NULL) on screen: keeps a render copy of every figure
 * in text whose preview session_key's chat has in thumbs, and frees every
 * other copy. Another screen starts over. Main task only.
 */
void oc_chat_thumb_amiga_prepare(oc_chat_thumb_amiga *painter, struct Screen *screen,
    const oc_chat_thumbs *thumbs, const char *session_key, const char *text);

/*
 * The composer strip's previews (0.9.32; a painter of its own): copies of
 * exactly the previews ids[0..count) of session_key, each scaled to
 * widths[i] x heights[i] (oc_chat_strip_scale; at most the preview's
 * bounds). A copy at another size is made anew. Main task only.
 */
void oc_chat_thumb_amiga_prepare_scaled(oc_chat_thumb_amiga *painter, struct Screen *screen,
    const oc_chat_thumbs *thumbs, const char *session_key, const unsigned long *ids,
    const unsigned int *widths, const unsigned int *heights, unsigned int count);

/* Frees every copy and closes cybergraphics.library (before the screen
 * goes, at exit). Main task only. */
void oc_chat_thumb_amiga_release(oc_chat_thumb_amiga *painter);

/*
 * Draws `lines` rows of preview id from its row src_y at left/top of rp,
 * at most max_width pixels wide. *width gets the pixels drawn across.
 * 0 (nothing drawn) without a copy, when the copy is being changed, or
 * when nothing of it falls into those rows.
 */
int oc_chat_thumb_amiga_draw(oc_chat_thumb_amiga *painter, struct RastPort *rp,
    unsigned long id, long left, long top, unsigned int src_y, unsigned int lines,
    unsigned int max_width, unsigned int *width);

/* --- Loading history pictures (src/oc_media_amiga.c) --------------------- */

/*
 * Loading one history picture from the Gateway (0.9.31): a worker process
 * of its own opens its own connection to the configured Gateway (same
 * host, port, TLS and pin as the chat), sends the request of
 * oc_media_fetch.h with the paired device token (read from the chat's
 * credential file in the worker, wiped after use; a bootstrap token is
 * never sent) and decodes the answer into a preview (oc_image_decode.h).
 * One picture at a time; the window starts the next one.
 *
 * Resources: the message port and the worker (oc_amiga_worker); during a
 * load the body (at most OC_MEDIA_FETCH_BYTES_MAX, AllocVec) and the
 * decoder's work memory, all freed in the worker; the preview (AllocVec,
 * OC_CHAT_THUMB_BYTES_MAX at most) from then on the caller's
 * (oc_media_amiga_take, FreeVec). Nothing is written to disk.
 *
 * Bounds: 20 s to connect and send, 60 s for the whole answer.
 */

typedef enum oc_media_amiga_error {
    OC_MEDIA_AMIGA_OK = 0,
    OC_MEDIA_AMIGA_NO_TOKEN = 1,     /* not paired with a device token */
    OC_MEDIA_AMIGA_CONNECT = 2,      /* no connection (or TLS/pin) */
    OC_MEDIA_AMIGA_REFUSED = 3,      /* status, type, size or encoding refused */
    OC_MEDIA_AMIGA_MALFORMED = 4,
    OC_MEDIA_AMIGA_TIMEOUT = 5,
    OC_MEDIA_AMIGA_DECODE = 6,       /* not a picture the Amiga decodes */
    OC_MEDIA_AMIGA_NO_MEMORY = 7,
    OC_MEDIA_AMIGA_CANCELLED = 8
} oc_media_amiga_error;

typedef struct oc_media_amiga_work {
    /* In. */
    oc_chat_amiga_config config;
    char session_key[192];
    char source[OC_CHAT_MEDIA_SOURCE_CAPACITY];
    char message_id[OC_CHAT_MESSAGE_ID_CAPACITY];
    unsigned long seq;
    /* The picture's place in its message (0.9.32). */
    unsigned int index;
    /* Out. */
    oc_media_amiga_error error;
    int status;                 /* the HTTP status, 0 without one */
    unsigned long body_bytes;
    unsigned long source_width;
    unsigned long source_height;
    int format;                 /* oc_image_format */
    unsigned char *preview;
    unsigned long width;
    unsigned long height;
} oc_media_amiga_work;

typedef struct oc_media_amiga {
    struct MsgPort *port;
    oc_amiga_worker worker;
    oc_media_amiga_work work;
    int running;
    int open;
    unsigned long loads;
} oc_media_amiga;

int oc_media_amiga_open(oc_media_amiga *media);
/* Asks a running load to stop and waits for its end; frees everything. */
void oc_media_amiga_close(oc_media_amiga *media);
ULONG oc_media_amiga_sigmask(const oc_media_amiga *media);

/* Idle: no load runs or waits to be taken. */
int oc_media_amiga_idle(const oc_media_amiga *media);

/* Starts loading picture `index` (source) of history message seq of
 * session_key: OC_CHAT_THUMBS_START_STARTED, _REFUSED (the request is
 * invalid) or _DEFERRED (busy, no memory or no worker process; #28), for
 * oc_chat_thumbs_start_ended. */
int oc_media_amiga_start(oc_media_amiga *media, const oc_chat_amiga_config *config,
    const char *session_key, unsigned long seq, unsigned int index, const char *source,
    const char *message_id);

/* After the port's signal: 1 once the load has ended (take it then). */
int oc_media_amiga_handle(oc_media_amiga *media);

/* The ended load: its work (preview owned by the caller when not NULL;
 * error and the request's identity to check it is still wanted). */
oc_media_amiga_work *oc_media_amiga_take(oc_media_amiga *media);

/* --- The screenshot strip below the composer (src/oc_chat_strip_amiga.c) - */

/*
 * The composer strip on the Amiga (0.9.32; the rules are oc_chat_strip.h).
 * A space gadget (OC_GID_ATTACH) whose render hook draws the open chat's
 * draft previews side by side, a frame around each (a double frame in the
 * fill pen around the selected one) and a short text after them.
 *
 * The strip is an object of its own (oc_chat_strip_amiga_new, AllocVec)
 * and owns a thumbnail painter (above) holding one scaled copy per shown
 * preview: made on the window's task by oc_chat_strip_amiga_update, drawn
 * by the render hook (which may run on Intuition's task: it only attempts
 * the painter's semaphore and draws the frame alone without a copy).
 * oc_chat_strip_amiga_release frees the copies (screen change, exit);
 * oc_chat_strip_amiga_free everything. Every function takes NULL. Nothing
 * is allocated by the hook, nothing written to disk.
 */

#define OC_CHAT_STRIP_TEXT_CAPACITY 160U

typedef struct oc_chat_strip_amiga oc_chat_strip_amiga;

/* NULL without memory. */
oc_chat_strip_amiga *oc_chat_strip_amiga_new(void);
void oc_chat_strip_amiga_free(oc_chat_strip_amiga *strip);
/* The screen font's height (0: 8) and the screen's height set the strip's
 * height (oc_chat_strip_height_for), which the window's layout reserves. */
void oc_chat_strip_amiga_set_font(oc_chat_strip_amiga *strip, unsigned int font_height,
    unsigned long screen_height);
unsigned int oc_chat_strip_amiga_height(const oc_chat_strip_amiga *strip);
struct Hook *oc_chat_strip_amiga_hook(oc_chat_strip_amiga *strip);
/* The window and the strip's gadget (NULL while the window is closed). */
void oc_chat_strip_amiga_set_window(oc_chat_strip_amiga *strip, struct Window *window,
    struct Gadget *gadget);

/*
 * The open chat's draft is ids[0..count) (previews in thumbs; a picture
 * without one shows its frame) with `text` after it; same_chat 0 drops the
 * selection. Makes the copies and redraws when anything changed. Main
 * task only. Returns 1 when anything shown changed.
 */
int oc_chat_strip_amiga_update(oc_chat_strip_amiga *strip, struct Screen *screen,
    const oc_chat_thumbs *thumbs, const char *session_key, const unsigned long *ids,
    unsigned int count, int same_chat, const char *text);
/*
 * Which of the next update's ids are files (0.9.35): files[i] != 0 draws
 * a page with a folded corner in slot i instead of a preview. Call right
 * before oc_chat_strip_amiga_update (NULL: none).
 */
void oc_chat_strip_amiga_set_files(oc_chat_strip_amiga *strip, const unsigned char *files,
    unsigned int count);

/* The slot under window position x/y as last drawn, or -1. */
int oc_chat_strip_amiga_hit(const oc_chat_strip_amiga *strip, long x, long y);
/* A press at window position x/y: selects the preview there. Returns its
 * slot (0-based) or -1 when the press was not on a preview. */
int oc_chat_strip_amiga_press(oc_chat_strip_amiga *strip, long x, long y);

/* The selected picture (0: none), its place (1-based; 0: none), the
 * picture Remove takes out (the selected one, else the newest; 0: none)
 * and how many pictures are shown. */
unsigned long oc_chat_strip_amiga_selected(const oc_chat_strip_amiga *strip);
unsigned int oc_chat_strip_amiga_selected_position(const oc_chat_strip_amiga *strip);
unsigned long oc_chat_strip_amiga_remove_target(const oc_chat_strip_amiga *strip);
unsigned int oc_chat_strip_amiga_count(const oc_chat_strip_amiga *strip);

/* Proofs: the slots as last drawn (window coordinates; 0 before a draw or
 * beyond them) and the counters. */
typedef struct oc_chat_strip_amiga_slot {
    unsigned long id;
    long left;
    long top;
    unsigned int width;
    unsigned int height;
    unsigned int picture_width;
    unsigned int picture_height;
    /* A file's page is drawn in the slot (0.9.35). */
    int file;
} oc_chat_strip_amiga_slot;
unsigned int oc_chat_strip_amiga_slots(const oc_chat_strip_amiga *strip,
    oc_chat_strip_amiga_slot *slots, unsigned int capacity);
void oc_chat_strip_amiga_counters(const oc_chat_strip_amiga *strip, unsigned long *paints,
    unsigned long *pictures_drawn);

/* Redraws the strip now. */
void oc_chat_strip_amiga_refresh(oc_chat_strip_amiga *strip);
/* Frees the copies (screen change, exit). Main task only. */
void oc_chat_strip_amiga_release(oc_chat_strip_amiga *strip);

/* --- Files for the chat (src/oc_chat_file_amiga.c, 0.9.35) -------------- */

/*
 * Files for the chat on the Amiga (0.9.35; the rules are in oc_chat_attach.h):
 *
 *   - dos.library for oc_chat_file_load: Lock, Examine (only regular
 *     files), OpenFromLock, bounded Read, Close;
 *   - the paths of a Workbench AppMessage: icons dropped on the chat
 *     window (WINDOW_AppWindow), each as its drawer's name plus its own;
 *   - the ASL file requester with multi-selection, on a DOS process of
 *     its own: the window keeps handling the worker, the timer and the
 *     Gateway while the requester is open (a requester on the window's
 *     task would stall every reply the worker waits for). Its answer
 *     arrives as one message on the requester's port.
 *
 * Nothing is written, no lock or file handle outlives a call, and the
 * paths stay inside AmiCrab: the status line, the strip and the wire only
 * ever see a file's own name (oc_chat_attach_label). The platform-free
 * rules (bounded reading, the status after a drop) are in oc_chat_attach.h.
 */

/* dos.library behind oc_chat_file_io (AllocVec MEMF_ANY for the bytes). */
void oc_chat_file_amiga_io(oc_chat_file_io *io);

/*
 * The paths of an AppMessage of the window (AMTYPE_APPWINDOW with
 * arguments): up to capacity into paths, in the order Workbench gave them.
 * *offered is every argument (also beyond capacity). An argument whose
 * path is too long or unnamed is passed as its plain name so it is still
 * reported. A drawer or volume becomes its own path (refused when read).
 */
unsigned int oc_chat_file_amiga_drop(const struct AppMessage *message,
    char paths[][OC_CHAT_FILE_PATH_CAPACITY], unsigned int capacity, unsigned int *offered);

/* --- The file requester (its own process) ------------------------------- */

typedef enum oc_chat_pick_status {
    OC_CHAT_PICK_IDLE = 0,
    /* The requester is open. */
    OC_CHAT_PICK_OPEN = 1
} oc_chat_pick_status;

typedef struct oc_chat_pick_answer {
    /* 1 chosen, 0 cancelled, -1 the requester could not be opened. */
    int status;
    unsigned int count;
    /* Every chosen file (also beyond OC_CHAT_FILE_BATCH). */
    unsigned int offered;
    char paths[OC_CHAT_FILE_BATCH][OC_CHAT_FILE_PATH_CAPACITY];
    /* The size the requester was left at (0.9.36; 0: not known). */
    long width;
    long height;
} oc_chat_pick_answer;

struct oc_chat_pick_message;

typedef struct oc_chat_pick_amiga {
    struct MsgPort *port;
    struct oc_chat_pick_message *message;
    oc_chat_pick_status status;
    /* The drawer chosen last (in memory only), where the next one opens. */
    char drawer[OC_CHAT_FILE_PATH_CAPACITY];
    /* The size the last one was left at (0.9.36, in memory only; 0: none
     * yet), offered to oc_chat_file_req_geometry for the next one. */
    long width;
    long height;
    /* Proof counters. */
    unsigned long opened;
    unsigned long answered;
} oc_chat_pick_amiga;

/* 0 without a port (then the requester cannot be offered). */
int oc_chat_pick_amiga_init(oc_chat_pick_amiga *pick);
/* The port's signal; 0 without one. */
unsigned long oc_chat_pick_amiga_sigmask(const oc_chat_pick_amiga *pick);
/*
 * Opens the multi-select requester on `screen` in `box` (screen
 * coordinates, oc_chat_file_req_geometry) with `title`. 0 when one is open
 * already or it could not be started (no memory, no process). The screen
 * must stay open until the answer arrived (oc_chat_pick_amiga_take).
 */
int oc_chat_pick_amiga_open(oc_chat_pick_amiga *pick, struct Screen *screen,
    const oc_chat_file_req_box *box, const char *title, const char *positive);
/* After the signal: 1 with the answer (the requester's process is gone). */
int oc_chat_pick_amiga_take(oc_chat_pick_amiga *pick, oc_chat_pick_answer *answer);
int oc_chat_pick_amiga_is_open(const oc_chat_pick_amiga *pick);
/* Exit: waits until an open requester was answered, then frees the port. */
void oc_chat_pick_amiga_close(oc_chat_pick_amiga *pick);

#endif
