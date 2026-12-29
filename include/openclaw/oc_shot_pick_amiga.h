#ifndef OPENCLAW_OC_SHOT_PICK_AMIGA_H
#define OPENCLAW_OC_SHOT_PICK_AMIGA_H

#include <stddef.h>

#include <exec/types.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>

#include "openclaw/oc_shot.h"
#include "openclaw/oc_shot_cue_amiga.h"

/*
 * Where a screenshot is taken (0.9.27): the frontmost screen, the active
 * window's box, and the pick the user makes with the mouse (a rectangle
 * or a window). Nothing here reads pixels (oc_screen_grab_amiga) or
 * decides the order of a capture (oc_shot.h).
 *
 * Other programs' screens and windows are only looked at while Intuition
 * cannot close them: a screen through its public-screen lock, a window's
 * box under LockIBase or the screen's LayerInfo lock. A pointer read under
 * LockIBase is afterwards only compared, never followed.
 *
 * layers.library (LayersBase, defined in this module) is opened for one
 * window lookup. The program's IntuitionBase and GfxBase must be open.
 */

/*
 * The frontmost screen. With own (the chat's private screen, which the
 * caller keeps open) in front, *owned is that screen and name is "". Else
 * 1 and its public name when it is a public screen, 0 when it is neither
 * (name "", *owned NULL): only the default public screen can be read then.
 */
int oc_shot_front_screen(struct Screen *own, char *name, size_t capacity,
    struct Screen **owned);

/*
 * The active window's box on its screen. 0 when there is none or its
 * screen is neither public nor own. is_own: it is `own_window` (the chat
 * window); screen: the public name ("" for the own screen).
 */
int oc_shot_active_window(struct Screen *own_screen, struct Window *own_window,
    oc_shot_rect *box, char *screen, size_t capacity, int *is_own);

/* --- The pick ------------------------------------------------------------- */

typedef enum oc_shot_pick_result {
    /* Still picking. */
    OC_SHOT_PICK_PENDING = 0,
    /* A rectangle or window box was picked. */
    OC_SHOT_PICK_DONE = 1,
    /* Escape, the right mouse button, or the frame lost the input. */
    OC_SHOT_PICK_CANCELLED = 2
} oc_shot_pick_result;

/*
 * A borderless window over the whole front screen that draws nothing but
 * the dragged frame (no backfill: the screen stays visible below it, and
 * stays as it is until the pick ends). The screen's title bar shows what
 * to do.
 */
typedef struct oc_shot_pick {
    struct Window *window;
    struct Screen *screen;
    /* screen is locked as a public screen (else it is the own screen). */
    int locked;
    char screen_name[OC_SHOT_SCREEN_CAPACITY];
    /* Pick a window by a click instead of dragging a rectangle. */
    int pick_window;
    int dragging;
    int frame_drawn;
    /* The crosshair pointer and the hint before the first click. */
    oc_shot_cue cue;
    long x0;
    long y0;
    long x1;
    long y1;
} oc_shot_pick;

void oc_shot_pick_init(oc_shot_pick *pick);
/* Opens the frame on the front screen (own: see oc_shot_front_screen);
 * 0 when that screen cannot be used or the window does not open. */
int oc_shot_pick_open(oc_shot_pick *pick, int pick_window, struct Screen *own);
ULONG oc_shot_pick_sigmask(const oc_shot_pick *pick);
/*
 * Handles the frame's input. On DONE the frame is closed and box/screen
 * hold the result ("" for the own screen); on CANCELLED it is closed too.
 */
oc_shot_pick_result oc_shot_pick_handle(oc_shot_pick *pick, oc_shot_rect *box,
    char *screen, size_t capacity);
/* Closes the frame and releases the screen; safe when not open. */
void oc_shot_pick_close(oc_shot_pick *pick);

#endif
