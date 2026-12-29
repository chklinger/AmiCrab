#include <string.h>

#include <classes/window.h>
#include <devices/inputevent.h>
#include <libraries/iffparse.h>
#include <utility/tagitem.h>
#include <gadgets/button.h>
#include <gadgets/layout.h>
#include <gadgets/listbrowser.h>
#include <gadgets/scroller.h>
#include <gadgets/space.h>
#include <gadgets/string.h>
#include <gadgets/texteditor.h>
#include <images/label.h>
#include <intuition/gadgetclass.h>
#include <intuition/icclass.h>
#include <reaction/reaction.h>
#include <reaction/reaction_macros.h>

#include <proto/button.h>
#include <proto/exec.h>
#include <proto/iffparse.h>
#include <proto/icon.h>
#include <proto/intuition.h>
#include <proto/label.h>
#include <proto/layout.h>
#include <proto/listbrowser.h>
#include <proto/scroller.h>
#include <proto/space.h>
#include <proto/string.h>
#include <proto/texteditor.h>
#include <proto/utility.h>
#include <proto/window.h>
#include <clib/alib_protos.h>

#include "openclaw/oc_chat_split_amiga.h"
#include "openclaw/oc_chat_window_amiga.h"
#include "openclaw/oc_text.h"
#include "openclaw/oc_version.h"

void oc_chat_window_amiga_menu_init(oc_chat_window_menu *menu)
{
    static const struct NewMenu layout[OC_CHAT_MENU_ITEMS] = {
        { NM_TITLE, NULL, NULL, 0, 0L, NULL },
        { NM_ITEM, NULL, (STRPTR)"E", 0, 0L, NULL },
        { NM_ITEM, NULL, (STRPTR)"O", 0, 0L, NULL },
        { NM_ITEM, NULL, (STRPTR)"T", 0, 0L, NULL },
        { NM_ITEM, NULL, (STRPTR)"U", 0, 0L, NULL },
        { NM_ITEM, NULL, NULL, 0, 0L, NULL },
        { NM_ITEM, NULL, (STRPTR)"?", 0, 0L, NULL },
        { NM_ITEM, (STRPTR)NM_BARLABEL, NULL, 0, 0L, NULL },
        { NM_ITEM, NULL, (STRPTR)"Q", 0, 0L, NULL },
        { NM_TITLE, NULL, NULL, 0, 0L, NULL },
        { NM_ITEM, NULL, (STRPTR)"C", 0, 0L, NULL },
        { NM_ITEM, NULL, (STRPTR)"V", 0, 0L, NULL },
        { NM_ITEM, NULL, NULL, 0, 0L, NULL },
        { NM_END, NULL, NULL, 0, 0L, NULL }
    };
    /* Settings and About share the prefs window (oc_app_menu_pick); the
     * Screenshot options (0.9.37) are the requester of the button, reachable
     * also when the button only shows the limit cue. Check for updates
     * and Update options (0.9.38) come before About. */
    memcpy(menu->items, layout, sizeof(menu->items));
    menu->items[0].nm_Label = (STRPTR)oc_text(MSG_MENU_PROJECT);
    menu->items[1].nm_Label = (STRPTR)oc_text(MSG_MENU_SETTINGS);
    menu->items[2].nm_Label = (STRPTR)oc_text(MSG_MENU_SHOT_OPTIONS);
    /* 1.0.17: Gateway terminal ... (oc_term_amiga). */
    menu->items[3].nm_Label = (STRPTR)oc_text(MSG_MENU_TERMINAL);
    menu->items[4].nm_Label = (STRPTR)oc_text(MSG_MENU_UPDATE_CHECK);
    menu->items[5].nm_Label = (STRPTR)oc_text(MSG_MENU_UPDATE_OPTIONS);
    menu->items[6].nm_Label = (STRPTR)oc_text(MSG_MENU_ABOUT);
    menu->items[8].nm_Label = (STRPTR)oc_text(MSG_MENU_QUIT);
    menu->items[9].nm_Label = (STRPTR)oc_text(MSG_MENU_EDIT);
    menu->items[10].nm_Label = (STRPTR)oc_text(MSG_MENU_COPY);
    menu->items[11].nm_Label = (STRPTR)oc_text(MSG_MENU_PASTE);
    /* #122: an unsent message goes back into the input only on request. */
    menu->items[12].nm_Label = (STRPTR)oc_text(MSG_MENU_UNSENT_TO_INPUT);
}

/* The least width of an attachment button: a wide rectangle around its
 * icon (1.0.16); the words' own width without one. */
static ULONG attach_width_tag(const oc_chat_window_spec *spec, oc_chat_icon icon)
{
    return spec->attach_images[icon][0] != NULL && spec->attach_images[icon][1] != NULL
        ? CHILD_MinWidth : TAG_IGNORE;
}

/*
 * One button of the attachment row: the icon, pressed and released, with
 * the shortcut of its catalog label (GA_ActivateKey keeps "Sc_reenshot"'s
 * r working); the label's words when there is no icon.
 */
static struct Gadget *attach_button(const oc_chat_window_spec *spec, ULONG id, oc_chat_icon icon,
    unsigned long label, int disabled)
{
    static char keys[OC_CHAT_ICONS][2];
    struct Image *released;
    struct Image *pressed;
    released = spec->attach_images[icon][0];
    pressed = spec->attach_images[icon][1];
    if (released == NULL || pressed == NULL)
        return (struct Gadget *)ButtonObject,
            GA_ID, id,
            GA_RelVerify, TRUE,
            GA_Disabled, (ULONG)(disabled != 0),
            GA_Text, oc_text(label),
        ButtonEnd;
    oc_chat_icon_label_key(oc_text(label), keys[icon]);
    return (struct Gadget *)ButtonObject,
        GA_ID, id,
        GA_RelVerify, TRUE,
        GA_Disabled, (ULONG)(disabled != 0),
        BUTTON_RenderImage, released,
        BUTTON_SelectImage, pressed,
        keys[icon][0] != '\0' ? GA_ActivateKey : TAG_IGNORE, (ULONG)keys[icon],
    ButtonEnd;
}

Object *oc_chat_window_amiga_create(const oc_chat_window_spec *spec,
    struct Gadget *gadgets[OC_GID_LAST])
{
    oc_chat_window_screen metrics;
    oc_chat_window_layout box;
    oc_split_metrics split_metrics;
    oc_chat_split_objects split;
    oc_chat_split_amiga *splits;
    Object *window;
    struct Screen *screen;
    int own;
    screen = spec->screen;
    own = spec->own_screen != 0;
    metrics.width = (long)screen->Width;
    metrics.height = (long)screen->Height;
    metrics.font_height = screen->RastPort.Font != NULL
        ? (unsigned int)screen->RastPort.Font->tf_YSize : 0U;
    metrics.bar_height = (long)screen->BarHeight;
    metrics.own_screen = own;
    if (!oc_chat_window_layout_for(&metrics, &spec->saved, &box)) {
        if (spec->icon != NULL) FreeDiskObject(spec->icon);
        return NULL;
    }
    /* The movable dividers (0.9.36): least sizes and the splits kept for
     * this resolution (oc_chat_split_amiga). */
    splits = spec->split;
    split_metrics.window_width = box.width;
    split_metrics.window_height = box.height;
    split_metrics.screen_width = (unsigned long)screen->Width;
    split_metrics.screen_height = (unsigned long)screen->Height;
    split_metrics.font_height = metrics.font_height;
    split_metrics.transcript_min_width = box.transcript_min_width;
    split_metrics.transcript_min_height = box.transcript_min_height;
    split_metrics.composer_height = box.composer_height;
    oc_chat_split_amiga_prepare(splits, &split_metrics);
    window = WindowObject,
        /* A private screen is no public screen: WA_CustomScreen. */
        own ? WA_CustomScreen : WA_PubScreen, screen,
        WA_Title, OC_APP_TITLE,
        WA_ScreenTitle, spec->screen_title,
        WA_Width, (ULONG)box.width,
        WA_Height, (ULONG)box.height,
        WA_Left, (LONG)box.left,
        WA_Top, (LONG)box.top,
        WA_AutoAdjust, TRUE,
        WA_Activate, TRUE,
        WA_DepthGadget, TRUE,
        /* On the own screen the window is the screen: fixed, not sizable. */
        WA_DragBar, own ? FALSE : TRUE,
        WA_CloseGadget, TRUE,
        WA_SizeGadget, own ? FALSE : TRUE,
        WA_ReportMouse, TRUE,
        /* Ticks re-check the transcript view after deferred gadget work. */
        WA_IDCMP, IDCMP_GADGETUP | IDCMP_GADGETDOWN | IDCMP_RAWKEY |
            IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_IDCMPUPDATE |
            IDCMP_NEWSIZE | IDCMP_INTUITICKS | IDCMP_MENUPICK |
            /* A hover hint goes when the window is left (0.9.40). */
            IDCMP_INACTIVEWINDOW,
        WINDOW_IDCMPHook, spec->idcmp_hook,
        WINDOW_IDCMPHookBits, IDCMP_GADGETDOWN | IDCMP_RAWKEY |
            IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_IDCMPUPDATE,
        WINDOW_NewMenu, spec->menu->items,
        /* A remembered position keeps WA_Left/WA_Top instead of centering. */
        box.center ? WINDOW_Position : TAG_IGNORE, WPOS_CENTERSCREEN,
        /* Iconifying would leave an empty private screen behind; the own
         * screen is put away with the screen depth gadget or Amiga-M. */
        WINDOW_IconifyGadget, own ? FALSE : TRUE,
        WINDOW_AppPort, spec->app_port,
        /* Files dropped on the window arrive as AppMessages (0.9.35). */
        WINDOW_AppWindow, (!own && spec->app_msg_hook != NULL) ? TRUE : FALSE,
        (!own && spec->app_msg_hook != NULL) ? WINDOW_AppMsgHook : TAG_IGNORE, spec->app_msg_hook,
        spec->icon != NULL ? WINDOW_Icon : TAG_IGNORE, spec->icon,
        WINDOW_IconTitle, OC_APP_NAME,
        WINDOW_ParentGroup, gadgets[OC_GID_ROOT] = HGroupObject,
            LAYOUT_SpaceOuter, TRUE,
            LAYOUT_DeferLayout, TRUE,
            /* Sidebar: search, the persistent session tree, and below it
             * the bar Archiv/Aktiv (left) with + and - (right). */
            LAYOUT_AddChild, split.sidebar = VGroupObject,
                LAYOUT_AddChild, gadgets[OC_GID_SEARCH] = StringObject,
                    GA_ID, OC_GID_SEARCH,
                    GA_RelVerify, TRUE,
                    GA_TabCycle, TRUE,
                    STRINGA_MaxChars, OC_CHAT_WINDOW_SEARCH_CAPACITY - 1U,
                StringEnd,
                CHILD_WeightedHeight, 0,
                CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_LABEL_SEARCH), LabelEnd,
                LAYOUT_AddChild, gadgets[OC_GID_TREE] = ListBrowserObject,
                    GA_ID, OC_GID_TREE,
                    GA_RelVerify, TRUE,
                    LISTBROWSER_Hierarchical, TRUE,
                    LISTBROWSER_ShowSelected, TRUE,
                    LISTBROWSER_Labels, spec->sidebar_labels,
                ListBrowserEnd,
                LAYOUT_AddChild, HGroupObject,
                    LAYOUT_AddChild, gadgets[OC_GID_VIEW] = ButtonObject,
                        GA_ID, OC_GID_VIEW,
                        GA_RelVerify, TRUE,
                        GA_Text, oc_text(MSG_VIEW_ARCHIVE),
                    ButtonEnd,
                    CHILD_WeightedWidth, 0,
                    /* Pushes + and - to the right edge. */
                    LAYOUT_AddChild, SpaceObject, SpaceEnd,
                    LAYOUT_AddChild, gadgets[OC_GID_ADD] = ButtonObject,
                        GA_ID, OC_GID_ADD,
                        GA_RelVerify, TRUE,
                        GA_Text, " + ",
                    ButtonEnd,
                    CHILD_WeightedWidth, 0,
                    LAYOUT_AddChild, gadgets[OC_GID_REMOVE] = ButtonObject,
                        GA_ID, OC_GID_REMOVE,
                        GA_RelVerify, TRUE,
                        GA_Text, " - ",
                    ButtonEnd,
                    CHILD_WeightedWidth, 0,
                EndGroup,
                CHILD_WeightedHeight, 0,
            EndGroup,
            CHILD_WeightedWidth, oc_chat_split_amiga_weight(splits, OC_CHAT_SPLIT_PANE_SIDEBAR),
            CHILD_MinWidth, (ULONG)splits->limits.sidebar_min_width,
            /* The divider between tree and conversation. */
            LAYOUT_AddChild, split.tree_bar = oc_chat_split_amiga_bar(splits, OC_SPLIT_TREE),
            CHILD_WeightedWidth, 0,
            CHILD_MinWidth, (ULONG)splits->limits.tree_bar_width,
            /* Detail: the selected session's conversation. */
            LAYOUT_AddChild, split.detail = VGroupObject,
                LAYOUT_AddChild, HGroupObject,
                    LAYOUT_AddChild, gadgets[OC_GID_TITLE] = StringObject,
                        GA_ID, OC_GID_TITLE,
                        GA_RelVerify, TRUE,
                        GA_TabCycle, TRUE,
                        STRINGA_TextVal, spec->title,
                        STRINGA_MaxChars, 255,
                    StringEnd,
                    LAYOUT_AddChild, gadgets[OC_GID_RENAME] = ButtonObject,
                        GA_ID, OC_GID_RENAME,
                        GA_RelVerify, TRUE,
                        GA_Text, oc_text(MSG_BUTTON_RENAME),
                    ButtonEnd,
                    CHILD_WeightedWidth, 0,
                EndGroup,
                CHILD_WeightedHeight, 0,
                LAYOUT_AddChild, split.transcript_pane = HGroupObject,
                    LAYOUT_AddChild, gadgets[OC_GID_TRANSCRIPT] = SpaceObject,
                        GA_ID, OC_GID_TRANSCRIPT,
                        /* The custom canvas handles raw window mouse events;
                         * read-only prevents space.gadget from consuming the
                         * button press as an ordinary gadget activation. */
                        GA_ReadOnly, TRUE,
                        /* The hook owns every pixel. Letting space.gadget
                         * clear first caused a second visible grey frame. */
                        SPACE_Transparent, TRUE,
                        SPACE_RenderHook, spec->transcript_hook,
                    SpaceEnd,
                    LAYOUT_AddChild, gadgets[OC_GID_TRANSCRIPT_SCROLL] = ScrollerObject,
                        GA_ID, OC_GID_TRANSCRIPT_SCROLL,
                        GA_RelVerify, TRUE,
                        SCROLLER_Orientation, SORIENT_VERT,
                        SCROLLER_Arrows, TRUE,
                    ScrollerEnd,
                    CHILD_WeightedWidth, 0,
                EndGroup,
                CHILD_MinWidth, (ULONG)splits->limits.transcript_min_width,
                CHILD_MinHeight, (ULONG)splits->limits.transcript_min_height,
                CHILD_WeightedHeight, oc_chat_split_amiga_weight(splits, OC_CHAT_SPLIT_PANE_TRANSCRIPT),
                /* The divider between transcript and composer. */
                LAYOUT_AddChild, split.composer_bar = oc_chat_split_amiga_bar(splits, OC_SPLIT_COMPOSER),
                CHILD_WeightedHeight, 0,
                CHILD_MinHeight, (ULONG)splits->limits.composer_bar_height,
                LAYOUT_AddChild, gadgets[OC_GID_STATUS] = ButtonObject,
                    GA_ID, OC_GID_STATUS,
                    GA_Text, spec->status,
                    GA_ReadOnly, TRUE,
                ButtonEnd,
                CHILD_WeightedHeight, 0,
                LAYOUT_AddChild, gadgets[OC_GID_INPUT] = TextEditorObject,
                    GA_ID, OC_GID_INPUT,
                    GA_TabCycle, TRUE,
                    /* Its view changes (first line, line count, cursor)
                     * reach the window as IDCMP_IDCMPUPDATE: while it is
                     * the active gadget nothing else tells the window that
                     * lines were removed (oc_chat_composer_track). */
                    ICA_TARGET, ICTARGET_IDCMP,
                    /* The default TextEditor mode wraps nondestructively at
                     * the current gadget edge and reflows after a resize. */
                    GA_TEXTEDITOR_Contents, spec->composer,
                TextEditorEnd,
                /* Fixed at the established height until the divider is
                 * moved; then it shares the room with the transcript. */
                CHILD_MinHeight, oc_chat_split_amiga_composer_min(splits),
                CHILD_MaxHeight, oc_chat_split_amiga_composer_max(splits),
                CHILD_WeightedHeight, oc_chat_split_amiga_weight(splits, OC_CHAT_SPLIT_PANE_COMPOSER),
                CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_LABEL_MESSAGE), LabelEnd,
                /* What the unsent message carries besides its text: the
                 * camera and the pages add (0.9.40: classic Workbench
                 * icons instead of words; 1.0.16: larger, on wide
                 * rectangular buttons), the strip shows the draft's
                 * attachments, and the trash can beside them takes one
                 * out again (ghosted while there is none). */
                LAYOUT_AddChild, HGroupObject,
                    LAYOUT_AddChild, gadgets[OC_GID_SHOT] =
                        attach_button(spec, OC_GID_SHOT, OC_CHAT_ICON_CAMERA, MSG_BUTTON_SHOT, 0),
                    CHILD_WeightedWidth, 0,
                    attach_width_tag(spec, OC_CHAT_ICON_CAMERA), (ULONG)OC_CHAT_ICON_BUTTON_WIDTH,
                    LAYOUT_AddChild, gadgets[OC_GID_FILE] =
                        attach_button(spec, OC_GID_FILE, OC_CHAT_ICON_FILES, MSG_BUTTON_FILE, 0),
                    CHILD_WeightedWidth, 0,
                    attach_width_tag(spec, OC_CHAT_ICON_FILES), (ULONG)OC_CHAT_ICON_BUTTON_WIDTH,
                    /* The draft's previews side by side (0.9.32); the
                     * hook draws them, the window's IDCMP hook takes the
                     * presses that select one. */
                    LAYOUT_AddChild, gadgets[OC_GID_ATTACH] = SpaceObject,
                        GA_ID, OC_GID_ATTACH,
                        GA_ReadOnly, TRUE,
                        SPACE_Transparent, TRUE,
                        SPACE_RenderHook, spec->strip_hook,
                    SpaceEnd,
                    CHILD_MinHeight, (ULONG)spec->strip_height,
                    CHILD_MaxHeight, (ULONG)spec->strip_height,
                    LAYOUT_AddChild, gadgets[OC_GID_ATTACH_REMOVE] =
                        attach_button(spec, OC_GID_ATTACH_REMOVE, OC_CHAT_ICON_TRASH,
                            MSG_SHOT_BUTTON_REMOVE, 1),
                    CHILD_WeightedWidth, 0,
                    attach_width_tag(spec, OC_CHAT_ICON_TRASH), (ULONG)OC_CHAT_ICON_BUTTON_WIDTH,
                    /* The Gateway terminal (1.0.17): one click opens a
                     * terminal window with a shell on the Gateway host. */
                    LAYOUT_AddChild, gadgets[OC_GID_TERMINAL] =
                        attach_button(spec, OC_GID_TERMINAL, OC_CHAT_ICON_TERMINAL, MSG_BUTTON_TERMINAL, 0),
                    CHILD_WeightedWidth, 0,
                    attach_width_tag(spec, OC_CHAT_ICON_TERMINAL), (ULONG)OC_CHAT_ICON_BUTTON_WIDTH,
                EndGroup,
                CHILD_WeightedHeight, 0,
                LAYOUT_AddChild, HGroupObject,
                    /* Node LED: green = authenticated local node session,
                     * red = no session, blinking yellow = transition. */
                    LAYOUT_AddChild, gadgets[OC_GID_NODE_LED] = ButtonObject,
                        GA_ID, OC_GID_NODE_LED,
                        GA_RelVerify, TRUE,
                        GA_Text, "  ",
                        BUTTON_BackgroundPen, spec->led_pen,
                    ButtonEnd,
                    CHILD_WeightedWidth, 0,
                    CHILD_MinWidth, 18,
                    CHILD_MaxWidth, 24,
                    LAYOUT_AddChild, gadgets[OC_GID_SEND] = ButtonObject,
                        GA_ID, OC_GID_SEND,
                        GA_RelVerify, TRUE,
                        GA_Text, oc_text(MSG_BUTTON_SEND),
                    ButtonEnd,
                    LAYOUT_AddChild, gadgets[OC_GID_ABORT] = ButtonObject,
                        GA_ID, OC_GID_ABORT,
                        GA_RelVerify, TRUE,
                        GA_Disabled, TRUE,
                        GA_Text, oc_text(MSG_BUTTON_STOP),
                    ButtonEnd,
                    LAYOUT_AddChild, gadgets[OC_GID_CLEAR] = ButtonObject,
                        GA_ID, OC_GID_CLEAR,
                        GA_RelVerify, TRUE,
                        GA_Text, oc_text(MSG_BUTTON_CLEAR),
                    ButtonEnd,
                EndGroup,
                CHILD_WeightedHeight, 0,
            EndGroup,
            CHILD_WeightedWidth, oc_chat_split_amiga_weight(splits, OC_CHAT_SPLIT_PANE_DETAIL),
        EndGroup,
    EndWindow;
    if (window != NULL) {
        split.root = (Object *)gadgets[OC_GID_ROOT];
        split.status = (Object *)gadgets[OC_GID_STATUS];
        split.composer = (Object *)gadgets[OC_GID_INPUT];
    }
    oc_chat_split_amiga_objects(splits, window != NULL ? &split : NULL);
    return window;
}

void oc_chat_window_amiga_controls(struct Gadget *gadgets[OC_GID_LAST], struct Window *window,
    unsigned char shown[OC_GID_LAST], const oc_chat_controls_input *input)
{
    int disabled[OC_CHAT_CONTROLS];
    unsigned int i;
    if (window == NULL) return;
    oc_chat_window_controls(input, disabled);
    for (i = 0U; i < OC_CHAT_CONTROLS; i++) {
        unsigned int id;
        unsigned char want;
        id = oc_chat_controls[i];
        want = (unsigned char)(disabled[i] ? 2U : 1U);
        if (shown[id] == want) continue;
        shown[id] = want;
        SetGadgetAttrs(gadgets[id], window, NULL, GA_Disabled, (ULONG)(disabled[i] != 0), TAG_END);
    }
}

/* --- Window input and the clipboard -------------------------------------- */

/* Opened only while a transcript selection is written to the clipboard. */
struct Library *IFFParseBase = NULL;

#define CHAT_ID_FTXT MAKE_ID('F','T','X','T')
#define CHAT_ID_CHRS MAKE_ID('C','H','R','S')

void oc_chat_input_amiga_read(const struct IntuiMessage *message, oc_chat_input_event *event)
{
    memset(event, 0, sizeof(*event));
    event->x = message->MouseX;
    event->y = message->MouseY;
    event->code = message->Code;
    switch (message->Class) {
    case IDCMP_MOUSEMOVE:
        event->kind = OC_CHAT_INPUT_MOUSEMOVE;
        break;
    case IDCMP_MOUSEBUTTONS:
        event->kind = OC_CHAT_INPUT_MOUSEBUTTONS;
        event->menu_down = message->Code == MENUDOWN;
        break;
    case IDCMP_RAWKEY:
        event->kind = OC_CHAT_INPUT_RAWKEY;
        break;
    case IDCMP_IDCMPUPDATE:
        event->kind = OC_CHAT_INPUT_UPDATE;
        event->refresh_request =
            FindTagItem(LAYOUT_RequestRefresh, (struct TagItem *)message->IAddress) != NULL;
        event->layout_request = !event->refresh_request &&
            FindTagItem(LAYOUT_RequestLayout, (struct TagItem *)message->IAddress) != NULL;
        break;
    default:
        event->kind = OC_CHAT_INPUT_OTHER;
        break;
    }
}

void oc_chat_input_amiga_box(const struct Gadget *gadget, oc_chat_input_box *box)
{
    box->present = gadget != NULL;
    box->left = gadget != NULL ? gadget->LeftEdge : 0;
    box->top = gadget != NULL ? gadget->TopEdge : 0;
    box->width = gadget != NULL ? gadget->Width : 0;
    box->height = gadget != NULL ? gadget->Height : 0;
}

void oc_chat_input_amiga_trap(struct Window *window, oc_chat_input_trap trap)
{
    if (window == NULL || trap == OC_CHAT_INPUT_TRAP_KEEP) return;
    Forbid();
    if (trap == OC_CHAT_INPUT_TRAP_SET) window->Flags |= WFLG_RMBTRAP;
    else window->Flags &= ~WFLG_RMBTRAP;
    Permit();
}

int oc_chat_input_amiga_clip_write(const char *text, size_t length)
{
    struct ClipboardHandle *clipboard;
    struct IFFHandle *iff;
    int ok;
    ok = 0;
    clipboard = NULL;
    iff = NULL;
    IFFParseBase = OpenLibrary("iffparse.library", 39UL);
    if (IFFParseBase == NULL) return 0;
    clipboard = OpenClipboard(0UL);
    iff = AllocIFF();
    if (clipboard != NULL && iff != NULL) {
        iff->iff_Stream = (ULONG)clipboard;
        InitIFFasClip(iff);
        if (OpenIFF(iff, IFFF_WRITE) == 0) {
            ok = PushChunk(iff, CHAT_ID_FTXT, ID_FORM, IFFSIZE_UNKNOWN) == 0 &&
                PushChunk(iff, 0L, CHAT_ID_CHRS, IFFSIZE_UNKNOWN) == 0 &&
                WriteChunkBytes(iff, (APTR)text, (LONG)length) == (LONG)length &&
                PopChunk(iff) == 0 && PopChunk(iff) == 0;
            CloseIFF(iff);
        }
    }
    if (iff != NULL) FreeIFF(iff);
    if (clipboard != NULL) CloseClipboard(clipboard);
    CloseLibrary(IFFParseBase);
    IFFParseBase = NULL;
    return ok;
}

int oc_chat_input_amiga_composer_marked(struct Gadget *composer)
{
    ULONG marked;
    marked = FALSE;
    GetAttr(GA_TEXTEDITOR_AreaMarked, (Object *)composer, &marked);
    return marked != FALSE;
}

int oc_chat_input_amiga_composer_copy(struct Window *window, struct Gadget *composer)
{
    return DoGadgetMethod(composer, window, NULL, GM_TEXTEDITOR_ARexxCmd, NULL, (ULONG)"COPY") != 0UL;
}

int oc_chat_input_amiga_composer_paste(struct Window *window, struct Gadget *root,
    struct Gadget *composer)
{
    ActivateLayoutGadget(root, window, NULL, (Object)composer);
    return DoGadgetMethod(composer, window, NULL, GM_TEXTEDITOR_ARexxCmd, NULL, (ULONG)"PASTE") != 0UL;
}
