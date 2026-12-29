#ifndef OPENCLAW_OC_SHOT_CUE_AMIGA_H
#define OPENCLAW_OC_SHOT_CUE_AMIGA_H

#include <exec/types.h>
#include <graphics/gfx.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>

#include "openclaw/oc_shot.h"

/*
 * What the user sees before the first click of a pick (0.9.29): a
 * crosshair pointer and a framed hint on the screen that is picked on
 * ("Drag an area   Esc: Cancel"). Both belong to the pick's window
 * (oc_shot_pick_amiga), which covers that screen and takes its input, so
 * a click or drag on the hint works like anywhere else.
 *
 * Nothing of it can reach a screenshot or stay behind:
 *  - the hint is drawn into the pick window only after the pixels under
 *    it were copied into a bitmap of the screen's own format, and is
 *    taken away by copying them back (exact on chipset and RTG screens;
 *    while the pick window is open nothing else can draw there). Without
 *    memory for that copy there is no hint;
 *  - the pointer is an Intuition sprite pointer of the pick window
 *    (SetPointer: the classic call works on chipset, AGA and RTG) and is
 *    never part of the screen's bitmap; it ends with ClearPointer.
 * The hint goes at the first press of the select button, so that it does
 * not cover what is picked; the pointer stays until the pick ends.
 *
 * Order for the owner: oc_shot_cue_show once the window is open;
 * oc_shot_cue_hide_hint at the first press; oc_shot_cue_remove before
 * CloseWindow() on every path; oc_shot_cue_free after it.
 */
typedef struct oc_shot_cue {
    struct Window *window;
    /* The sprite in chip memory while the pointer is set (NULL: none). */
    UWORD *pointer;
    /* The pixels under the hint while it is shown (NULL: no hint). */
    struct BitMap *saved;
    /* Where the hint is (was); width 0 when it was never shown. */
    oc_shot_rect box;
} oc_shot_cue;

void oc_shot_cue_init(oc_shot_cue *cue);
/* Pointer and hint (native-charset text) on the pick window of screen. */
void oc_shot_cue_show(oc_shot_cue *cue, struct Window *window, struct Screen *screen,
    const char *text);
/* Takes the hint away (the pixels are as before); safe to repeat. */
void oc_shot_cue_hide_hint(oc_shot_cue *cue);
/* Before the window closes: the hint away, the pointer cleared. */
void oc_shot_cue_remove(oc_shot_cue *cue);
/* After the window closed: the sprite's memory. */
void oc_shot_cue_free(oc_shot_cue *cue);

/*
 * The notice: a small framed text ("Screenshot taken") on the screen in
 * front, in a window that is not activated and takes no input, so the
 * program in front keeps its focus. It is only shown while it cannot
 * reach a picture (after the screen was frozen, or during a countdown
 * that still has more than a second to go) and is closed before the
 * review opens and on every other way out.
 */
typedef struct oc_shot_notice {
    struct Window *window;
    oc_shot_rect box;
} oc_shot_notice;

/* On screen (custom: a private screen the caller keeps open; else a
 * public screen the caller holds locked during the call). 1 when shown. */
int oc_shot_notice_open(oc_shot_notice *notice, struct Screen *screen, int custom,
    const char *text);
/* Another text in the open notice (a countdown); it should not be longer
 * than the one it was opened with. */
void oc_shot_notice_text(oc_shot_notice *notice, const char *text);
/* Safe when not open. */
void oc_shot_notice_close(oc_shot_notice *notice);

#endif
