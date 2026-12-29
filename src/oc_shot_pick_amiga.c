#include <string.h>

#include <exec/lists.h>
#include <graphics/clip.h>
#include <graphics/layers.h>
#include <graphics/rastport.h>
#include <intuition/intuition.h>
#include <intuition/intuitionbase.h>
#include <intuition/screens.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/layers.h>
#include <utility/hooks.h>

#include "openclaw/oc_shot_pick_amiga.h"
#include "openclaw/oc_text.h"

#define PICK_RAWKEY_ESCAPE 0x45U

struct Library *LayersBase = NULL;

static void copy_name(char *output, size_t capacity, const char *name)
{
    size_t length;
    if (output == NULL || capacity == 0U) return;
    length = name != NULL ? strlen(name) : 0U;
    if (length >= capacity) length = capacity - 1U;
    if (length != 0U) memcpy(output, name, length);
    output[length] = '\0';
}

/* The public name of a screen pointer; the pointer is only compared. */
static int public_name(const struct Screen *screen, char *name, size_t capacity)
{
    struct List *list;
    struct Node *node;
    int found;
    found = 0;
    list = LockPubScreenList();
    for (node = list->lh_Head; node->ln_Succ != NULL; node = node->ln_Succ) {
        if (((struct PubScreenNode *)node)->psn_Screen == screen && node->ln_Name != NULL &&
            strlen(node->ln_Name) < capacity) {
            copy_name(name, capacity, node->ln_Name);
            found = 1;
            break;
        }
    }
    UnlockPubScreenList();
    return found;
}

int oc_shot_front_screen(struct Screen *own, char *name, size_t capacity,
    struct Screen **owned)
{
    struct Screen *front;
    ULONG lock;
    if (name == NULL || capacity == 0U || owned == NULL) return 0;
    name[0] = '\0';
    *owned = NULL;
    lock = LockIBase(0UL);
    front = IntuitionBase->FirstScreen;
    UnlockIBase(lock);
    if (front == NULL) return 0;
    if (front == own) {
        *owned = own;
        return 1;
    }
    return public_name(front, name, capacity);
}

int oc_shot_active_window(struct Screen *own_screen, struct Window *own_window,
    oc_shot_rect *box, char *screen, size_t capacity, int *is_own)
{
    struct Window *window;
    struct Screen *window_screen;
    ULONG lock;
    if (box == NULL || screen == NULL || capacity == 0U || is_own == NULL) return 0;
    screen[0] = '\0';
    *is_own = 0;
    window_screen = NULL;
    /* The box is read while Intuition cannot close or move the window. */
    lock = LockIBase(0UL);
    window = IntuitionBase->ActiveWindow;
    if (window != NULL) {
        window_screen = window->WScreen;
        box->left = (long)window->LeftEdge;
        box->top = (long)window->TopEdge;
        box->width = (unsigned long)window->Width;
        box->height = (unsigned long)window->Height;
    }
    UnlockIBase(lock);
    if (window == NULL || window_screen == NULL) return 0;
    *is_own = own_window != NULL && window == own_window;
    if (window_screen == own_screen) return 1;
    return public_name(window_screen, screen, capacity);
}

/* --- The pick ------------------------------------------------------------- */

void oc_shot_pick_init(oc_shot_pick *pick)
{
    if (pick == NULL) return;
    memset(pick, 0, sizeof(*pick));
}

/* The dragged frame in complement mode: drawing it twice removes it. */
static void toggle_frame(oc_shot_pick *pick)
{
    struct RastPort *port;
    oc_shot_rect rect;
    long right;
    long bottom;
    port = pick->window->RPort;
    oc_shot_rect_from_drag(pick->x0, pick->y0, pick->x1, pick->y1, &rect);
    right = rect.left + (long)rect.width - 1L;
    bottom = rect.top + (long)rect.height - 1L;
    SetDrMd(port, COMPLEMENT);
    Move(port, rect.left, rect.top);
    Draw(port, right, rect.top);
    Draw(port, right, bottom);
    Draw(port, rect.left, bottom);
    Draw(port, rect.left, rect.top);
    /* A second line inside the first: one pixel is easily lost on a
     * high-resolution screen. */
    if (rect.width > 4UL && rect.height > 4UL) {
        Move(port, rect.left + 1L, rect.top + 1L);
        Draw(port, right - 1L, rect.top + 1L);
        Draw(port, right - 1L, bottom - 1L);
        Draw(port, rect.left + 1L, bottom - 1L);
        Draw(port, rect.left + 1L, rect.top + 1L);
    }
    pick->frame_drawn = !pick->frame_drawn;
}

static void erase_frame(oc_shot_pick *pick)
{
    if (pick->frame_drawn) toggle_frame(pick);
}

/* The front screen, kept until the pick closes: locked when it is public. */
static int take_front_screen(oc_shot_pick *pick, struct Screen *own)
{
    struct Screen *owned;
    if (!oc_shot_front_screen(own, pick->screen_name, sizeof(pick->screen_name), &owned)) return 0;
    if (owned != NULL) {
        pick->screen = owned;
        pick->locked = 0;
        return 1;
    }
    pick->screen = LockPubScreen((STRPTR)pick->screen_name);
    pick->locked = pick->screen != NULL;
    return pick->locked;
}

int oc_shot_pick_open(oc_shot_pick *pick, int pick_window, struct Screen *own)
{
    if (pick == NULL || pick->window != NULL) return 0;
    oc_shot_pick_init(pick);
    pick->pick_window = pick_window != 0;
    if (!take_front_screen(pick, own)) return 0;
    pick->window = OpenWindowTags(NULL,
        pick->locked ? WA_PubScreen : WA_CustomScreen, (ULONG)pick->screen,
        WA_Left, 0UL,
        WA_Top, 0UL,
        WA_Width, (ULONG)pick->screen->Width,
        WA_Height, (ULONG)pick->screen->Height,
        WA_Borderless, TRUE,
        WA_Activate, TRUE,
        WA_RMBTrap, TRUE,
        WA_ReportMouse, TRUE,
        WA_SimpleRefresh, TRUE,
        WA_NoCareRefresh, TRUE,
        /* Nothing is drawn over the screen: it stays visible as it is. */
        WA_BackFill, (ULONG)LAYERS_NOBACKFILL,
        WA_ScreenTitle, (ULONG)oc_text(pick->pick_window ?
            MSG_SHOT_SELECT_WINDOW : MSG_SHOT_SELECT_RECT),
        WA_IDCMP, IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_RAWKEY | IDCMP_INACTIVEWINDOW,
        TAG_END);
    if (pick->window == NULL) {
        oc_shot_pick_close(pick);
        return 0;
    }
    /* What to do, before the first click, on the screen itself. */
    oc_shot_cue_show(&pick->cue, pick->window, pick->screen,
        oc_text(pick->pick_window ? MSG_SHOT_HINT_WINDOW : MSG_SHOT_HINT_RECT));
    return 1;
}

ULONG oc_shot_pick_sigmask(const oc_shot_pick *pick)
{
    if (pick == NULL || pick->window == NULL) return 0UL;
    return 1UL << pick->window->UserPort->mp_SigBit;
}

/* Closes the frame window but keeps the screen for a window lookup. */
static void close_window(oc_shot_pick *pick)
{
    if (pick->window == NULL) return;
    erase_frame(pick);
    /* Every way out of a pick comes through here: nothing stays behind. */
    oc_shot_cue_remove(&pick->cue);
    CloseWindow(pick->window);
    oc_shot_cue_free(&pick->cue);
    pick->window = NULL;
}

void oc_shot_pick_close(oc_shot_pick *pick)
{
    if (pick == NULL) return;
    close_window(pick);
    if (pick->locked && pick->screen != NULL) UnlockPubScreen(NULL, pick->screen);
    pick->screen = NULL;
    pick->locked = 0;
    pick->dragging = 0;
}

/*
 * The box of the window at x/y, read under the screen's LayerInfo lock (a
 * window cannot close while it is held). A point on the screen's own bar
 * or on no window gives the whole screen.
 */
static void window_box_at(struct Screen *screen, long x, long y, oc_shot_rect *box)
{
    struct Layer *layer;
    box->left = 0L;
    box->top = 0L;
    box->width = (unsigned long)screen->Width;
    box->height = (unsigned long)screen->Height;
    LayersBase = OpenLibrary((STRPTR)"layers.library", 39UL);
    if (LayersBase == NULL) return;
    LockLayerInfo(&screen->LayerInfo);
    layer = WhichLayer(&screen->LayerInfo, (WORD)x, (WORD)y);
    if (layer != NULL && layer != screen->BarLayer && layer->Window != NULL) {
        const struct Window *window;
        window = (const struct Window *)layer->Window;
        box->left = (long)window->LeftEdge;
        box->top = (long)window->TopEdge;
        box->width = (unsigned long)window->Width;
        box->height = (unsigned long)window->Height;
    }
    UnlockLayerInfo(&screen->LayerInfo);
    CloseLibrary(LayersBase);
    LayersBase = NULL;
}

/* The select button went up at x1/y1: what was picked, if anything. */
static oc_shot_pick_result finish_drag(oc_shot_pick *pick, oc_shot_rect *box)
{
    erase_frame(pick);
    pick->dragging = 0;
    if (pick->pick_window) {
        /* The frame goes first, so the window below it is found. */
        close_window(pick);
        window_box_at(pick->screen, pick->x1, pick->y1, box);
        return OC_SHOT_PICK_DONE;
    }
    /* A click is no rectangle: the user may drag again. */
    if (oc_shot_drag_is_click(pick->x0, pick->y0, pick->x1, pick->y1)) return OC_SHOT_PICK_PENDING;
    oc_shot_rect_from_drag(pick->x0, pick->y0, pick->x1, pick->y1, box);
    return OC_SHOT_PICK_DONE;
}

/* One message of the frame window. */
static oc_shot_pick_result handle_message(oc_shot_pick *pick, ULONG class, UWORD code,
    long x, long y, oc_shot_rect *box)
{
    switch (class) {
    case IDCMP_MOUSEBUTTONS:
        if (code == SELECTDOWN) {
            /* The hint goes before anything is picked under it. */
            oc_shot_cue_hide_hint(&pick->cue);
            erase_frame(pick);
            pick->dragging = 1;
            pick->x0 = pick->x1 = x;
            pick->y0 = pick->y1 = y;
            if (!pick->pick_window) toggle_frame(pick);
        } else if (code == SELECTUP && pick->dragging) {
            pick->x1 = x;
            pick->y1 = y;
            return finish_drag(pick, box);
        } else if (code == MENUDOWN) {
            return OC_SHOT_PICK_CANCELLED;
        }
        break;
    case IDCMP_MOUSEMOVE:
        if (pick->dragging && !pick->pick_window && (x != pick->x1 || y != pick->y1)) {
            erase_frame(pick);
            pick->x1 = x;
            pick->y1 = y;
            toggle_frame(pick);
        }
        break;
    case IDCMP_RAWKEY:
        if (code == PICK_RAWKEY_ESCAPE) return OC_SHOT_PICK_CANCELLED;
        break;
    case IDCMP_INACTIVEWINDOW:
        return OC_SHOT_PICK_CANCELLED;
    default:
        break;
    }
    return OC_SHOT_PICK_PENDING;
}

oc_shot_pick_result oc_shot_pick_handle(oc_shot_pick *pick, oc_shot_rect *box,
    char *screen, size_t capacity)
{
    struct IntuiMessage *message;
    oc_shot_pick_result result;
    if (pick == NULL || pick->window == NULL || box == NULL) return OC_SHOT_PICK_PENDING;
    result = OC_SHOT_PICK_PENDING;
    while (result == OC_SHOT_PICK_PENDING &&
        (message = (struct IntuiMessage *)GetMsg(pick->window->UserPort)) != NULL) {
        ULONG class;
        UWORD code;
        long x;
        long y;
        class = message->Class;
        code = message->Code;
        x = (long)message->MouseX;
        y = (long)message->MouseY;
        ReplyMsg((struct Message *)message);
        /* The pointer may be reported beyond the screen's edge. */
        if (x < 0L) x = 0L;
        if (y < 0L) y = 0L;
        if (x >= (long)pick->screen->Width) x = (long)pick->screen->Width - 1L;
        if (y >= (long)pick->screen->Height) y = (long)pick->screen->Height - 1L;
        result = handle_message(pick, class, code, x, y, box);
    }
    if (result == OC_SHOT_PICK_PENDING) return result;
    if (result == OC_SHOT_PICK_DONE) copy_name(screen, capacity, pick->screen_name);
    oc_shot_pick_close(pick);
    return result;
}
