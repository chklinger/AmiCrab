#ifndef OPENCLAW_OC_CHAT_SCREEN_AMIGA_H
#define OPENCLAW_OC_CHAT_SCREEN_AMIGA_H

#include <intuition/screens.h>

#include "openclaw/oc_app_proof_amiga.h"
#include "openclaw/oc_screen_mode.h"

/*
 * The chat window's screen and its lifetime: the private own screen in
 * the stored (or SCREENMODE=) mode, checked against what graphics.library
 * reports first, or the locked default public screen (the Workbench). It
 * also keeps why the last start fell back to the Workbench, for the
 * status line, the transcript, the screen title and the Einstellungen
 * Chat page. The mode rules are oc_screen_mode's; the window opens on
 * `screen` and is closed before oc_chat_screen_amiga_release.
 */
typedef struct oc_chat_screen_amiga {
    /* The window's screen: own or locked (NULL before and after). */
    struct Screen *screen;
    /* The private screen while it is open. */
    struct Screen *own;
    /* screen is the locked default public screen. */
    int locked;
    /* Why the last start used the Workbench ("" when it did not). */
    char note[OC_SCREEN_MESSAGE_CAPACITY];
    /* The window's screen title (the note after a fallback). */
    char title[OC_SCREEN_MESSAGE_CAPACITY];
} oc_chat_screen_amiga;

/* Nothing open; the title is the catalog's screen title. */
void oc_chat_screen_amiga_init(oc_chat_screen_amiga *display);

/* Opens the own screen in mode (SCREENLOG= plan and result lines) and
 * makes it the window's screen. Anything else than OC_SCREEN_OK leaves no
 * screen; open_error is the SA_ErrorCode of a refused OpenScreen. */
oc_screen_result oc_chat_screen_amiga_open_own(oc_chat_screen_amiga *display,
    const oc_screen_mode *mode, oc_app_proof_amiga *proof, long *open_error);

/* The window could not open on the own screen: close it again. */
void oc_chat_screen_amiga_drop_own(oc_chat_screen_amiga *display, oc_app_proof_amiga *proof);

/* Records the fallback reason (note and screen title, SCREENLOG=). */
void oc_chat_screen_amiga_fallback(oc_chat_screen_amiga *display, oc_screen_result result,
    long open_error, oc_app_proof_amiga *proof);

/* Locks the default public screen as the window's screen; 0 when none. */
int oc_chat_screen_amiga_lock_workbench(oc_chat_screen_amiga *display);
/* Unlocks it again after the window failed to open there. */
void oc_chat_screen_amiga_unlock_workbench(oc_chat_screen_amiga *display);

/* Exit, after every window on it is closed and its pens are released. */
void oc_chat_screen_amiga_release(oc_chat_screen_amiga *display, oc_app_proof_amiga *proof);

#endif
