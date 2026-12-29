#include <stdio.h>
#include <string.h>

#include <exec/memory.h>
#include <graphics/rastport.h>
#include <graphics/text.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <gadgets/listbrowser.h>
#include <utility/hooks.h>

#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/listbrowser.h>
#include <clib/alib_protos.h>

#include "openclaw/oc_popup.h"
#include "openclaw/oc_roster_fill.h"
#include "openclaw/oc_roster_fill_amiga.h"
#include "openclaw/oc_sidebar_amiga.h"
#include "openclaw/oc_text.h"

/* LBNA_Flags of a tree row (oc_sidebar_row_flags). */
static ULONG node_flags(unsigned int flags)
{
    ULONG result;
    result = 0UL;
    if ((flags & OC_SIDEBAR_ROW_HAS_CHILDREN) != 0U) result |= LBFLG_HASCHILDREN;
    if ((flags & OC_SIDEBAR_ROW_SHOW_CHILDREN) != 0U) result |= LBFLG_SHOWCHILDREN;
    if ((flags & OC_SIDEBAR_ROW_READ_ONLY) != 0U) result |= LBFLG_READONLY;
    return result;
}

/* Draws the activity symbol with its top-left at x,y, clipped to bounds. */
static void draw_activity_glyph(struct RastPort *rp, WORD x, WORD y, const struct Rectangle *bounds,
    int unidentified)
{
    int row;
    for (row = 0; row < OC_SIDEBAR_GLYPH_H; row++) {
        WORD py;
        int column;
        int from;
        int to;
        py = (WORD)(y + row);
        if (py < bounds->MinY || py > bounds->MaxY) continue;
        column = 0;
        while (unidentified
                ? oc_sidebar_glyph_span_unidentified(row, &column, (int)x, (int)bounds->MaxX, &from, &to)
                : oc_sidebar_glyph_span(row, &column, (int)x, (int)bounds->MaxX, &from, &to))
            RectFill(rp, (WORD)from, py, (WORD)to, py);
    }
}

/*
 * Every session row is drawn by this LBNCA_RenderHook (NDK 3.2
 * listbrowser_gc: LB_DRAW with struct LBDrawMsg, the node as object): its
 * title in the listbrowser's pens, fitted into the column bounds, and
 * algorithmically bold when the chat has an unread reply (listbrowser.gadget
 * has no per-node font style). It also records where the row was drawn and
 * under which LISTBROWSER_Top, for the right-click hit test.
 */
static ULONG render_hook(struct Hook *hook, struct Node *node, struct LBDrawMsg *message)
{
    LONG drawn_top;
    oc_sidebar_amiga *sidebar;
    struct RastPort *rp;
    struct TextExtent extent;
    const char *text;
    oc_sidebar_box box;
    oc_sidebar_place place;
    ULONG data;
    ULONG fit;
    ULONG style;
    UWORD *pens;
    WORD width;
    WORD height;
    WORD top;
    int known;
    int running;
    if (message == NULL || message->lbdm_MethodID != LB_DRAW) return LBCB_UNKNOWN;
    if (hook == NULL || node == NULL || message->lbdm_RastPort == NULL ||
        message->lbdm_DrawInfo == NULL) return LBCB_OK;
    sidebar = (oc_sidebar_amiga *)hook->h_Data;
    rp = message->lbdm_RastPort;
    pens = message->lbdm_DrawInfo->dri_Pens;
    width = (WORD)(message->lbdm_Bounds.MaxX - message->lbdm_Bounds.MinX + 1);
    height = (WORD)(message->lbdm_Bounds.MaxY - message->lbdm_Bounds.MinY + 1);
    if (width <= 0 || height <= 0) return LBCB_OK;
    data = 0UL;
    GetListBrowserNodeAttrs(node, LBNA_UserData, (ULONG)&data, TAG_DONE);
    known = data != 0UL && data <= (ULONG)sidebar->tree.row_count;
    text = known ? sidebar->text[data - 1UL] : "";
    if (known && sidebar->gadget != NULL) {
        drawn_top = -1L;
        GetAttr(LISTBROWSER_Top, (Object *)sidebar->gadget, (ULONG *)&drawn_top);
        sidebar->drawn_y[data - 1UL] = message->lbdm_Bounds.MinY;
        sidebar->drawn_h[data - 1UL] = height;
        sidebar->drawn_top[data - 1UL] = drawn_top;
        sidebar->drawn_right = message->lbdm_Bounds.MaxX;
    }
    SetDrMd(rp, JAM1);
    SetAPen(rp, (ULONG)pens[message->lbdm_State == LBR_SELECTED ? FILLPEN : BACKGROUNDPEN]);
    RectFill(rp, message->lbdm_Bounds.MinX, message->lbdm_Bounds.MinY,
        message->lbdm_Bounds.MaxX, message->lbdm_Bounds.MaxY);
    /* The window's RastPort is shared with the gadget's own text: put its
     * previous algorithmic style back afterwards. */
    style = (ULONG)rp->AlgoStyle;
    (void)SetSoftStyle(rp, known && sidebar->bold[data - 1UL] ? FSF_BOLD : 0UL, AskSoftStyle(rp));
    /* A running chat shows its symbol first, at the row's left edge (the
     * listbrowser already indented the bounds for the row's level); the
     * name follows and only the name is cut on the right, so the symbol
     * stays visible however long the name is. */
    running = known && sidebar->running[data - 1UL];
    box.min_x = message->lbdm_Bounds.MinX;
    box.min_y = message->lbdm_Bounds.MinY;
    box.max_x = message->lbdm_Bounds.MaxX;
    box.max_y = message->lbdm_Bounds.MaxY;
    oc_sidebar_place_row(&box, running, &place);
    if (running) {
        SetAPen(rp, (ULONG)pens[message->lbdm_State == LBR_SELECTED ? FILLTEXTPEN : TEXTPEN]);
        draw_activity_glyph(rp, (WORD)place.glyph_x, (WORD)place.glyph_y, &message->lbdm_Bounds,
            sidebar->running[data - 1UL] == (unsigned char)OC_CHAT_ACTIVITY_UNIDENTIFIED);
    }
    SetAPen(rp, (ULONG)pens[message->lbdm_State == LBR_SELECTED ? FILLTEXTPEN : TEXTPEN]);
    /* The row was made for a smaller font than the one the listbrowser
     * draws with: TextFit cannot fit a single character into the height
     * and the name stays empty. Remember the real height; the main loop
     * rebuilds the rows once with it (never draws below the row). */
    if (rp->TxHeight > sidebar->font_height) sidebar->font_height = rp->TxHeight;
    if (rp->TxHeight > sidebar->hook_height) sidebar->height_stale = 1;
    top = (WORD)oc_sidebar_text_top(&box, (int)rp->TxHeight);
    fit = place.text_width > 0 ? TextFit(rp, (STRPTR)text, (ULONG)strlen(text), &extent, NULL, 1L,
        (ULONG)place.text_width, (ULONG)height) : 0UL;
    if (known) sidebar->drawn_fit[data - 1UL] = (UWORD)fit;
    if (fit != 0UL) {
        Move(rp, (WORD)place.text_x, (WORD)(top + rp->TxBaseline));
        Text(rp, (STRPTR)text, fit);
    }
    (void)SetSoftStyle(rp, style, AskSoftStyle(rp));
    return LBCB_OK;
}

/* #123: AmiCrab has one chat window (one sidebar) per process; static, so
 * no start-up exit path can leak it. */
static oc_roster_fill window_fill;

void oc_sidebar_amiga_init(oc_sidebar_amiga *sidebar)
{
    oc_sidebar_lists_init(&sidebar->lists);
    oc_sidebar_modes_init(&sidebar->modes);
    sidebar->gadget = NULL;
    sidebar->tree.row_count = 0U;
    sidebar->tree.current_row = -1;
    sidebar->tree_view = OC_SIDEBAR_ACTIVE;
    NewList(&sidebar->nodes);
    sidebar->render_hook.h_Entry = (HOOKFUNC)HookEntry;
    sidebar->render_hook.h_SubEntry = (HOOKFUNC)render_hook;
    sidebar->render_hook.h_Data = sidebar;
    sidebar->running_rows = 0U;
    sidebar->hook_height = 0U;
    sidebar->font_height = 0U;
    sidebar->height_stale = 0;
    sidebar->fill = &window_fill;
    oc_roster_fill_reset(sidebar->fill, "", 1U);
}

struct List *oc_sidebar_amiga_labels(oc_sidebar_amiga *sidebar)
{
    return &sidebar->nodes;
}

void oc_sidebar_amiga_attach(oc_sidebar_amiga *sidebar, struct Gadget *gadget)
{
    sidebar->gadget = gadget;
}

void oc_sidebar_amiga_dispose(oc_sidebar_amiga *sidebar)
{
    FreeListBrowserList(&sidebar->nodes);
    NewList(&sidebar->nodes);
    if (sidebar->lists.archive != NULL) FreeVec(sidebar->lists.archive);
    sidebar->lists.archive = NULL;
}

/* --- #123: automatic pages of the active list ------------------------------ */

static void fill_save(oc_sidebar_amiga *sidebar)
{
    const char *gateway;
    unsigned int pages;
    if (oc_roster_fill_take_save(sidebar->fill, &gateway, &pages))
        (void)oc_roster_fill_amiga_put(gateway, pages);
}

void oc_sidebar_amiga_fill_reset(oc_sidebar_amiga *sidebar, const char *gateway)
{
    if (sidebar->fill == NULL) return;
    oc_roster_fill_reset(sidebar->fill, gateway, oc_roster_fill_amiga_get(gateway));
}

int oc_sidebar_amiga_fill_page(oc_sidebar_amiga *sidebar, int later_page)
{
    int want;
    if (sidebar->fill == NULL) return 0;
    want = oc_roster_fill_page(sidebar->fill, &sidebar->lists.active, later_page);
    fill_save(sidebar);
    return want;
}

void oc_sidebar_amiga_fill_posted(oc_sidebar_amiga *sidebar, int automatic)
{
    oc_roster_fill_posted(sidebar->fill, automatic);
}

void oc_sidebar_amiga_fill_failed(oc_sidebar_amiga *sidebar)
{
    oc_roster_fill_failed(sidebar->fill);
}

void oc_sidebar_amiga_fill_opened(oc_sidebar_amiga *sidebar, const char *key)
{
    if (sidebar->fill == NULL) return;
    oc_roster_fill_opened(sidebar->fill, &sidebar->lists.active, key);
    fill_save(sidebar);
}

int oc_sidebar_amiga_open_archive(oc_sidebar_amiga *sidebar)
{
    oc_session_roster *storage;
    if (sidebar->lists.archive != NULL) return 1;
    storage = (oc_session_roster *)AllocVec((ULONG)sizeof(*storage), MEMF_ANY | MEMF_CLEAR);
    if (storage == NULL) return 0;
    oc_sidebar_archive_opened(&sidebar->lists, storage);
    return 1;
}

/*
 * Height of a hook-drawn row: tall enough for every font the listbrowser
 * may draw it with. The window's RastPort carries the system default font,
 * the gadget the screen font (DrawInfo); both differ when Font preferences
 * set them differently (system Topaz 11, screen Helvetica 15). The tallest
 * font the hook was actually given and the activity symbol count too.
 */
static ULONG row_height(oc_sidebar_amiga *sidebar, struct Window *window)
{
    unsigned int window_font;
    unsigned int screen_font;
    unsigned int draw_info_font;
    window_font = 0U;
    screen_font = 0U;
    draw_info_font = 0U;
    if (window != NULL && window->RPort != NULL && window->RPort->Font != NULL)
        window_font = window->RPort->Font->tf_YSize;
    if (window != NULL && window->WScreen != NULL) {
        struct Screen *screen;
        struct DrawInfo *draw_info;
        screen = window->WScreen;
        if (screen->RastPort.Font != NULL) screen_font = screen->RastPort.Font->tf_YSize;
        draw_info = GetScreenDrawInfo(screen);
        if (draw_info != NULL) {
            if (draw_info->dri_Font != NULL) draw_info_font = draw_info->dri_Font->tf_YSize;
            FreeScreenDrawInfo(screen, draw_info);
        }
    }
    sidebar->hook_height = (UWORD)oc_sidebar_row_height(window_font, screen_font, draw_info_font,
        sidebar->font_height);
    return (ULONG)sidebar->hook_height;
}

/*
 * Records the disclosure toggles the user made since the last build, like the
 * macOS sidebar's per-row expansion modes. The list must be detached and
 * still match the tree and the active roster.
 */
static void snapshot_expansion(oc_sidebar_amiga *sidebar)
{
    struct Node *node;
    char id[OC_CHAT_SESSION_CAPACITY];
    /* The archive view is flat; its rows never carry disclosure state. */
    if (sidebar->tree_view != OC_SIDEBAR_ACTIVE) return;
    for (node = sidebar->nodes.lh_Head; node->ln_Succ != NULL; node = node->ln_Succ) {
        ULONG flags;
        ULONG data;
        unsigned int row;
        int shown;
        flags = 0UL;
        data = 0UL;
        GetListBrowserNodeAttrs(node, LBNA_Flags, (ULONG)&flags, LBNA_UserData, (ULONG)&data, TAG_DONE);
        if (data == 0UL || data > (ULONG)sidebar->tree.row_count) continue;
        row = (unsigned int)data - 1U;
        if (!sidebar->tree.rows[row].has_children) continue;
        shown = (flags & LBFLG_SHOWCHILDREN) != 0UL;
        if (shown != (sidebar->expanded[row] != 0U)) {
            const char *mode_id;
            /* The row's own session, wherever a merge moved it (#30); a
             * session that left the roster keeps no choice. */
            mode_id = oc_sidebar_row_mode_id_kept(&sidebar->tree, &sidebar->lists.active, row,
                &sidebar->row_id[row], id, sizeof(id));
            if (mode_id != NULL) oc_sidebar_mode_remember(&sidebar->modes, mode_id, shown);
        }
    }
}

/*
 * Rebuilds the shown view's rows. Active view: sections start expanded and
 * a session starts expanded when it leads to the current one; the user's
 * own disclosure choices win, as in the macOS sidebar. Archive view: flat,
 * read-only rows (oc_session_tree_build_flat).
 */
void oc_sidebar_amiga_rebuild(oc_sidebar_amiga *sidebar, struct Window *window,
    const oc_sidebar_amiga_view *view)
{
    struct Node *node;
    struct Node *selected;
    unsigned int row;
    const oc_session_roster *roster;
    ULONG hook_height;
    SetGadgetAttrs(sidebar->gadget, window, NULL, LISTBROWSER_Labels, ~0UL, TAG_END);
    snapshot_expansion(sidebar);
    FreeListBrowserList(&sidebar->nodes);
    NewList(&sidebar->nodes);
    roster = oc_sidebar_roster(&sidebar->lists, view->view);
    sidebar->tree_view = view->view;
    /* No row was drawn yet for these nodes. */
    for (row = 0U; row < OC_SESSION_TREE_MAX_ROWS; row++) sidebar->drawn_top[row] = -1L;
    if (roster == NULL)
        sidebar->tree.row_count = 0U;
    else if (view->view == OC_SIDEBAR_ARCHIVE) {
        if (oc_session_tree_build_flat(&sidebar->tree, roster->entries, roster->count,
                view->query) != OC_OK)
            sidebar->tree.row_count = 0U;
    } else if (oc_session_tree_build(&sidebar->tree, roster->entries, roster->count,
            view->current_key, view->query) != OC_OK)
        sidebar->tree.row_count = 0U;
    selected = NULL;
    /* One height for every hook row of this build. */
    hook_height = row_height(sidebar, window);
    sidebar->height_stale = 0;
    for (row = 0U; row < OC_SESSION_TREE_MAX_ROWS; row++) sidebar->drawn_fit[row] = 0U;
    for (row = 0U; row < sidebar->tree.row_count; row++) {
        const oc_session_row *item;
        int expanded;
        item = &sidebar->tree.rows[row];
        oc_sidebar_row_text(item, sidebar->text[row], sizeof(sidebar->text[row]));
        expanded = view->view == OC_SIDEBAR_ACTIVE &&
            oc_sidebar_row_expanded(&sidebar->modes, &sidebar->tree, roster, row);
        sidebar->expanded[row] = (unsigned char)expanded;
        oc_sidebar_row_id_of(&sidebar->tree, roster, row, &sidebar->row_id[row]);
        /* Unread markers follow the session key, whichever row and view
         * shows it; archiving never clears one. */
        sidebar->bold[row] = (unsigned char)(item->kind == OC_SESSION_ROW_SESSION &&
            oc_chat_unread_is(view->unread, roster->entries[item->entry].key));
        /* The activity symbol follows the session key too (any row, view). */
        /* #116: 2 (UNIDENTIFIED) draws the outline symbol. */
        sidebar->running[row] = (unsigned char)(item->kind == OC_SESSION_ROW_SESSION
            ? oc_chat_activity_state(view->activity, view->outbox, roster->entries[item->entry].key)
            : OC_CHAT_ACTIVITY_NONE);
        /* Fixed headers are read-only; a category header is selectable like
         * its macOS chevron row, and a click on it returns the selection to
         * the current session. listbrowser.gadget draws a disclosure image
         * on every header, so every header remembers the user's choice. */
        if (item->kind == OC_SESSION_ROW_SESSION)
            node = AllocListBrowserNode(1UL,
                LBNA_Generation, (ULONG)item->generation,
                LBNA_Flags, node_flags(oc_sidebar_row_flags(item, expanded)),
                LBNA_UserData, (ULONG)(row + 1U),
                LBNA_Column, 0UL,
                LBNCA_Text, (ULONG)sidebar->text[row],
                LBNCA_RenderHook, (ULONG)&sidebar->render_hook,
                LBNCA_HookHeight, hook_height,
                TAG_DONE);
        else
            node = AllocListBrowserNode(1UL,
                LBNA_Generation, (ULONG)item->generation,
                LBNA_Flags, node_flags(oc_sidebar_row_flags(item, expanded)),
                LBNA_UserData, (ULONG)(row + 1U),
                LBNA_Column, 0UL,
                LBNCA_Text, (ULONG)sidebar->text[row],
                TAG_DONE);
        if (node == NULL) break;
        AddTail(&sidebar->nodes, node);
        if ((int)row == sidebar->tree.current_row) selected = node;
    }
    /* The archive explains an empty list instead of looking broken. */
    if (view->view == OC_SIDEBAR_ARCHIVE && sidebar->tree.row_count == 0U) {
        node = AllocListBrowserNode(1UL,
            LBNA_Generation, 1UL,
            LBNA_Flags, (ULONG)LBFLG_READONLY,
            LBNA_UserData, (ULONG)OC_SIDEBAR_EMPTY_ROW,
            LBNA_Column, 0UL,
            LBNCA_Text, (ULONG)oc_text(oc_sidebar_archive_note(sidebar->lists.archive_failed,
                sidebar->lists.archive_loaded, view->query)),
            TAG_DONE);
        if (node != NULL) AddTail(&sidebar->nodes, node);
    }
    /* The Gateway has more sessions than the loaded pages: one row loads the
     * next page, like the macOS sidebar's infinite scroll. */
    if (oc_sidebar_more_text(roster, sidebar->more_text, sizeof(sidebar->more_text))) {
        node = AllocListBrowserNode(1UL,
            LBNA_Generation, 1UL,
            LBNA_UserData, (ULONG)OC_SIDEBAR_MORE_ROW,
            LBNA_Column, 0UL,
            LBNCA_Text, (ULONG)sidebar->more_text,
            TAG_DONE);
        if (node != NULL) AddTail(&sidebar->nodes, node);
    } else if (oc_sidebar_full_text(roster, sidebar->more_text, sizeof(sidebar->more_text))) {
        /* #123: nothing more fits; say so instead of hiding older chats. */
        node = AllocListBrowserNode(1UL,
            LBNA_Generation, 1UL,
            LBNA_Flags, (ULONG)LBFLG_READONLY,
            LBNA_UserData, (ULONG)OC_SIDEBAR_EMPTY_ROW,
            LBNA_Column, 0UL,
            LBNCA_Text, (ULONG)sidebar->more_text,
            TAG_DONE);
        if (node != NULL) AddTail(&sidebar->nodes, node);
    }
    /* Collapse once the whole list exists, so every descendant is hidden. */
    for (node = sidebar->nodes.lh_Head; node->ln_Succ != NULL; node = node->ln_Succ) {
        ULONG flags;
        flags = 0UL;
        GetListBrowserNodeAttrs(node, LBNA_Flags, (ULONG)&flags, TAG_DONE);
        if ((flags & LBFLG_HASCHILDREN) != 0UL && (flags & LBFLG_SHOWCHILDREN) == 0UL)
            HideListBrowserNodeChildren(node);
    }
    if (selected != NULL)
        SetGadgetAttrs(sidebar->gadget, window, NULL,
            LISTBROWSER_Labels, (ULONG)&sidebar->nodes,
            LISTBROWSER_SelectedNode, (ULONG)selected,
            TAG_END);
    else
        SetGadgetAttrs(sidebar->gadget, window, NULL,
            LISTBROWSER_Labels, (ULONG)&sidebar->nodes,
            LISTBROWSER_Selected, ~0UL,
            TAG_END);
}

ULONG oc_sidebar_amiga_top(const oc_sidebar_amiga *sidebar)
{
    ULONG top;
    top = 0UL;
    if (sidebar->gadget != NULL) GetAttr(LISTBROWSER_Top, (Object *)sidebar->gadget, &top);
    return top;
}

void oc_sidebar_amiga_set_top(oc_sidebar_amiga *sidebar, struct Window *window, ULONG top)
{
    if (sidebar->gadget != NULL)
        SetGadgetAttrs(sidebar->gadget, window, NULL, LISTBROWSER_Top, top, TAG_END);
}

int oc_sidebar_amiga_take_height_stale(oc_sidebar_amiga *sidebar)
{
    if (!sidebar->height_stale) return 0;
    sidebar->height_stale = 0;
    return 1;
}

UWORD oc_sidebar_amiga_hook_height(const oc_sidebar_amiga *sidebar)
{
    return sidebar->hook_height;
}

unsigned int oc_sidebar_amiga_sync_running(oc_sidebar_amiga *sidebar, struct Window *window,
    const oc_chat_activity *activity, const oc_chat_outbox *outbox, int *redrawn)
{
    const oc_session_roster *roster;
    struct Node *node;
    unsigned int changed;
    unsigned int running;
    *redrawn = 0;
    roster = oc_sidebar_roster(&sidebar->lists, sidebar->tree_view);
    changed = 0U;
    running = 0U;
    if (roster != NULL) {
        for (node = sidebar->nodes.lh_Head; node->ln_Succ != NULL; node = node->ln_Succ) {
            const oc_session_row *item;
            ULONG data;
            unsigned int row;
            unsigned char want;
            data = 0UL;
            GetListBrowserNodeAttrs(node, LBNA_UserData, (ULONG)&data, TAG_DONE);
            if (data == 0UL || data > (ULONG)sidebar->tree.row_count) continue;
            row = (unsigned int)(data - 1UL);
            item = &sidebar->tree.rows[row];
            if (item->kind != OC_SESSION_ROW_SESSION) continue;
            want = (unsigned char)oc_chat_activity_state(activity, outbox,
                roster->entries[item->entry].key);
            if (want) running++;
            if (want == sidebar->running[row]) continue;
            sidebar->running[row] = want;
            changed++;
        }
    }
    sidebar->running_rows = running;
    if (changed != 0U && window != NULL && sidebar->gadget != NULL) {
        RefreshGList(sidebar->gadget, window, NULL, 1L);
        *redrawn = 1;
    }
    return changed;
}

unsigned int oc_sidebar_amiga_running_rows(const oc_sidebar_amiga *sidebar)
{
    return sidebar->running_rows;
}

void oc_sidebar_amiga_reselect(oc_sidebar_amiga *sidebar, struct Window *window)
{
    struct Node *node;
    struct Node *selected;
    unsigned int row;
    selected = NULL;
    row = 0U;
    for (node = sidebar->nodes.lh_Head; node->ln_Succ != NULL; node = node->ln_Succ, row++) {
        if ((int)row == sidebar->tree.current_row) selected = node;
    }
    if (selected != NULL)
        SetGadgetAttrs(sidebar->gadget, window, NULL,
            LISTBROWSER_SelectedNode, (ULONG)selected, TAG_END);
    else
        SetGadgetAttrs(sidebar->gadget, window, NULL,
            LISTBROWSER_Selected, ~0UL, TAG_END);
}

ULONG oc_sidebar_amiga_release_event(const oc_sidebar_amiga *sidebar)
{
    ULONG event;
    event = 0UL;
    GetAttr(LISTBROWSER_RelEvent, (Object *)sidebar->gadget, &event);
    return event;
}

ULONG oc_sidebar_amiga_selected(const oc_sidebar_amiga *sidebar)
{
    struct Node *node;
    ULONG data;
    node = NULL;
    data = 0UL;
    GetAttr(LISTBROWSER_SelectedNode, (Object *)sidebar->gadget, (ULONG *)&node);
    if (node != NULL) GetListBrowserNodeAttrs(node, LBNA_UserData, (ULONG)&data, TAG_DONE);
    return data;
}

int oc_sidebar_amiga_built_view(const oc_sidebar_amiga *sidebar)
{
    return sidebar->tree_view;
}

unsigned int oc_sidebar_amiga_row_count(const oc_sidebar_amiga *sidebar)
{
    return sidebar->tree.row_count;
}

int oc_sidebar_amiga_row_of(const oc_sidebar_amiga *sidebar, ULONG data)
{
    if (data == 0UL || data > (ULONG)sidebar->tree.row_count) return -1;
    return (int)(data - 1UL);
}

const char *oc_sidebar_amiga_row_title(const oc_sidebar_amiga *sidebar, unsigned int row)
{
    return row < sidebar->tree.row_count ? sidebar->text[row] : "";
}

const char *oc_sidebar_amiga_row_key(oc_sidebar_amiga *sidebar, unsigned int row)
{
    const oc_session_roster *roster;
    roster = oc_sidebar_roster(&sidebar->lists, sidebar->tree_view);
    if (roster == NULL || row >= sidebar->tree.row_count ||
        sidebar->tree.rows[row].kind != OC_SESSION_ROW_SESSION) return NULL;
    return roster->entries[sidebar->tree.rows[row].entry].key;
}

void oc_sidebar_amiga_click(const oc_sidebar_amiga *sidebar, oc_sa_click *click)
{
    ULONG event;
    int row;
    event = oc_sidebar_amiga_release_event(sidebar);
    click->disclosure = (event & (LBRE_HIDECHILDREN | LBRE_SHOWCHILDREN)) != 0UL;
    click->selected = (event & (LBRE_NORMAL | LBRE_DOUBLECLICK)) != 0UL;
    click->data = oc_sidebar_amiga_selected(sidebar);
    row = oc_sidebar_amiga_row_of(sidebar, click->data);
    click->row_known = row >= 0;
    click->session_row = row >= 0 && sidebar->tree.rows[row].kind == OC_SESSION_ROW_SESSION;
    click->built_view = sidebar->tree_view;
}

int oc_sidebar_amiga_selected_session(const oc_sidebar_amiga *sidebar)
{
    int row;
    row = oc_sidebar_amiga_row_of(sidebar, oc_sidebar_amiga_selected(sidebar));
    if (row < 0 || sidebar->tree.rows[row].kind != OC_SESSION_ROW_SESSION) return -1;
    return row;
}

static void copy_bounded(char *output, size_t capacity, const char *input)
{
    size_t length;
    if (capacity == 0U) return;
    length = strlen(input);
    if (length >= capacity) length = capacity - 1U;
    memcpy(output, input, length);
    output[length] = '\0';
}

int oc_sidebar_amiga_target(oc_sidebar_amiga *sidebar, WORD x, WORD y, char *key,
    size_t key_capacity, char *title, size_t title_capacity)
{
    int row;
    const char *row_key;
    row = oc_sidebar_amiga_hit(sidebar, x, y);
    row_key = row < 0 ? NULL : oc_sidebar_amiga_row_key(sidebar, (unsigned int)row);
    if (row_key == NULL) return 0;
    copy_bounded(key, key_capacity, row_key);
    copy_bounded(title, title_capacity, oc_sidebar_amiga_row_title(sidebar, (unsigned int)row));
    return 1;
}

int oc_sidebar_amiga_ask_open(oc_sidebar_amiga_ask *ask, struct Window *parent,
    const char *body, const char *buttons)
{
    struct Window *window;
    if (ask->window != NULL || parent == NULL) return 0;
    copy_bounded(ask->body, sizeof(ask->body), body);
    copy_bounded(ask->buttons, sizeof(ask->buttons), buttons);
    ask->easy.es_StructSize = (ULONG)sizeof(ask->easy);
    ask->easy.es_Flags = 0UL;
    ask->easy.es_Title = (UBYTE *)"OpenClaw";
    /* The chat title is an argument, never part of the format. */
    ask->easy.es_TextFormat = (UBYTE *)"%s";
    ask->easy.es_GadgetFormat = (UBYTE *)ask->buttons;
    ask->arguments[0] = (ULONG)ask->body;
    window = BuildEasyRequestArgs(parent, &ask->easy, 0UL, (APTR)ask->arguments);
    /* 0: not opened; 1: Intuition fell back to an alert that was already
     * answered. Neither is a window to wait for, free or trust: declined. */
    if ((ULONG)window <= 1UL) return 0;
    ask->window = window;
    return 1;
}

int oc_sidebar_amiga_ask_is_open(const oc_sidebar_amiga_ask *ask)
{
    return ask->window != NULL;
}

ULONG oc_sidebar_amiga_ask_sigmask(const oc_sidebar_amiga_ask *ask)
{
    if (ask->window == NULL || ask->window->UserPort == NULL) return 0UL;
    return 1UL << ask->window->UserPort->mp_SigBit;
}

/* FreeSysRequest, then the window's signal bit is cleared if it is still
 * pending: nothing on this task allocates in between, and the freed bit
 * must not wake the event loop (or a later owner of the bit) for it. */
static void ask_free(oc_sidebar_amiga_ask *ask)
{
    ULONG mask;
    mask = oc_sidebar_amiga_ask_sigmask(ask);
    FreeSysRequest(ask->window);
    ask->window = NULL;
    if (mask != 0UL) (void)SetSignal(0UL, mask);
}

int oc_sidebar_amiga_ask_take(oc_sidebar_amiga_ask *ask)
{
    int answer;
    if (ask->window == NULL) return -1;
    for (;;) {
        answer = oc_sa_confirm_answer((long)SysReqHandler(ask->window, NULL, FALSE));
        if (answer >= 0) break;
        /* Every queued message is read before waiting again: the signal
         * that woke us may stand for several. */
        if (IsListEmpty(&ask->window->UserPort->mp_MsgList)) return -1;
    }
    ask_free(ask);
    return answer;
}

void oc_sidebar_amiga_ask_front(oc_sidebar_amiga_ask *ask)
{
    if (ask->window == NULL) return;
    WindowToFront(ask->window);
    ActivateWindow(ask->window);
}

void oc_sidebar_amiga_ask_close(oc_sidebar_amiga_ask *ask)
{
    if (ask->window == NULL) return;
    ask_free(ask);
}

int oc_sidebar_amiga_hit(oc_sidebar_amiga *sidebar, WORD x, WORD y)
{
    struct Gadget *tree;
    struct Node *node;
    oc_popup_rows rows;
    oc_popup_hit hit;
    LONG top;
    LONG visible;
    tree = sidebar->gadget;
    if (tree == NULL) return -1;
    top = -1L;
    visible = 0L;
    GetAttr(LISTBROWSER_Top, (Object *)tree, (ULONG *)&top);
    GetAttr(LISTBROWSER_VPropVisible, (Object *)tree, (ULONG *)&visible);
    rows.drawn_y = sidebar->drawn_y;
    rows.drawn_h = sidebar->drawn_h;
    rows.drawn_top = sidebar->drawn_top;
    rows.count = (unsigned long)sidebar->tree.row_count;
    if (!oc_popup_hit_begin(&hit, &rows, (int)x, (int)y, (int)tree->LeftEdge,
            (int)tree->TopEdge, (int)tree->Height, (int)sidebar->drawn_right,
            (long)top, (long)visible))
        return -1;
    for (node = sidebar->nodes.lh_Head; node->ln_Succ != NULL; node = node->ln_Succ) {
        ULONG flags;
        ULONG data;
        flags = 0UL;
        data = 0UL;
        GetListBrowserNodeAttrs(node, LBNA_Flags, (ULONG)&flags, LBNA_UserData, (ULONG)&data, TAG_DONE);
        if (!oc_popup_hit_node(&hit, (flags & LBFLG_HIDDEN) != 0UL, (unsigned long)data)) break;
    }
    return oc_popup_hit_row(&hit);
}

void oc_sidebar_amiga_write_rows(oc_sidebar_amiga *sidebar, FILE *marker,
    const struct Window *window)
{
    const oc_session_roster *roster;
    struct Gadget *tree;
    LONG top;
    unsigned int row;
    tree = sidebar->gadget;
    top = -1L;
    GetAttr(LISTBROWSER_Top, (Object *)tree, (ULONG *)&top);
    roster = oc_sidebar_roster(&sidebar->lists, sidebar->tree_view);
    /* Hook row height, tallest font the hook was given, window font. */
    fprintf(marker, "treefont %u %u %u\n", (unsigned int)sidebar->hook_height,
        (unsigned int)sidebar->font_height,
        window->RPort != NULL && window->RPort->Font != NULL
            ? (unsigned int)window->RPort->Font->tf_YSize : 0U);
    for (row = 0U; roster != NULL && row < sidebar->tree.row_count; row++) {
        const char *key;
        if (sidebar->tree.rows[row].kind != OC_SESSION_ROW_SESSION || sidebar->drawn_top[row] != top ||
            sidebar->drawn_y[row] < tree->TopEdge ||
            sidebar->drawn_y[row] + sidebar->drawn_h[row] > tree->TopEdge + tree->Height)
            continue;
        key = roster->entries[sidebar->tree.rows[row].entry].key;
        fprintf(marker, "row%u %d %d %d %d\n", row,
            window->LeftEdge + tree->LeftEdge + 4,
            window->TopEdge + sidebar->drawn_y[row],
            sidebar->drawn_right - tree->LeftEdge - 8, sidebar->drawn_h[row]);
        fprintf(marker, "rowkey row%u %s\n", row, key);
        /* How much of the name the hook could draw (0: empty row). */
        fprintf(marker, "rowfit row%u %u %u\n", row, (unsigned int)sidebar->drawn_fit[row],
            (unsigned int)strlen(sidebar->text[row]));
        /* Short keys also name their box, for injected test clicks. */
        if (strlen(key) <= 31U)
            fprintf(marker, "%s %d %d %d %d\n", key,
                window->LeftEdge + tree->LeftEdge + 4,
                window->TopEdge + sidebar->drawn_y[row],
                sidebar->drawn_right - tree->LeftEdge - 8, sidebar->drawn_h[row]);
    }
}

unsigned long oc_sidebar_amiga_signature(const oc_sidebar_amiga *sidebar,
    const struct Window *window)
{
    unsigned long signature;
    unsigned int row;
    LONG top;
    top = -1L;
    GetAttr(LISTBROWSER_Top, (Object *)sidebar->gadget, (ULONG *)&top);
    signature = (unsigned long)top * 31UL + (unsigned long)sidebar->tree.row_count * 7UL +
        (unsigned long)sidebar->tree_view + (unsigned long)window->LeftEdge * 3UL +
        (unsigned long)window->TopEdge * 5UL + (unsigned long)window->Height;
    for (row = 0U; row < sidebar->tree.row_count; row++) {
        if (sidebar->drawn_top[row] == top)
            signature = signature * 33UL + (unsigned long)(row + 1U) *
                (unsigned long)sidebar->drawn_y[row] +
                (unsigned long)sidebar->drawn_h[row] * 17UL + (unsigned long)sidebar->drawn_fit[row];
    }
    return signature;
}

void oc_sidebar_amiga_write_running(oc_sidebar_amiga *sidebar, FILE *marker)
{
    const oc_session_roster *roster;
    unsigned int i;
    roster = oc_sidebar_roster(&sidebar->lists, sidebar->tree_view);
    for (i = 0U; roster != NULL && i < sidebar->tree.row_count; i++) {
        const oc_session_row *item;
        item = &sidebar->tree.rows[i];
        if (item->kind == OC_SESSION_ROW_SESSION && sidebar->running[i])
            fprintf(marker, "row %u %s%s%s\n", i, roster->entries[item->entry].key,
                sidebar->bold[i] ? " bold" : "",
                sidebar->running[i] == (unsigned char)OC_CHAT_ACTIVITY_UNIDENTIFIED ? " unidentified" : "");
    }
}
