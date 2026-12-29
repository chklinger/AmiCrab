#include <string.h>

#include <exec/lists.h>
#include <intuition/gadgetclass.h>
#include <intuition/intuition.h>
#include <reaction/reaction.h>
#include <reaction/reaction_macros.h>

#include <classes/window.h>
#include <gadgets/button.h>
#include <gadgets/checkbox.h>
#include <gadgets/chooser.h>
#include <gadgets/integer.h>
#include <gadgets/layout.h>
#include <gadgets/space.h>
#include <images/bevel.h>
#include <images/label.h>

#include <proto/button.h>
#include <proto/checkbox.h>
#include <proto/chooser.h>
#include <proto/exec.h>
#include <proto/integer.h>
#include <proto/intuition.h>
#include <proto/label.h>
#include <proto/layout.h>
#include <proto/space.h>
#include <proto/window.h>
#include <clib/alib_protos.h>

#include "openclaw/oc_screen_grab_amiga.h"
#include "openclaw/oc_shot_req_amiga.h"
#include "openclaw/oc_text.h"

/* The preview's frame around the largest picture it may show. */
#define REQ_PREVIEW_MARGIN 4UL

static const unsigned long mode_texts[OC_SHOT_MODES] = {
    MSG_SHOT_MODE_SCREEN, MSG_SHOT_MODE_WINDOW, MSG_SHOT_MODE_RECT
};

void oc_shot_req_init(oc_shot_req *req)
{
    if (req == NULL) return;
    memset(req, 0, sizeof(*req));
    NewList(&req->modes);
}

static void free_modes(oc_shot_req *req)
{
    struct Node *node;
    if (!req->modes_ready) return;
    while ((node = RemHead(&req->modes)) != NULL) FreeChooserNode(node);
    req->modes_ready = 0;
}

/* One chooser label per capture mode, in the order of oc_shot_mode. */
static int make_modes(oc_shot_req *req)
{
    unsigned int i;
    NewList(&req->modes);
    req->modes_ready = 1;
    for (i = 0U; i < OC_SHOT_MODES; i++) {
        struct Node *node;
        node = AllocChooserNode(CNA_Text, (ULONG)oc_text(mode_texts[i]), TAG_END);
        if (node == NULL) {
            free_modes(req);
            return 0;
        }
        AddTail(&req->modes, node);
    }
    return 1;
}

/* The picture, centred in the preview gadget's box. */
static ULONG preview_render(struct Hook *hook, Object *object, struct gpRender *message)
{
    oc_shot_req *req;
    struct IBox *box;
    long left;
    long top;
    req = (oc_shot_req *)hook->h_Data;
    box = NULL;
    if (req == NULL || message == NULL || message->gpr_RPort == NULL ||
        req->picture.thumb == NULL || req->screen == NULL)
        return 0UL;
    GetAttr(SPACE_AreaBox, object, (ULONG *)&box);
    if (box == NULL || (unsigned long)box->Width < req->picture.thumb_width ||
        (unsigned long)box->Height < req->picture.thumb_height)
        return 0UL;
    left = (long)box->Left + ((long)box->Width - (long)req->picture.thumb_width) / 2L;
    top = (long)box->Top + ((long)box->Height - (long)req->picture.thumb_height) / 2L;
    (void)oc_screen_grab_draw_rgb(message->gpr_RPort, req->screen, left, top,
        req->picture.thumb_width, req->picture.thumb_height, req->picture.thumb);
    return 0UL;
}

/* Capture/Attach and Cancel/Discard, the same row in both windows; the
 * options have Save between them (0.9.40; Apply since 0.9.37), so the
 * outer two stay where they were. */
static Object *button_row(oc_shot_req *req, unsigned long confirm, unsigned long cancel,
    int with_apply)
{
    Object *apply;
    apply = NULL;
    if (with_apply) {
        apply = ButtonObject,
            GA_ID, OC_SHOT_REQ_GID_APPLY,
            GA_RelVerify, TRUE,
            GA_Text, oc_text(MSG_SHOT_BUTTON_SAVE),
        ButtonEnd;
        if (apply == NULL) return NULL;
        req->gadgets[OC_SHOT_REQ_GID_APPLY] = (struct Gadget *)apply;
    }
    return HGroupObject,
        LAYOUT_EvenSize, TRUE,
        LAYOUT_AddChild, req->gadgets[OC_SHOT_REQ_GID_CONFIRM] = ButtonObject,
            GA_ID, OC_SHOT_REQ_GID_CONFIRM,
            GA_RelVerify, TRUE,
            /* Ghosted while nothing can be captured (the settings item). */
            GA_Disabled, (ULONG)(with_apply && !req->capture_allowed),
            GA_Text, oc_text(confirm),
        ButtonEnd,
        apply != NULL ? LAYOUT_AddChild : TAG_IGNORE, apply,
        LAYOUT_AddChild, req->gadgets[OC_SHOT_REQ_GID_CANCEL] = ButtonObject,
            GA_ID, OC_SHOT_REQ_GID_CANCEL,
            GA_RelVerify, TRUE,
            GA_Text, oc_text(cancel),
        ButtonEnd,
    EndGroup;
}

/* A key as the hotkeys window shows it: a long description cut to
 * REQ_KEY_SHOWN characters and "..." (the window must fit 640 pixels). */
#define REQ_KEY_SHOWN 24U
static const char *shown_key(char *buffer, size_t capacity, const char *key)
{
    size_t length;
    length = strlen(key);
    if (length <= REQ_KEY_SHOWN || capacity < REQ_KEY_SHOWN + 4U) return key;
    memcpy(buffer, key, REQ_KEY_SHOWN);
    memcpy(buffer + REQ_KEY_SHOWN, "...", 4U);
    return buffer;
}

/* The order of the hotkeys window's rows, with their labels. */
static const oc_shot_mode key_modes[OC_SHOT_MODES] = {
    OC_SHOT_MODE_RECT, OC_SHOT_MODE_SCREEN, OC_SHOT_MODE_WINDOW
};
static const unsigned long key_labels[OC_SHOT_MODES] = {
    MSG_SHOT_HOTKEY_RECT, MSG_SHOT_HOTKEY_SCREEN, MSG_SHOT_HOTKEY_WINDOW
};

/* One row per key: the key as it is set, and why it does not work when
 * it does not ("ctrl alt s", "ctrl alt q (own key)", "off (no key
 * set)", "ctrl alt f (off in Exchange)" ...). */
static void key_rows(oc_shot_req *req, const oc_shot_options *options,
    const oc_shot_key_report *report)
{
    unsigned int i;
    for (i = 0U; i < OC_SHOT_MODES; i++) {
        char cut[REQ_KEY_SHOWN + 4U];
        const char *key;
        oc_shot_key_state state;
        unsigned long text;
        state = oc_shot_key_state_of(options, key_modes[i], report);
        text = oc_shot_key_state_text(state);
        key = shown_key(cut, sizeof(cut), oc_shot_options_hotkey(options, key_modes[i]));
        if (text == 0UL) {
            req->key_rows[i][0] = '\0';
            strncat(req->key_rows[i], key, sizeof(req->key_rows[i]) - 1U);
        } else {
            (void)oc_text_fill(req->key_rows[i], sizeof(req->key_rows[i]), oc_text(text), &key, 1U);
        }
    }
}

static Object *window_frame(struct Screen *screen, int custom_screen, unsigned long title,
    Object *contents)
{
    if (contents == NULL) return NULL;
    return WindowObject,
        /* The chat's own screen is private: it is no public screen. */
        custom_screen ? WA_CustomScreen : WA_PubScreen, screen,
        WA_Title, oc_text(title),
        WA_ScreenTitle, oc_text(MSG_SCREEN_TITLE),
        WA_Activate, TRUE,
        WA_DepthGadget, TRUE,
        WA_DragBar, TRUE,
        WA_CloseGadget, TRUE,
        WINDOW_Position, WPOS_CENTERSCREEN,
        WINDOW_ParentGroup, contents,
    EndWindow;
}

static Object *options_contents(oc_shot_req *req, const oc_shot_options *options)
{
    return VGroupObject,
        LAYOUT_SpaceOuter, TRUE,
        LAYOUT_DeferLayout, FALSE,
        LAYOUT_AddChild, req->gadgets[OC_SHOT_REQ_GID_MODE] = ChooserObject,
            GA_ID, OC_SHOT_REQ_GID_MODE,
            GA_RelVerify, TRUE,
            GA_TabCycle, TRUE,
            CHOOSER_PopUp, TRUE,
            CHOOSER_Labels, &req->modes,
            CHOOSER_Selected, (ULONG)options->mode,
        ChooserEnd,
        CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_SHOT_LABEL_MODE), LabelEnd,
        CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, req->gadgets[OC_SHOT_REQ_GID_DELAY] = IntegerObject,
            GA_ID, OC_SHOT_REQ_GID_DELAY,
            GA_RelVerify, TRUE,
            GA_TabCycle, TRUE,
            INTEGER_Number, (ULONG)options->delay,
            INTEGER_Minimum, 0,
            INTEGER_Maximum, OC_SHOT_DELAY_MAX,
        IntegerEnd,
        CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_SHOT_LABEL_DELAY), LabelEnd,
        CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, req->gadgets[OC_SHOT_REQ_GID_HIDE] = CheckBoxObject,
            GA_ID, OC_SHOT_REQ_GID_HIDE,
            GA_RelVerify, TRUE,
            GA_Selected, (ULONG)(options->hide != 0),
            GA_Text, oc_text(MSG_SHOT_LABEL_HIDE),
        CheckBoxEnd,
        CHILD_WeightedHeight, 0,
        /* Only the controls (0.9.40): what Capture, Save and the hotkeys
         * do is in the AmigaGuide; the hotkeys themselves are one press
         * away, as they are set now. */
        LAYOUT_AddChild, HGroupObject,
            LAYOUT_AddChild, req->gadgets[OC_SHOT_REQ_GID_KEYS] = ButtonObject,
                GA_ID, OC_SHOT_REQ_GID_KEYS,
                GA_RelVerify, TRUE,
                GA_Text, oc_text(MSG_SHOT_BUTTON_KEYS),
            ButtonEnd,
            CHILD_WeightedWidth, 0,
            LAYOUT_AddChild, SpaceObject, SpaceEnd,
        EndGroup,
        CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, button_row(req, MSG_SHOT_BUTTON_CAPTURE, MSG_SHOT_BUTTON_CANCEL, 1),
        CHILD_WeightedHeight, 0,
    EndGroup;
}

static Object *review_contents(oc_shot_req *req)
{
    return VGroupObject,
        LAYOUT_SpaceOuter, TRUE,
        LAYOUT_DeferLayout, FALSE,
        LAYOUT_AddChild, req->gadgets[OC_SHOT_REQ_GID_PREVIEW] = SpaceObject,
            GA_ID, OC_SHOT_REQ_GID_PREVIEW,
            GA_ReadOnly, TRUE,
            SPACE_MinWidth, OC_SCREEN_GRAB_THUMB_WIDTH + 2UL * REQ_PREVIEW_MARGIN,
            SPACE_MinHeight, OC_SCREEN_GRAB_THUMB_HEIGHT + 2UL * REQ_PREVIEW_MARGIN,
            SPACE_BevelStyle, BVS_FIELD,
            SPACE_RenderHook, &req->preview_hook,
        SpaceEnd,
        LAYOUT_AddChild, ButtonObject,
            GA_ReadOnly, TRUE,
            GA_Text, req->info,
        ButtonEnd,
        CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, ButtonObject,
            GA_ReadOnly, TRUE,
            GA_Text, oc_text(MSG_SHOT_REVIEW_HINT),
        ButtonEnd,
        CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, button_row(req, MSG_SHOT_BUTTON_ATTACH, MSG_SHOT_BUTTON_DISCARD, 0),
        CHILD_WeightedHeight, 0,
    EndGroup;
}

/* The hotkeys window: one label and one line per key, and OK. */
static Object *keys_contents(oc_shot_req *req)
{
    Object *group;
    Object *rows[OC_SHOT_MODES];
    unsigned int i;
    for (i = 0U; i < OC_SHOT_MODES; i++) {
        rows[i] = ButtonObject,
            GA_ReadOnly, TRUE,
            GA_Text, req->key_rows[i],
            BUTTON_BevelStyle, BVS_NONE,
            BUTTON_Justification, BCJ_LEFT,
        ButtonEnd;
    }
    group = VGroupObject,
        LAYOUT_SpaceOuter, TRUE,
        LAYOUT_DeferLayout, FALSE,
        LAYOUT_AddChild, rows[0],
        CHILD_Label, LabelObject, LABEL_Text, oc_text(key_labels[0]), LabelEnd,
        CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, rows[1],
        CHILD_Label, LabelObject, LABEL_Text, oc_text(key_labels[1]), LabelEnd,
        CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, rows[2],
        CHILD_Label, LabelObject, LABEL_Text, oc_text(key_labels[2]), LabelEnd,
        CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, HGroupObject,
            LAYOUT_AddChild, SpaceObject, SpaceEnd,
            LAYOUT_AddChild, req->gadgets[OC_SHOT_REQ_GID_KEYS_OK] = ButtonObject,
                GA_ID, OC_SHOT_REQ_GID_KEYS_OK,
                GA_RelVerify, TRUE,
                GA_Text, oc_text(MSG_SHOT_KEYS_BUTTON_OK),
            ButtonEnd,
            CHILD_WeightedWidth, 0,
            LAYOUT_AddChild, SpaceObject, SpaceEnd,
        EndGroup,
        CHILD_WeightedHeight, 0,
    EndGroup;
    return group;
}

static void keys_close(oc_shot_req *req)
{
    if (req->keys_object != NULL) DisposeObject(req->keys_object);
    req->keys_object = NULL;
    req->keys_window = NULL;
    req->gadgets[OC_SHOT_REQ_GID_KEYS_OK] = NULL;
}

/* The hotkeys window in front of the options (one at a time). */
static int keys_open(oc_shot_req *req)
{
    if (req->keys_window != NULL) {
        WindowToFront(req->keys_window);
        ActivateWindow(req->keys_window);
        return 1;
    }
    if (req->options_screen == NULL) return 0;
    req->keys_object = window_frame(req->options_screen, req->custom_screen, MSG_SHOT_KEYS_TITLE,
        keys_contents(req));
    if (req->keys_object != NULL)
        req->keys_window = (struct Window *)RA_OpenWindow(req->keys_object);
    if (req->keys_window == NULL) {
        keys_close(req);
        return 0;
    }
    WindowToFront(req->keys_window);
    ActivateWindow(req->keys_window);
    return 1;
}

/* Opens the built window; on failure everything is taken down again. */
static int open_window(oc_shot_req *req, oc_shot_req_kind kind)
{
    if (req->window_object != NULL)
        req->window = (struct Window *)RA_OpenWindow(req->window_object);
    if (req->window == NULL) {
        oc_shot_req_close(req);
        return 0;
    }
    /*
     * Intuition carries out WindowToFront() and ActivateWindow() later, in
     * the order they were asked for. The chat window may just have been
     * asked to the front (it comes back for the review): that request is
     * still on its way and would put the chat window over this one, which
     * lies inside it. Asking again for this window, after it, settles the
     * order whatever the machine's speed (0.9.27 left the review hidden
     * behind the chat window on fast systems).
     */
    WindowToFront(req->window);
    ActivateWindow(req->window);
    req->kind = kind;
    return 1;
}

int oc_shot_req_open_options(oc_shot_req *req, struct Screen *screen, int custom_screen,
    const oc_shot_options *options, int capture_allowed, const oc_shot_key_report *report)
{
    if (req == NULL || screen == NULL || options == NULL || req->window_object != NULL) return 0;
    /* The classes come with ReAction; without one there is no window. */
    if (ChooserBase == NULL || IntegerBase == NULL || CheckBoxBase == NULL) return 0;
    if (!make_modes(req)) return 0;
    req->capture_allowed = capture_allowed != 0;
    req->options_screen = screen;
    req->custom_screen = custom_screen != 0;
    key_rows(req, options, report);
    req->window_object = window_frame(screen, custom_screen, MSG_SHOT_WINDOW_TITLE,
        options_contents(req, options));
    return open_window(req, OC_SHOT_REQ_OPTIONS);
}

int oc_shot_req_open_review(oc_shot_req *req, struct Screen *screen, int custom_screen,
    const oc_shot_req_picture *picture)
{
    char width[12];
    char height[12];
    char bytes[12];
    const char *sizes[3];
    if (req == NULL || screen == NULL || picture == NULL || req->window_object != NULL) return 0;
    req->screen = screen;
    req->picture = *picture;
    req->preview_hook.h_Entry = (HOOKFUNC)HookEntry;
    req->preview_hook.h_SubEntry = (HOOKFUNC)preview_render;
    req->preview_hook.h_Data = req;
    sizes[0] = oc_text_number(width, picture->width);
    sizes[1] = oc_text_number(height, picture->height);
    sizes[2] = oc_text_number(bytes, picture->bytes);
    (void)oc_text_fill(req->info, sizeof(req->info), oc_text(MSG_SHOT_REVIEW_INFO), sizes, 3U);
    req->window_object = window_frame(screen, custom_screen, MSG_SHOT_REVIEW_TITLE,
        review_contents(req));
    return open_window(req, OC_SHOT_REQ_REVIEW);
}

ULONG oc_shot_req_sigmask(const oc_shot_req *req)
{
    ULONG mask;
    ULONG keys;
    if (req == NULL || req->window_object == NULL) return 0UL;
    mask = 0UL;
    GetAttr(WINDOW_SigMask, req->window_object, &mask);
    if (req->keys_object != NULL) {
        keys = 0UL;
        GetAttr(WINDOW_SigMask, req->keys_object, &keys);
        mask |= keys;
    }
    return mask;
}

/* The hotkeys window's input: OK and the close gadget close it. */
static void keys_handle(oc_shot_req *req)
{
    ULONG result;
    UWORD code;
    int close;
    if (req->keys_object == NULL) return;
    close = 0;
    while ((result = RA_HandleInput(req->keys_object, &code)) != WMHI_LASTMSG) {
        switch (result & WMHI_CLASSMASK) {
        case WMHI_CLOSEWINDOW:
            close = 1;
            break;
        case WMHI_GADGETUP:
            if ((result & WMHI_GADGETMASK) == OC_SHOT_REQ_GID_KEYS_OK) close = 1;
            break;
        default:
            break;
        }
    }
    if (close) {
        keys_close(req);
        req->keys_event = OC_SHOT_REQ_KEYS_CLOSED;
        /* Back to the options, where the user came from. */
        if (req->window != NULL) ActivateWindow(req->window);
    }
}

/* The gadgets' values into the options (bounded again by the flow). */
static void read_options(oc_shot_req *req, oc_shot_options *options)
{
    ULONG value;
    if (options == NULL) return;
    value = 0UL;
    GetAttr(CHOOSER_Selected, (Object *)req->gadgets[OC_SHOT_REQ_GID_MODE], &value);
    options->mode = value < OC_SHOT_MODES ? (oc_shot_mode)value : OC_SHOT_MODE_SCREEN;
    value = 0UL;
    GetAttr(INTEGER_Number, (Object *)req->gadgets[OC_SHOT_REQ_GID_DELAY], &value);
    options->delay = value <= OC_SHOT_DELAY_MAX ? (unsigned int)value : OC_SHOT_DELAY_MAX;
    value = 0UL;
    GetAttr(GA_Selected, (Object *)req->gadgets[OC_SHOT_REQ_GID_HIDE], &value);
    options->hide = value != 0UL;
}

oc_shot_req_action oc_shot_req_handle(oc_shot_req *req, oc_shot_options *options)
{
    ULONG result;
    UWORD code;
    oc_shot_req_action action;
    if (req == NULL || req->window_object == NULL) return OC_SHOT_REQ_ACTION_NONE;
    action = OC_SHOT_REQ_ACTION_NONE;
    req->keys_event = OC_SHOT_REQ_KEYS_NONE;
    keys_handle(req);
    while ((result = RA_HandleInput(req->window_object, &code)) != WMHI_LASTMSG) {
        /* The first decision stands; the rest of the queue is only drained. */
        if (action != OC_SHOT_REQ_ACTION_NONE) continue;
        switch (result & WMHI_CLASSMASK) {
        case WMHI_CLOSEWINDOW:
            action = OC_SHOT_REQ_ACTION_CANCEL;
            break;
        case WMHI_GADGETUP:
            if ((result & WMHI_GADGETMASK) == OC_SHOT_REQ_GID_CONFIRM) {
                if (req->kind != OC_SHOT_REQ_OPTIONS || req->capture_allowed)
                    action = OC_SHOT_REQ_ACTION_CONFIRM;
            } else if ((result & WMHI_GADGETMASK) == OC_SHOT_REQ_GID_APPLY &&
                req->kind == OC_SHOT_REQ_OPTIONS) {
                action = OC_SHOT_REQ_ACTION_APPLY;
            } else if ((result & WMHI_GADGETMASK) == OC_SHOT_REQ_GID_CANCEL) {
                action = OC_SHOT_REQ_ACTION_CANCEL;
            } else if ((result & WMHI_GADGETMASK) == OC_SHOT_REQ_GID_KEYS &&
                req->kind == OC_SHOT_REQ_OPTIONS) {
                req->keys_event = keys_open(req) ? OC_SHOT_REQ_KEYS_SHOWN : OC_SHOT_REQ_KEYS_FAILED;
            }
            break;
        default:
            break;
        }
    }
    if ((action == OC_SHOT_REQ_ACTION_CONFIRM || action == OC_SHOT_REQ_ACTION_APPLY) &&
        req->kind == OC_SHOT_REQ_OPTIONS)
        read_options(req, options);
    return action;
}

/* "shotNAME LEFT TOP WIDTH HEIGHT\n" of one gadget, screen coordinates. */
static int geometry_line(const oc_shot_req *req, unsigned int id, const char *name,
    char *text, size_t capacity)
{
    const struct Gadget *gadget;
    const struct Window *window;
    char number[12];
    long values[4];
    unsigned int i;
    size_t used;
    gadget = id == 0U ? NULL : req->gadgets[id];
    window = id == OC_SHOT_REQ_GID_KEYS_OK || id == 0U ? req->keys_window : req->window;
    if ((id != 0U && gadget == NULL) || window == NULL) return 1;
    if (id != 0U) {
        values[0] = (long)window->LeftEdge + (long)gadget->LeftEdge;
        values[1] = (long)window->TopEdge + (long)gadget->TopEdge;
        values[2] = (long)gadget->Width;
        values[3] = (long)gadget->Height;
    } else {
        /* The window itself. */
        values[0] = (long)window->LeftEdge;
        values[1] = (long)window->TopEdge;
        values[2] = (long)window->Width;
        values[3] = (long)window->Height;
    }
    used = strlen(text);
    if (used + strlen(name) + 4U * 12U + 2U > capacity) return 0;
    strcat(text, name);
    for (i = 0U; i < 4U; i++) {
        strcat(text, " ");
        strcat(text, oc_text_number(number, values[i] < 0L ? 0UL : (unsigned long)values[i]));
    }
    strcat(text, "\n");
    return 1;
}

int oc_shot_req_geometry(const oc_shot_req *req, char *text, size_t capacity)
{
    if (req == NULL || text == NULL || capacity == 0U || req->kind != OC_SHOT_REQ_OPTIONS ||
        req->window == NULL)
        return 0;
    text[0] = '\0';
    return geometry_line(req, OC_SHOT_REQ_GID_MODE, "shotmode", text, capacity) &&
        geometry_line(req, OC_SHOT_REQ_GID_DELAY, "shotdelay", text, capacity) &&
        geometry_line(req, OC_SHOT_REQ_GID_HIDE, "shothide", text, capacity) &&
        geometry_line(req, OC_SHOT_REQ_GID_KEYS, "shotkeys", text, capacity) &&
        geometry_line(req, OC_SHOT_REQ_GID_CONFIRM, "shotcapture", text, capacity) &&
        geometry_line(req, OC_SHOT_REQ_GID_APPLY, "shotsave", text, capacity) &&
        geometry_line(req, OC_SHOT_REQ_GID_CANCEL, "shotcancel", text, capacity) &&
        geometry_line(req, OC_SHOT_REQ_GID_KEYS_OK, "keysok", text, capacity) &&
        geometry_line(req, 0U, "keyswindow", text, capacity);
}

void oc_shot_req_close(oc_shot_req *req)
{
    if (req == NULL) return;
    /* The hotkeys window goes with the options (its rows are ours). */
    keys_close(req);
    /* The window goes before the labels its chooser points at. */
    if (req->window_object != NULL) DisposeObject(req->window_object);
    req->window_object = NULL;
    req->window = NULL;
    free_modes(req);
    memset(req->gadgets, 0, sizeof(req->gadgets));
    memset(&req->picture, 0, sizeof(req->picture));
    req->screen = NULL;
    req->kind = OC_SHOT_REQ_NONE;
    req->capture_allowed = 0;
    req->options_screen = NULL;
    req->custom_screen = 0;
    memset(req->key_rows, 0, sizeof(req->key_rows));
}
