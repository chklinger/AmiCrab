#ifndef OPENCLAW_OC_POPUP_AMIGA_H
#define OPENCLAW_OC_POPUP_AMIGA_H

#include <exec/types.h>
#include <intuition/intuition.h>

#include "openclaw/oc_popup.h"

/*
 * A small native pop-up menu at a screen position (AmigaOS 3.2 ReAction
 * has no pop-up menu class), placed and driven by oc_popup.h. The title
 * names the target; entries are chosen by releasing the right button on
 * one or by clicking it. Escape, a click elsewhere, the menu losing
 * activation, or 30 s without a choice cancel it. The 30 s are a
 * timer.device request of the menu's own (B-W10 #33), so they also end a
 * menu that never became active (no INTUITICKS, no INACTIVEWINDOW); when
 * that timer cannot be opened the menu is not shown (-1).
 *
 * Modal and self-contained: the borderless window, the screen's DrawInfo
 * and the timer (its port, signal bit and request) exist only during the
 * call and are released before it returns. The menu uses the parent
 * window's screen and font.
 *
 * It never holds up the caller's work: any of interrupt_signals (e.g. the
 * chat worker's port) cancels it at once, before its input is read, and
 * is set again for the caller's own Wait(); one already pending keeps it
 * from opening. Nothing is dispatched inside the call (no reentrancy).
 * Signals outside interrupt_signals stay pending for the caller.
 */

/* Proof hook: called with the open pop-up after its first draw, and with
 * NULL (line 0, count 0) once it is closed again. */
typedef void (*oc_popup_shown_fn)(void *user, const struct Window *popup,
    int line, unsigned int count);

/* The chosen entry index, or -1 (cancelled, no parent window, no memory).
 * *interrupted (may be NULL) is 1 when interrupt_signals ended it. */
int oc_popup_amiga_run(struct Window *parent, WORD screen_x, WORD screen_y,
    const char *title, const char *const *items, unsigned int count,
    ULONG interrupt_signals, int *interrupted, oc_popup_shown_fn shown, void *user);

#endif
