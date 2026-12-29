#include <string.h>

#include <exec/ports.h>
#include <graphics/rastport.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>

#include "openclaw/oc_chat_timer_amiga.h"
#include "openclaw/oc_popup_amiga.h"

static void draw(struct Window *popup, const UWORD *pens, const char *title,
    const char *const *items, unsigned int count, WORD line, int hover)
{
    struct RastPort *rp;
    unsigned int i;
    WORD y;
    rp = popup->RPort;
    SetDrMd(rp, JAM1);
    SetAPen(rp, (ULONG)pens[BACKGROUNDPEN]);
    RectFill(rp, 0, 0, (WORD)(popup->Width - 1), (WORD)(popup->Height - 1));
    /* A raised frame like a menu: shine top/left, shadow bottom/right. */
    SetAPen(rp, (ULONG)pens[SHINEPEN]);
    Move(rp, 0, (WORD)(popup->Height - 1));
    Draw(rp, 0, 0);
    Draw(rp, (WORD)(popup->Width - 1), 0);
    SetAPen(rp, (ULONG)pens[SHADOWPEN]);
    Draw(rp, (WORD)(popup->Width - 1), (WORD)(popup->Height - 1));
    Draw(rp, 0, (WORD)(popup->Height - 1));
    /* Title: the exact target the entries act on. */
    SetAPen(rp, (ULONG)pens[HIGHLIGHTTEXTPEN]);
    Move(rp, 6, (WORD)(3 + (line - rp->TxHeight) / 2 + rp->TxBaseline));
    Text(rp, (STRPTR)title, (ULONG)strlen(title));
    SetAPen(rp, (ULONG)pens[SHADOWPEN]);
    Move(rp, 2, (WORD)(3 + line));
    Draw(rp, (WORD)(popup->Width - 3), (WORD)(3 + line));
    for (i = 0U; i < count; i++) {
        y = (WORD)oc_popup_item_top((int)line, i);
        if ((int)i == hover) {
            SetAPen(rp, (ULONG)pens[FILLPEN]);
            RectFill(rp, 2, y, (WORD)(popup->Width - 3), (WORD)(y + line - 1));
        }
        SetAPen(rp, (ULONG)pens[(int)i == hover ? FILLTEXTPEN : TEXTPEN]);
        Move(rp, 10, (WORD)(y + (line - rp->TxHeight) / 2 + rp->TxBaseline));
        Text(rp, (STRPTR)items[i], (ULONG)strlen(items[i]));
    }
}

static oc_popup_event button_event(UWORD code)
{
    if (code == SELECTDOWN) return OC_POPUP_SELECT_DOWN;
    if (code == SELECTUP) return OC_POPUP_SELECT_UP;
    if (code == MENUDOWN) return OC_POPUP_MENU_DOWN;
    if (code == MENUUP) return OC_POPUP_MENU_UP;
    return OC_POPUP_OTHER_BUTTON;
}

int oc_popup_amiga_run(struct Window *parent, WORD screen_x, WORD screen_y,
    const char *title, const char *const *items, unsigned int count,
    ULONG interrupt_signals, int *interrupted, oc_popup_shown_fn shown, void *user)
{
    struct Screen *screen;
    struct DrawInfo *info;
    struct Window *popup;
    struct RastPort *measure;
    struct IntuiMessage *message;
    oc_popup_place place;
    oc_popup_state state;
    oc_popup_wake wake;
    oc_chat_timer_amiga deadline;
    long item_widths[OC_POPUP_ITEMS];
    unsigned int i;
    ULONG popup_signal;
    ULONG deadline_signal;
    ULONG received;
    WORD line;
    if (interrupted != NULL) *interrupted = 0;
    if (parent == NULL || count == 0U || count > OC_POPUP_ITEMS) return -1;
    /* News already waiting: not opened at all (read only, not consumed). */
    if ((SetSignal(0UL, 0UL) & interrupt_signals) != 0UL) {
        if (interrupted != NULL) *interrupted = 1;
        return -1;
    }
    screen = parent->WScreen;
    measure = parent->RPort;
    for (i = 0U; i < count; i++)
        item_widths[i] = (long)TextLength(measure, (STRPTR)items[i], (ULONG)strlen(items[i]));
    if (!oc_popup_place_at(&place, (int)measure->TxHeight,
            (long)TextLength(measure, (STRPTR)title, (ULONG)strlen(title)),
            item_widths, count, (long)screen_x, (long)screen_y,
            (long)screen->Width, (long)screen->Height))
        return -1;
    line = (WORD)place.line;
    /* B-W10 (#33): the 30 s limit must not depend on INTUITICKS, which
     * only an active window gets. The menu's own timer request ends it
     * even when it never became active; without one it is not opened
     * (fail closed: no menu that could hold the caller indefinitely). */
    memset(&deadline, 0, sizeof(deadline));
    if (!oc_chat_timer_amiga_open(&deadline)) {
        oc_chat_timer_amiga_close(&deadline);
        return -1;
    }
    info = GetScreenDrawInfo(screen);
    if (info == NULL) {
        oc_chat_timer_amiga_close(&deadline);
        return -1;
    }
    popup = OpenWindowTags(NULL,
        WA_CustomScreen, (ULONG)screen,
        WA_Left, (ULONG)place.left,
        WA_Top, (ULONG)place.top,
        WA_Width, (ULONG)place.width,
        WA_Height, (ULONG)place.height,
        WA_Borderless, TRUE,
        WA_Activate, TRUE,
        WA_RMBTrap, TRUE,
        WA_SmartRefresh, TRUE,
        WA_ReportMouse, TRUE,
        WA_IDCMP, IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_INACTIVEWINDOW |
            IDCMP_RAWKEY | IDCMP_INTUITICKS,
        TAG_END);
    if (popup == NULL) {
        FreeScreenDrawInfo(screen, info);
        oc_chat_timer_amiga_close(&deadline);
        return -1;
    }
    if (measure->Font != NULL) SetFont(popup->RPort, measure->Font);
    oc_popup_start(&state);
    draw(popup, info->dri_Pens, title, items, count, line, state.hover);
    if (shown != NULL) shown(user, popup, (int)line, count);
    popup_signal = 1UL << popup->UserPort->mp_SigBit;
    deadline_signal = oc_chat_timer_amiga_sigmask(&deadline);
    oc_chat_timer_amiga_arm(&deadline, OC_POPUP_DEADLINE_TICKS);
    while (!state.done) {
        /* Other signals than these stay pending for the caller; the
         * deadline's bit is the menu's own (a fresh port's). */
        received = Wait(popup_signal | deadline_signal | interrupt_signals);
        oc_popup_wake_split(&wake, (unsigned long)received,
            (unsigned long)(popup_signal | deadline_signal), (unsigned long)interrupt_signals);
        if (wake.interrupt) {
            /* Cancelled before any of the menu's input is read; the
             * caller's Wait() sees its signals again at once. */
            SetSignal((ULONG)wake.repost, (ULONG)wake.repost);
            (void)oc_popup_input(&state, OC_POPUP_INTERRUPT, -1, 0, 0U);
            break;
        }
        while (!state.done && (message = (struct IntuiMessage *)GetMsg(popup->UserPort)) != NULL) {
            ULONG class;
            UWORD code;
            WORD x;
            WORD y;
            int item;
            int outside;
            oc_popup_event event;
            class = message->Class;
            code = message->Code;
            x = message->MouseX;
            y = message->MouseY;
            ReplyMsg((struct Message *)message);
            item = oc_popup_item_at((long)popup->Width, (int)x, (int)y, (int)line, count);
            outside = x < 0 || y < 0 || x >= popup->Width || y >= popup->Height;
            if (class == IDCMP_MOUSEMOVE) event = OC_POPUP_MOVE;
            else if (class == IDCMP_MOUSEBUTTONS) event = button_event(code);
            else if (class == IDCMP_INACTIVEWINDOW) event = OC_POPUP_INACTIVE;
            else if (class == IDCMP_RAWKEY) event = OC_POPUP_KEY;
            else if (class == IDCMP_INTUITICKS) event = OC_POPUP_TICK;
            else continue;
            if (oc_popup_input(&state, event, item, outside, (unsigned int)code))
                draw(popup, info->dri_Pens, title, items, count, line, state.hover);
        }
        /* Input read first: a choice made at the deadline still counts. */
        if (!state.done && (received & deadline_signal) != 0UL &&
                oc_chat_timer_amiga_take(&deadline))
            (void)oc_popup_input(&state, OC_POPUP_DEADLINE, -1, 0, 0U);
    }
    CloseWindow(popup);
    FreeScreenDrawInfo(screen, info);
    /* Aborts and collects a request still pending, then frees it all. */
    oc_chat_timer_amiga_close(&deadline);
    if (shown != NULL) shown(user, NULL, 0, 0U);
    if (interrupted != NULL) *interrupted = state.interrupted;
    return state.result;
}
