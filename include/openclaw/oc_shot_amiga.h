#ifndef OPENCLAW_OC_SHOT_AMIGA_H
#define OPENCLAW_OC_SHOT_AMIGA_H

#include <exec/ports.h>
#include <exec/types.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>

#include "openclaw/oc_screen_grab_amiga.h"
#include "openclaw/oc_shot.h"
#include "openclaw/oc_shot_cx_amiga.h"
#include "openclaw/oc_shot_pick_amiga.h"
#include "openclaw/oc_shot_req_amiga.h"
#include "openclaw/oc_worker_amiga.h"

/*
 * AmiCrab's screenshots on AmigaOS (0.9.27): carries out what oc_shot's
 * flow names, one step at a time, with
 *
 *   oc_shot_cx_amiga    the global hotkey (Commodities broker),
 *   oc_shot_req_amiga   the options and review windows,
 *   oc_shot_pick_amiga  the front screen, the active window, the pick,
 *   oc_screen_grab_amiga the capture (shared with the node),
 *
 * and a worker process (oc_worker_amiga) for everything that takes time:
 * the delay, the redraw pauses and the capture with its PNG encoding. The
 * window's event loop only adds oc_shot_amiga_sigmask to its Wait() and
 * calls oc_shot_amiga_handle; the window stays usable throughout, and
 * Abbrechen (oc_shot_amiga_cancel) stops a countdown or a capture.
 *
 * The hotkey path touches nothing of the chat window before the picture
 * exists: the broker's message starts the capture process at once, no
 * status line or gadget changes meanwhile (the picture would show it),
 * and only the review brings the window back (also from its icon). Each
 * of the three keys captures its own mode at once (0.9.37), whatever the
 * saved defaults or a one-off Capture before said.
 *
 * The defaults (mode, delay, hide) change only by Apply in the options
 * requester (host.remember); Capture there uses its options once.
 *
 * The picture exists only in memory. It is handed to the window through
 * host.attach exactly once, on the review's Attach, for the chat that was
 * open when the capture started; on every other path it is freed here.
 * Nothing in this module talks to the Gateway.
 */

/* What the chat window does for a capture; all run on the window's task. */
typedef struct oc_shot_host {
    void *user;
    /*
     * The state at a trigger: the open chat's key, whether the window is
     * on a screen, whether nothing can be attached now. The key must stay
     * valid until the call returns.
     */
    void (*describe)(void *user, oc_shot_trigger *trigger);
    /* The window's screen (custom: it is the private own screen) and the
     * window itself (NULL while iconified or hidden). */
    struct Screen *(*screen)(void *user, int *custom, struct Window **window);
    /* Takes the window off its screen; 1 when it is gone. */
    int (*hide)(void *user);
    /* Brings the window back (from hiding or its icon), to the front and
     * active, with its screen in front. Returns 1 when the window is on a
     * screen afterwards; when it could not be opened the host must leave
     * the user a way back (its icon). */
    int (*show)(void *user);
    /* The status line (native charset). */
    void (*status)(void *user, const char *text);
    /* A failure the user must not miss: it stays readable (the transcript)
     * when the status line has long moved on. */
    void (*notice)(void *user, const char *text);
    /*
     * The reviewed picture for session_key's draft: takes the PNG out of
     * grab and owns it from then on (a refused picture is freed there).
     * Returns 0, or the text id of the refusal.
     */
    unsigned long (*attach)(void *user, const char *session_key, oc_screen_grab *grab);
    /* Apply in the options requester: these (mode, delay, hide) are the
     * defaults from now on; save them and nothing else. Returns 1 when
     * they were written to the settings, 0 when they hold until exit. */
    int (*remember)(void *user, const oc_shot_options *options);
    /* What the window may show of a capture (oc_shot_amiga_showing) may
     * have changed: apply the controls. */
    void (*changed)(void *user);
    /* SHOTLOG= proof hook: one line (may be NULL). */
    void (*log)(void *user, const char *line);
    /* SHOTLOG= proof hook: the options window's gadget boxes
     * (oc_shot_req_geometry), each time it opens (may be NULL). */
    void (*geometry)(void *user, const char *text);
} oc_shot_host;

/* What the worker process is given and gives back (the window writes the
 * inputs only while no worker runs and reads the results only after it
 * finished). */
typedef struct oc_shot_work {
    /* Wait this long first (1/50 s); counting: report the seconds left. */
    unsigned long wait_ticks;
    int counting;
    /* Then capture. */
    int grab;
    oc_shot_target target;
    /* The chat's private screen (NULL: none), kept open by the window. */
    struct Screen *own_screen;
    /* The largest frozen copy (0: the capture's own limit). */
    unsigned long freeze_limit;
    /* Results. */
    oc_screen_grab picture;
    int error;
    /* The front screen was not readable; the default public one was read. */
    int other_screen;
} oc_shot_work;

typedef struct oc_shot_amiga {
    oc_shot_host host;
    oc_shot_flow flow;
    /* The settings' options: the requester starts from them; the hotkeys
     * use only their key fields. */
    oc_shot_options options;
    oc_shot_cx cx;
    oc_shot_req req;
    oc_shot_pick pick;
    /* The notice on the front screen while a picture is encoded or a
     * countdown runs (oc_shot_cue_amiga.h). */
    oc_shot_notice notice;
    /* The cue of a press refused at the four-picture limit (0.9.33): its
     * own notice, its times, and whether the chat window had the input
     * when it opened. */
    oc_shot_notice refusal_notice;
    oc_shot_refusal refusal;
    int refusal_had_input;
    /* The mode of a hotkey press that waits for the cue to go (0.9.37). */
    oc_shot_mode refusal_mode;
    /* Proof hook (SHOTFAULT=NOFREEZE): the largest frozen copy in bytes;
     * 0, the default, leaves the capture's own limit. */
    unsigned long freeze_limit;
    struct MsgPort *port;
    oc_amiga_worker worker;
    oc_shot_work work;
    /* A worker was started and its result is not handled yet. It is
     * handled once the process has exited, with or without a last word. */
    int work_running;
    /* Its terminal event said "completed". */
    int work_completed;
    /* A picture is held (work.picture) until the review decides. */
    int have_picture;
    /* Why the capture failed (a text id; 0: the general text). */
    unsigned long failure;
    /* Apply could not write the settings (the end says so). */
    int apply_unsaved;
    /* When the running worker was started (1/50 s), and that it was given
     * up as stuck: the window is back and the user was told, once. */
    unsigned long work_started;
    int stalled;
    int open;
} oc_shot_amiga;

/* Creates the worker port; 0 when it cannot (no screenshots then; every
 * other call stays safe). */
int oc_shot_amiga_open(oc_shot_amiga *shot, const oc_shot_host *host);
/* The settings changed (also at start): the options to use from now on and
 * the hotkey's broker. Returns a text id to show (an unusable hotkey), or 0. */
unsigned long oc_shot_amiga_apply(oc_shot_amiga *shot, const oc_shot_options *options);

/* The signals of the broker, the worker and the open requester or pick. */
ULONG oc_shot_amiga_sigmask(const oc_shot_amiga *shot);
/* Handles whatever of them is pending; cheap when nothing is. */
void oc_shot_amiga_handle(oc_shot_amiga *shot);

/* The Screenshot button. */
void oc_shot_amiga_button(oc_shot_amiga *shot);
/* The menu item "Screenshot options" (0.9.37): the requester, also when
 * nothing can be captured now (Capture is then ghosted, Apply works). */
void oc_shot_amiga_settings(oc_shot_amiga *shot);
/* A capture is under way. */
int oc_shot_amiga_active(const oc_shot_amiga *shot);
/*
 * The watchdog, called now and then (every pass of the event loop and on
 * a timer while it returns 1): a wait or capture that is overdue
 * (oc_shot_work_overdue) is asked to stop, the chat window comes back and
 * the user is told, also when the worker never answers again. Returns 1
 * while a worker runs, so that the caller keeps a timer going.
 */
int oc_shot_amiga_tick(oc_shot_amiga *shot);
/*
 * The cue of a refused press, called on every pass of the event loop:
 * takes it away when its time is over and starts a capture that waited
 * for it to go (oc_shot_refusal). Returns the ticks until it has to be
 * called again (arm a timer for at most that), 0 when nothing is due.
 */
unsigned long oc_shot_amiga_cue_tick(oc_shot_amiga *shot);
/* The window may show it (lock Screenshot, offer Abbrechen); see
 * oc_shot_flow_visible. Not while the screen is being read. */
int oc_shot_amiga_showing(const oc_shot_amiga *shot);
/* Abbrechen: 1 when a capture was under way and is being cancelled. */
int oc_shot_amiga_cancel(oc_shot_amiga *shot);

/* Exit: cancels a capture, waits for the worker, frees a held picture,
 * closes the windows and removes the broker. */
void oc_shot_amiga_close(oc_shot_amiga *shot);

#endif
