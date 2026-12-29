#ifndef OPENCLAW_OC_CHAT_SPLIT_AMIGA_H
#define OPENCLAW_OC_CHAT_SPLIT_AMIGA_H

#include <exec/types.h>
#include <intuition/classusr.h>
#include <intuition/intuition.h>
#include <utility/hooks.h>
#include <dos/dos.h>

#include "openclaw/oc_chat_split.h"

/*
 * The chat window's movable dividers on AmigaOS (rules: oc_chat_split.h).
 *
 *  - Two thin read-only space.gadget bars with a grip, one between the
 *    session tree and the conversation, one between the transcript and the
 *    status line above the composer (oc_chat_split_amiga_bar). A press on
 *    a bar or the layout spacing beside it reaches the window as
 *    IDCMP_MOUSEBUTTONS, so no gadget becomes active.
 *  - While the pointer is over a bar it is Intuition's east-west or
 *    north-south resize pointer (WA_PointerType, intuition.library 47);
 *    older Intuitions get a small sprite of the same shape (SetPointer).
 *  - During a drag a two pixel guide is drawn in COMPLEMENT mode into the
 *    window's RastPort: drawing it a second time at the same place restores
 *    every pixel, on chipset, AGA and RTG screens alike. Nothing is laid out
 *    before the button is released.
 *  - On release the weights of the two panes are changed with
 *    LAYOUT_ModifyChild and the root is laid out and drawn once
 *    (RethinkLayout). The gadgets are neither rebuilt nor reset: the
 *    composer's text, marking, cursor and the transcript's text, marking
 *    and view stay; the window reapplies its transcript anchor as after a
 *    resize (OC_CHAT_SPLIT_RELAYOUT).
 *  - The weights are kept per screen resolution in the global variable
 *    OpenClaw/AmiCrabLayout.prefs (ENV: and ENVARC:, SetVar), not in
 *    Companion.prefs: the settings window never sees or rewrites them.
 *
 * Proof logs (only with SCROLLLOG=): every divider event as a line in
 * <SCROLLLOG>.split and the bars' and panes' screen boxes in <SCROLLLOG>.sgeo
 * ("NAME X Y W H", replaced by rename) for the native proof.
 *
 * Everything lives in the window's oc_chat_split_amiga (oc_chat_split_amiga_new);
 * only the window's task calls these functions. The calls the window
 * itself makes are declared again in oc_chat_window_amiga.h.
 */

#define OC_CHAT_SPLIT_PATH_CAPACITY 200U

/* oc_chat_split_amiga_input's result bits. */
#define OC_CHAT_SPLIT_CONSUMED 1U
/* The root was laid out again: the transcript rewraps (as after NEWSIZE). */
#define OC_CHAT_SPLIT_RELAYOUT 2U

/* The panes a weight is asked for. */
enum {
    OC_CHAT_SPLIT_PANE_SIDEBAR = 0,
    OC_CHAT_SPLIT_PANE_DETAIL = 1,
    OC_CHAT_SPLIT_PANE_TRANSCRIPT = 2,
    OC_CHAT_SPLIT_PANE_COMPOSER = 3
};

typedef struct oc_chat_split_amiga {
    oc_split_ctl ctl;
    /* The bars as measured at the press of the current drag. */
    oc_split_frame drag_frame;
    oc_split_store store;
    /* The window's splits and least sizes (oc_chat_split_amiga_prepare). */
    oc_split_pos pos;
    oc_split_limits limits;
    unsigned long screen_width;
    unsigned long screen_height;
    unsigned long composer_height;
    /* layout.gadget's own least sizes of the panes at the last press
     * (LayoutLimits): the drag never goes below them. */
    long min_sidebar;
    long min_detail;
    long min_pane;
    /* The objects of the window built with them (NULL: none). */
    Object *root;
    Object *sidebar;
    Object *detail;
    Object *tree_bar;
    Object *transcript_pane;
    Object *composer_bar;
    Object *composer;
    Object *status;
    /* The window the pointer and the trap were last set on. */
    struct Window *window;
    struct Hook bar_hook;
    int rmb_saved;
    int rmb_trapped;
    /* The previous press on a bar (DoubleClick). */
    ULONG press_seconds;
    ULONG press_micros;
    /* Pre-V47 pointers (chip memory, 0: none yet). */
    UWORD *sprites[OC_SPLIT_BARS];
    /* Proof files. */
    char log_path[OC_CHAT_SPLIT_PATH_CAPACITY];
    char geo_path[OC_CHAT_SPLIT_PATH_CAPACITY];
    BPTR log;
    unsigned long commits;
    unsigned long saves;
} oc_chat_split_amiga;

/* A new divider state with the store loaded; proof_base is SCROLLLOG=
 * ("" or NULL: no proof files). NULL when memory is short. */
oc_chat_split_amiga *oc_chat_split_amiga_new(const char *proof_base);
/* Frees it (NULL: nothing); the window object is gone by then. */
void oc_chat_split_amiga_free(oc_chat_split_amiga *split);

/* Before the window object is built: the screen, the least sizes and the
 * splits kept for this resolution. */
void oc_chat_split_amiga_prepare(oc_chat_split_amiga *split, const oc_split_metrics *metrics);

/* A divider bar object (OC_SPLIT_TREE or OC_SPLIT_COMPOSER); NULL on failure. */
Object *oc_chat_split_amiga_bar(oc_chat_split_amiga *split, unsigned int bar);

/* CHILD_WeightedWidth/Height for a pane (OC_CHAT_SPLIT_PANE_*). */
ULONG oc_chat_split_amiga_weight(const oc_chat_split_amiga *split, unsigned int pane);
/* The composer's CHILD_MinHeight and CHILD_MaxHeight. */
ULONG oc_chat_split_amiga_composer_min(const oc_chat_split_amiga *split);
ULONG oc_chat_split_amiga_composer_max(const oc_chat_split_amiga *split);

/* The window object was built (objects filled) or not (all NULL). */
typedef struct oc_chat_split_objects {
    Object *root;
    Object *sidebar;
    Object *detail;
    Object *tree_bar;
    Object *transcript_pane;
    Object *composer_bar;
    Object *composer;
    Object *status;
} oc_chat_split_objects;
void oc_chat_split_amiga_objects(oc_chat_split_amiga *split, const oc_chat_split_objects *objects);

/* The window opened (or reopened after iconify): proof line and boxes. */
void oc_chat_split_amiga_opened(oc_chat_split_amiga *split, struct Window *window);

/* One IntuiMessage from the window's IDCMP hook; OC_CHAT_SPLIT_* bits. */
unsigned int oc_chat_split_amiga_input(oc_chat_split_amiga *split, struct Window *window,
    const struct IntuiMessage *message);

/* The window was resized, iconified or is closing: a drag is dropped, the
 * guide erased (when window is still open) and the pointer reset. */
void oc_chat_split_amiga_lost(oc_chat_split_amiga *split, struct Window *window);

/* After WMHI_NEWSIZE: lost, then the new boxes for the proof. */
void oc_chat_split_amiga_resized(oc_chat_split_amiga *split, struct Window *window);


#endif
