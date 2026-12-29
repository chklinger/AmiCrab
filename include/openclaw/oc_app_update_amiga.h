#ifndef OPENCLAW_OC_APP_UPDATE_AMIGA_H
#define OPENCLAW_OC_APP_UPDATE_AMIGA_H

#include <exec/types.h>
#include <intuition/screens.h>

/*
 * The chat window's online update (0.9.38): what happens at the start
 * (the restart record, the scheduled check), the two menu items, the
 * offer, the consent, the progress and the restart. The window supplies
 * its screen, its status line, whether attachments would be lost, and a
 * way to quit; everything else lives here (src/oc_app_update_amiga.c).
 *
 *   start      the record of an earlier update is confirmed or undone
 *              (offline), then a check runs in the background when the
 *              schedule says so. An automatic check that finds nothing,
 *              or fails, only writes the status line; one that finds an
 *              update (not the ignored one) opens the offer.
 *   Check for updates ...   the same check, always; up to date and errors
 *              in a small window.
 *   Update options ...      schedule, source, URL, drawer, ignored update.
 *   offer      Update: download and install (refused while the draft has
 *              attachments, which the restart would lose; the text of the
 *              draft is kept as at every quit). Later: nothing. Ignore:
 *              the automatic check stops offering it.
 *   installed  the watchdog is started, then the window quits like Quit
 *              (the draft is saved); the watchdog starts the new AmiCrab.
 *              Attachments added meanwhile (or an open file requester)
 *              hold the restart until they are sent or removed (1.0.20).
 *
 * UPDATELOG=path (proof): one line per step, and "<path>.geo" with the
 * open update window's buttons.
 */

typedef struct oc_app_update_host {
    void *user;
    struct Screen *(*screen)(void *user, int *custom_screen);
    void (*status)(void *user, const char *text);
    /* Nonzero while a picture or file is attached somewhere. */
    int (*attachments)(void *user);
} oc_app_update_host;

/* Opaque (src/oc_app_update_amiga.c): the window includes only this. */
typedef struct oc_app_update oc_app_update;

/* install_dir: the AmiCrab drawer (absolute); arguments: the command line
 * the new AmiCrab gets after a restart; log_path: UPDATELOG= or "" (kept,
 * not copied). NULL without memory. */
oc_app_update *oc_app_update_new(const oc_app_update_host *host, const char *install_dir,
    const char *arguments, const char *log_path);
/* Record, then the scheduled check (call once the window is open). */
void oc_app_update_start(oc_app_update *update);
ULONG oc_app_update_sigmask(const oc_app_update *update);
void oc_app_update_handle(oc_app_update *update, ULONG signals);
void oc_app_update_menu_check(oc_app_update *update);
void oc_app_update_menu_options(oc_app_update *update);
/* 1 once the update is installed and the watchdog runs: quit now. */
int oc_app_update_wants_quit(const oc_app_update *update);
/* The same, called at every wakeup of the window's loop (1.0.20, B-W3):
 * an installed update whose restart waits for attachments starts the
 * watchdog here as soon as none would be lost any more. */
int oc_app_update_poll_quit(oc_app_update *update);
/* Closes the window and stops a job (exit). */
void oc_app_update_close(oc_app_update *update);
/* The very last thing before the process ends: the watchdog waits for
 * the restart port, which goes here; then the memory. NULL is ignored. */
void oc_app_update_free(oc_app_update *update);

#endif
