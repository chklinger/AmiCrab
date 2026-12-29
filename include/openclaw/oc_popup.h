#ifndef OPENCLAW_OC_POPUP_H
#define OPENCLAW_OC_POPUP_H

/*
 * Platform-free rules of the sidebar's right-click pop-up menu (AmigaOS
 * 3.2 ReAction has no pop-up menu class): where the small borderless
 * window goes, which entry lies under the pointer, how mouse, keyboard
 * and timer input end it, and which session row a right click targets.
 * The Amiga side (oc_popup_amiga.c, openclaw_app.c) opens, draws and
 * reads the windows; tests/test_popup.c pins these rules.
 *
 * Coordinates are pixels; the pop-up's own are relative to its window.
 */

/* Entries at most, and how long the menu waits for a choice
 * (IDCMP_INTUITICKS, about ten per second). */
#define OC_POPUP_ITEMS 2U
#define OC_POPUP_TIMEOUT_TICKS (30UL * 10UL)
/* The same 30 s as a hard deadline of the menu's own timer.device request
 * (DOS ticks, 50 per second; B-W10 #33). INTUITICKS only reach an active
 * window: a menu that never became active would otherwise wait forever. */
#define OC_POPUP_DEADLINE_TICKS (30UL * 50UL)

/* Frame and padding: a title row, a separator, then one row per entry. */
#define OC_POPUP_LINE_PAD 4
#define OC_POPUP_TITLE_PAD 12L
#define OC_POPUP_ITEM_PAD 20L

typedef struct oc_popup_place {
    long left;
    long top;
    long width;
    long height;
    /* Row height: the font height plus OC_POPUP_LINE_PAD. */
    int line;
} oc_popup_place;

/*
 * Places a menu for title and item text widths at a screen position: the
 * pointer lands on the title row, the menu stays on the screen (it moves
 * left/up first, then is clamped to 0). 0 for no entries or more than
 * OC_POPUP_ITEMS.
 */
int oc_popup_place_at(oc_popup_place *place, int font_height, long title_width,
    const long *item_widths, unsigned int count, long screen_x, long screen_y,
    long screen_width, long screen_height);

/* Top edge of entry index inside the pop-up. */
int oc_popup_item_top(int line, unsigned int index);

/* The entry under a pop-up position, or -1 (frame, title, below the
 * last entry). */
int oc_popup_item_at(long width, int x, int y, int line, unsigned int count);

typedef enum oc_popup_event {
    OC_POPUP_MOVE = 0,        /* pointer moved */
    OC_POPUP_SELECT_DOWN = 1, /* left button pressed */
    OC_POPUP_SELECT_UP = 2,   /* left button released */
    OC_POPUP_MENU_DOWN = 3,   /* right button pressed */
    OC_POPUP_MENU_UP = 4,     /* right button released */
    OC_POPUP_OTHER_BUTTON = 5,/* any other IDCMP_MOUSEBUTTONS code */
    OC_POPUP_INACTIVE = 6,    /* the pop-up lost activation */
    OC_POPUP_KEY = 7,         /* raw key code */
    OC_POPUP_TICK = 8,        /* IDCMP_INTUITICKS */
    OC_POPUP_INTERRUPT = 9,   /* a caller's signal (oc_popup_wake_split) */
    OC_POPUP_DEADLINE = 10    /* the menu's own timer: OC_POPUP_DEADLINE_TICKS */
} oc_popup_event;

/* Raw key codes the menu reacts to. */
#define OC_POPUP_KEY_ESCAPE 0x45U
#define OC_POPUP_KEY_RETURN 0x44U
#define OC_POPUP_KEY_ENTER 0x43U

typedef struct oc_popup_state {
    int hover;
    int result;
    int done;
    /* The right button went up once (a quick right click keeps the menu
     * open for a left click). */
    int released;
    unsigned long ticks;
    /* Ended by OC_POPUP_INTERRUPT: cancelled, whatever was hovered. */
    int interrupted;
} oc_popup_state;

void oc_popup_start(oc_popup_state *state);

/*
 * One input event. item is oc_popup_item_at for the event's position,
 * outside whether that position lies outside the pop-up, key the raw key
 * code (OC_POPUP_KEY only). Returns 1 when the hovered entry changed (the
 * pop-up is drawn again). state->done ends the menu with state->result
 * (an entry index or -1). OC_POPUP_INTERRUPT always cancels (result -1,
 * interrupted 1): no choice is taken while the caller has news.
 * OC_POPUP_DEADLINE always cancels too (result -1, not interrupted): it
 * also ends a menu that never got activation, ticks or input.
 */
int oc_popup_input(oc_popup_state *state, oc_popup_event event, int item,
    int outside, unsigned int key);

/*
 * The menu waits on its own port signal and on the caller's interrupt
 * signals (e.g. the chat worker's port). One wakeup's signals split into:
 * input (the pop-up's port has messages), interrupt (a caller signal came:
 * cancel the menu before reading any of its input, so a choice made at the
 * same moment is never acted on) and repost, the caller signals Wait()
 * consumed, to be set again so the caller's own Wait() dispatches them at
 * once. A bit in both masks belongs to the pop-up and is never reposted.
 */
typedef struct oc_popup_wake {
    int input;
    int interrupt;
    unsigned long repost;
} oc_popup_wake;

void oc_popup_wake_split(oc_popup_wake *wake, unsigned long received,
    unsigned long popup_mask, unsigned long interrupt_mask);

/*
 * The sidebar row under a right click. listbrowser.gadget reports no row
 * at a point, so the sidebar's render hook records where it drew each row
 * (top edge, height) and under which LISTBROWSER_Top. A click resolves to
 * a row only when exactly one row drawn under the current Top contains it
 * and all such rows agree with the visible node order on one row pitch;
 * anything else (a header, a gap, a list moved since it was drawn) is no
 * target, so a wrong chat is never acted on.
 */
typedef struct oc_popup_rows {
    const short *drawn_y;
    const short *drawn_h;
    const long *drawn_top;
    unsigned long count;  /* rows 1..count are session-tree rows */
} oc_popup_rows;

typedef struct oc_popup_hit {
    oc_popup_rows rows;
    long top;
    long visible;
    long ordinal;
    long ref_slot;
    long pitch;
    int ref_y;
    int y;
    int found;
    int failed;
} oc_popup_hit;

/*
 * Begins a hit test at window position (x, y). box_* is the tree gadget,
 * drawn_right the right edge the hook drew rows to, top/visible the tree's
 * LISTBROWSER_Top/_VPropVisible (visible 0: unknown). 0 when the position
 * or the list state rules out any row; oc_popup_hit_row then says -1.
 */
int oc_popup_hit_begin(oc_popup_hit *hit, const oc_popup_rows *rows, int x, int y,
    int box_left, int box_top, int box_height, int drawn_right, long top, long visible);

/* Every list node in order: hidden (LBFLG_HIDDEN) and its row number
 * (LBNA_UserData, 0 or out of range for non-session rows). 0 once the
 * outcome is fixed (no row); the caller may stop. */
int oc_popup_hit_node(oc_popup_hit *hit, int hidden, unsigned long data);

/* The row index (0-based) or -1. */
int oc_popup_hit_row(const oc_popup_hit *hit);

#endif
