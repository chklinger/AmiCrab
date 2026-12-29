#ifndef OPENCLAW_OC_CHAT_WINDOW_AMIGA_H
#define OPENCLAW_OC_CHAT_WINDOW_AMIGA_H

#include <stddef.h>

#include <exec/ports.h>
#include <exec/lists.h>
#include <intuition/classusr.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <libraries/gadtools.h>
#include <utility/hooks.h>
#include <workbench/workbench.h>

#include "openclaw/oc_chat_icons.h"
#include "openclaw/oc_chat_window.h"

/*
 * The chat window's ReAction object tree (window.class with its layout,
 * string, listbrowser, space, scroller, button and texteditor gadgets) and
 * its menu, built from what the window passes in (oc_chat_window.h for the
 * box and the locked controls). The window keeps the object, the opened
 * window and the gadget pointers this fills in; nothing here is global.
 */

/* The Project and Edit menus; labels from the catalog, shortcuts fixed. */
#define OC_CHAT_MENU_ITEMS 14U
typedef struct oc_chat_window_menu {
    struct NewMenu items[OC_CHAT_MENU_ITEMS];
} oc_chat_window_menu;

/* Fills the menu with the current catalog's labels (before the window opens). */
void oc_chat_window_amiga_menu_init(oc_chat_window_menu *menu);

/*
 * The movable tree and composer dividers (0.9.36): the window keeps them
 * by pointer and hands every IDCMP message to them first. Declared here as
 * well as in oc_chat_split_amiga.h (identically) so the window needs no
 * further header; the module's rules and builder calls are there.
 */
struct oc_chat_split_amiga;
/* oc_chat_split_amiga_input's result bits. */
#define OC_CHAT_SPLIT_CONSUMED 1U
/* The root was laid out again: the transcript rewraps (as after NEWSIZE). */
#define OC_CHAT_SPLIT_RELAYOUT 2U
struct oc_chat_split_amiga *oc_chat_split_amiga_new(const char *proof_base);
void oc_chat_split_amiga_free(struct oc_chat_split_amiga *split);
void oc_chat_split_amiga_opened(struct oc_chat_split_amiga *split, struct Window *window);
unsigned int oc_chat_split_amiga_input(struct oc_chat_split_amiga *split, struct Window *window,
    const struct IntuiMessage *message);
void oc_chat_split_amiga_lost(struct oc_chat_split_amiga *split, struct Window *window);
void oc_chat_split_amiga_resized(struct oc_chat_split_amiga *split, struct Window *window);

typedef struct oc_chat_window_spec {
    struct Screen *screen;
    /* screen is the app's own screen (full screen, no drag/size/iconify). */
    int own_screen;
    /* Remembered Workbench box (Companion.prefs). */
    oc_chat_window_saved saved;
    /* Shown in the screen title bar while the window is active. */
    const char *screen_title;
    struct Hook *idcmp_hook;
    struct MsgPort *app_port;
    /* The AppIcon for iconify; freed here when no window can be built. */
    struct DiskObject *icon;
    oc_chat_window_menu *menu;
    /* The sidebar's rows, the transcript's render hook, the LED's pen. */
    struct List *sidebar_labels;
    struct Hook *transcript_hook;
    ULONG led_pen;
    /* Initial texts (the window must keep them while it exists). */
    const char *title;
    const char *status;
    const char *composer;
    /* The screenshot strip (0.9.32): its render hook and height. */
    struct Hook *strip_hook;
    unsigned int strip_height;
    /* Icons dropped on the window (0.9.35): with a hook the window is a
     * Workbench AppWindow (not on the own screen, which Workbench does not
     * show); window.class calls it with each AppMessage. */
    struct Hook *app_msg_hook;
    /* The movable dividers (0.9.36): their bars, weights and least sizes. */
    struct oc_chat_split_amiga *split;
    /* The attachment row's icons (0.9.40), released and pressed, per
     * button (camera, pages, trash; oc_chat_icons_amiga); NULL keeps the
     * words. The images must live as long as the window object. */
    struct Image *attach_images[OC_CHAT_ICONS][2];
} oc_chat_window_spec;

/* The window object (not opened yet) and its gadgets; NULL when it could
 * not be built (gadgets are then undefined). */
Object *oc_chat_window_amiga_create(const oc_chat_window_spec *spec,
    struct Gadget *gadgets[OC_GID_LAST]);

/*
 * Applies oc_chat_window_controls to the gadgets. GA_Disabled is sent only
 * on a real change (shown: 0 unknown, 1 enabled, 2 disabled per gadget):
 * re-sending an unchanged GA_Disabled to the active composer is the
 * suspected cause of it losing the input focus, after which plain keys
 * reach the window's _Senden/_Abbrechen/_Leeren shortcuts. The gadgets
 * keep their state across iconify, so the cache stays valid.
 */
void oc_chat_window_amiga_controls(struct Gadget *gadgets[OC_GID_LAST], struct Window *window,
    unsigned char shown[OC_GID_LAST], const oc_chat_controls_input *input);


/*
 * The chat window's input on AmigaOS (the rules are in oc_chat_window.h):
 *
 *  - reading an IntuiMessage from the window's IDCMP hook into an
 *    oc_chat_input_event (class, key code, right press, pointer, and
 *    ReAction's LAYOUT_RequestRefresh/LAYOUT_RequestLayout tags), and the
 *    session tree's box;
 *  - the window's WFLG_RMBTRAP flag (changed under Forbid);
 *  - the clipboard: plain text as IFF FTXT/CHRS on clipboard.device unit 0.
 *    iffparse.library (IFFParseBase, defined here), the clipboard handle
 *    and the IFF handle exist only during one oc_chat_input_amiga_clip_write
 *    call and are released on every path, in reverse order;
 *  - Copy and Paste of the composer through texteditor.gadget's own
 *    clipboard commands (COPY, PASTE).
 *
 * The window and its gadgets belong to the window (openclaw_app.c); they are
 * passed to every call. Nothing here keeps state between calls; the
 * library base exists only during one write.
 */

void oc_chat_input_amiga_read(const struct IntuiMessage *message, oc_chat_input_event *event);
/* The tree gadget's box (NULL: none). */
void oc_chat_input_amiga_box(const struct Gadget *gadget, oc_chat_input_box *box);
/* Sets (trap = OC_CHAT_INPUT_TRAP_SET) or clears WFLG_RMBTRAP. */
void oc_chat_input_amiga_trap(struct Window *window, oc_chat_input_trap trap);

/* Writes length bytes of text as IFF FTXT/CHRS to clipboard unit 0;
 * 1 when the whole form was written. */
int oc_chat_input_amiga_clip_write(const char *text, size_t length);
/* The composer has marked text. */
int oc_chat_input_amiga_composer_marked(struct Gadget *composer);
/* The composer copies its marked text to the clipboard; 1 on success. */
int oc_chat_input_amiga_composer_copy(struct Window *window, struct Gadget *composer);
/* Activates the composer in root's layout and pastes the clipboard there;
 * 1 on success. */
int oc_chat_input_amiga_composer_paste(struct Window *window, struct Gadget *root,
    struct Gadget *composer);

#endif
