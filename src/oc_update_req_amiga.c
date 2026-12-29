#include <string.h>

#include <exec/lists.h>
#include <intuition/gadgetclass.h>
#include <intuition/icclass.h>
#include <intuition/intuition.h>
#include <reaction/reaction.h>
#include <reaction/reaction_macros.h>

#include <classes/window.h>
#include <gadgets/button.h>
#include <gadgets/chooser.h>
#include <gadgets/fuelgauge.h>
#include <gadgets/layout.h>
#include <gadgets/scroller.h>
#include <gadgets/string.h>
#include <gadgets/texteditor.h>
#include <images/bevel.h>
#include <images/label.h>

#include <proto/button.h>
#include <proto/chooser.h>
#include <proto/exec.h>
#include <proto/fuelgauge.h>
#include <proto/intuition.h>
#include <proto/label.h>
#include <proto/graphics.h>
#include <proto/layout.h>
#include <proto/scroller.h>
#include <proto/string.h>
#include <proto/texteditor.h>
#include <proto/window.h>
#include <clib/alib_protos.h>

#include "openclaw/oc_text.h"
#include "openclaw/oc_update_keys.h"
#include "openclaw/oc_update_req_amiga.h"

static const unsigned long check_texts[4] = {
    MSG_UPDATE_CHECK_STARTUP, MSG_UPDATE_CHECK_DAILY, MSG_UPDATE_CHECK_WEEKLY, MSG_UPDATE_CHECK_OFF
};
/* Chooser order -> schedule. */
static const oc_update_schedule check_order[4] = {
    OC_UPDATE_SCHEDULE_STARTUP, OC_UPDATE_SCHEDULE_DAILY, OC_UPDATE_SCHEDULE_WEEKLY, OC_UPDATE_SCHEDULE_OFF
};
static const unsigned long source_texts[3] = {
    MSG_UPDATE_SOURCE_GITHUB, MSG_UPDATE_SOURCE_HTTP, MSG_UPDATE_SOURCE_DRAWER
};

void oc_update_req_init(oc_update_req *req)
{
    if (req == NULL) return;
    memset(req, 0, sizeof(*req));
    NewList(&req->checks);
    NewList(&req->sources);
}

static void free_lists(oc_update_req *req)
{
    struct Node *node;
    if (!req->lists_ready) return;
    while ((node = RemHead(&req->checks)) != NULL) FreeChooserNode(node);
    while ((node = RemHead(&req->sources)) != NULL) FreeChooserNode(node);
    req->lists_ready = 0;
}

static int make_list(struct List *list, const unsigned long *texts, unsigned int count)
{
    unsigned int i;
    for (i = 0U; i < count; i++) {
        struct Node *node;
        node = AllocChooserNode(CNA_Text, (ULONG)oc_text(texts[i]), TAG_END);
        if (node == NULL) return 0;
        AddTail(list, node);
    }
    return 1;
}

static Object *text_line(const char *text)
{
    return ButtonObject,
        GA_ReadOnly, TRUE,
        GA_Text, text,
        BUTTON_Justification, BCJ_LEFT,
    ButtonEnd;
}

static Object *button(oc_update_req *req, unsigned int id, unsigned long text)
{
    Object *object;
    object = ButtonObject,
        GA_ID, id,
        GA_RelVerify, TRUE,
        GA_Text, oc_text(text),
    ButtonEnd;
    req->gadgets[id] = (struct Gadget *)object;
    return object;
}

static Object *window_frame(struct Screen *screen, int custom_screen, unsigned long title, Object *contents)
{
    if (contents == NULL) return NULL;
    return WindowObject,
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

static int open_window(oc_update_req *req, oc_update_req_kind kind)
{
    if (req->window_object != NULL) req->window = (struct Window *)RA_OpenWindow(req->window_object);
    if (req->window == NULL) {
        oc_update_req_close(req);
        return 0;
    }
    WindowToFront(req->window);
    ActivateWindow(req->window);
    req->kind = kind;
    return 1;
}

/* "0.9.38" or "0.9.38 (build 2)". */
static void version_text(char *out, size_t capacity, const oc_update_version *version)
{
    char plain[OC_UPDATE_VERSION_TEXT];
    char build[12];
    (void)oc_update_version_format(version, 0, plain, sizeof(plain));
    if (version->build == 0U) {
        strncpy(out, plain, capacity - 1U);
        out[capacity - 1U] = '\0';
        return;
    }
    (void)oc_text_format(out, capacity, MSG_UPDATE_VERSION_BUILD, plain, oc_text_number(build, version->build));
}

/* All note lines in one text, LF between them; an empty note stays an empty
 * line (a paragraph break). Empty lines at the end are dropped. Returns the
 * number of lines kept. */
static unsigned int notes_text(char *out, size_t capacity, const oc_update_offer *offer)
{
    unsigned int count;
    unsigned int i;
    size_t used;
    count = offer->note_count < OC_UPDATE_NOTES_MAX ? offer->note_count : OC_UPDATE_NOTES_MAX;
    while (count > 0U && offer->notes[count - 1U][0] == '\0') count--;
    used = 0U;
    out[0] = '\0';
    for (i = 0U; i < count; i++) {
        size_t length;
        length = strlen(offer->notes[i]);
        if (used + length + 2U > capacity) break;
        if (i > 0U) out[used++] = '\n';
        memcpy(out + used, offer->notes[i], length);
        used += length;
        out[used] = '\0';
    }
    return i;
}

/* A plain line of text: a read-only button without bevel (it sizes itself
 * to its text like the other lines of these windows), '_' shown as it is. */
static Object *plain_line(const char *text, ULONG justification)
{
    return ButtonObject,
        GA_ReadOnly, TRUE,
        GA_Underscore, 0,
        GA_Text, text,
        BUTTON_BevelStyle, BVS_NONE,
        BUTTON_Transparent, TRUE,
        BUTTON_Justification, justification,
    ButtonEnd;
}

/* The notes field's size from the screen: about 64 columns and 9 rows of the
 * screen font, never wider or higher than what is left of the screen around
 * the header, the footer, the buttons and the window borders. */
static void notes_size(struct Screen *screen, unsigned int extra_lines, ULONG *width, ULONG *height)
{
    long row;
    long column;
    long room;
    long w;
    long h;
    row = screen->Font != NULL ? (long)screen->Font->ta_YSize : 8L;
    if (row < 6L) row = 6L;
    column = (long)TextLength(&screen->RastPort, (CONST_STRPTR)"n", 1);
    if (column < 4L) column = 4L;
    w = 64L * column;
    if (w > (long)screen->Width - 96L) w = (long)screen->Width - 96L;
    if (w < 240L) w = 240L;
    /* Title bar, header and footer lines, the button row, spacing. */
    room = (long)screen->Height - ((long)screen->BarHeight + 1L + (long)screen->WBorTop + row + 1L) -
        (long)(3U + extra_lines) * (row + 2L) - (row + 8L) - 12L * 4L - (long)screen->WBorBottom;
    h = 9L * (row + 1L) + 6L;
    if (h > room) h = room;
    if (h < 3L * (row + 1L) + 6L) h = 3L * (row + 1L) + 6L;
    *width = (ULONG)w;
    *height = (ULONG)h;
}

int oc_update_req_open_offer(oc_update_req *req, struct Screen *screen, int custom_screen,
    const oc_update_offer *offer, const oc_update_version *installed, oc_update_source_kind source)
{
    /* Scroller <-> texteditor, both ways (BOOPSI interconnection). */
    /* GA_ID is dropped: neither gadget may take the other's ID. */
    static struct TagItem to_editor[] = {
        { SCROLLER_Top, GA_TEXTEDITOR_Prop_First },
        { GA_ID, TAG_IGNORE },
        { TAG_END, 0 }
    };
    static struct TagItem to_scroller[] = {
        { GA_TEXTEDITOR_Prop_First, SCROLLER_Top },
        { GA_TEXTEDITOR_Prop_Entries, SCROLLER_Total },
        { GA_TEXTEDITOR_Prop_Visible, SCROLLER_Visible },
        { GA_ID, TAG_IGNORE },
        { TAG_END, 0 }
    };
    char version[64];
    char size[12];
    Object *notes;
    Object *scroller;
    Object *field;
    ULONG width;
    ULONG height;
    unsigned int lines;
    int test_build;
    if (req == NULL || screen == NULL || offer == NULL || installed == NULL || req->window_object != NULL) return 0;
    version_text(version, sizeof(version), &offer->version);
    (void)oc_text_format(req->lines[0], OC_UPDATE_REQ_LINE, MSG_UPDATE_AVAILABLE, version, NULL);
    version_text(version, sizeof(version), installed);
    (void)oc_text_format(req->lines[1], OC_UPDATE_REQ_LINE, MSG_UPDATE_INSTALLED, version, NULL);
    (void)oc_text_format(req->lines[2], OC_UPDATE_REQ_LINE, MSG_UPDATE_SIZE,
        oc_text_number(size, (offer->archive_size + 1023UL) / 1024UL), offer->date);
    (void)oc_text_format(req->lines[3], OC_UPDATE_REQ_LINE, MSG_UPDATE_FROM,
        oc_text((unsigned int)source < 3U ? source_texts[source] : MSG_UPDATE_SOURCE_GITHUB), NULL);
    lines = notes_text(req->notes, sizeof(req->notes), offer);
    test_build = oc_update_is_test_build();
    notes = NULL;
    scroller = NULL;
    if (lines > 0U) {
        notes_size(screen, test_build ? 2U : 1U, &width, &height);
        scroller = ScrollerObject,
            GA_ID, OC_UPDATE_REQ_GID_NOTES_SCROLL,
            SCROLLER_Orientation, SORIENT_VERT,
            SCROLLER_Arrows, TRUE,
            SCROLLER_Top, 0,
            SCROLLER_Total, 1,
            SCROLLER_Visible, 1,
        ScrollerEnd;
        if (scroller != NULL) notes = TextEditorObject,
            GA_ID, OC_UPDATE_REQ_GID_NOTES,
            GA_ReadOnly, TRUE,
            GA_TEXTEDITOR_Contents, req->notes,
            ICA_TARGET, scroller,
            ICA_MAP, to_scroller,
        TextEditorEnd;
        if (notes == NULL) {
            if (scroller != NULL) DisposeObject(scroller);
            return 0;
        }
        SetAttrs(scroller, ICA_TARGET, notes, ICA_MAP, to_editor, TAG_END);
        req->gadgets[OC_UPDATE_REQ_GID_NOTES] = (struct Gadget *)notes;
        req->gadgets[OC_UPDATE_REQ_GID_NOTES_SCROLL] = (struct Gadget *)scroller;
    }
    /* One field for all notes: the read-only editor and its scroller. */
    field = NULL;
    if (notes != NULL) {
        field = HGroupObject,
            LAYOUT_SpaceInner, FALSE,
            LAYOUT_AddChild, notes,
            CHILD_MinWidth, width, CHILD_MinHeight, height,
            LAYOUT_AddChild, scroller,
            CHILD_WeightedWidth, 0,
        EndGroup;
        if (field == NULL) {
            /* Whether a failed layout disposed its children is not
             * documented: never risk disposing them twice. */
            memset(req->gadgets, 0, sizeof(req->gadgets));
            return 0;
        }
    }
    req->window_object = window_frame(screen, custom_screen, MSG_UPDATE_TITLE, VGroupObject,
        LAYOUT_SpaceOuter, TRUE,
        LAYOUT_DeferLayout, FALSE,
        LAYOUT_AddChild, plain_line(req->lines[0], BCJ_LEFT), CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, plain_line(req->lines[1], BCJ_LEFT), CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, HGroupObject,
            LAYOUT_AddChild, plain_line(req->lines[2], BCJ_LEFT),
            LAYOUT_AddChild, plain_line(req->lines[3], BCJ_RIGHT),
        EndGroup, CHILD_WeightedHeight, 0,
        field != NULL ? LAYOUT_AddChild : TAG_IGNORE, field,
        test_build ? LAYOUT_AddChild : TAG_IGNORE, test_build ? plain_line(oc_text(MSG_UPDATE_TEST_BUILD), BCJ_LEFT) : NULL,
        CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, plain_line(oc_text(MSG_UPDATE_CONSENT_HINT), BCJ_LEFT), CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, HGroupObject,
            LAYOUT_EvenSize, TRUE,
            LAYOUT_AddChild, button(req, OC_UPDATE_REQ_GID_UPDATE, MSG_UPDATE_BUTTON_UPDATE),
            LAYOUT_AddChild, button(req, OC_UPDATE_REQ_GID_LATER, MSG_UPDATE_BUTTON_LATER),
            LAYOUT_AddChild, button(req, OC_UPDATE_REQ_GID_IGNORE, MSG_UPDATE_BUTTON_IGNORE),
        EndGroup, CHILD_WeightedHeight, 0,
    EndGroup);
    return open_window(req, OC_UPDATE_REQ_OFFER);
}

int oc_update_req_open_progress(oc_update_req *req, struct Screen *screen, int custom_screen,
    const char *version_line)
{
    Object *gauge;
    if (req == NULL || screen == NULL || req->window_object != NULL) return 0;
    strncpy(req->lines[0], version_line != NULL ? version_line : "", OC_UPDATE_REQ_LINE - 1U);
    req->lines[0][OC_UPDATE_REQ_LINE - 1U] = '\0';
    strncpy(req->status, oc_text(MSG_UPDATE_STEP_PREPARE), sizeof(req->status) - 1U);
    gauge = NULL;
    req->has_gauge = 0;
    if (FuelGaugeBase != NULL) {
        gauge = FuelGaugeObject,
            GA_ID, OC_UPDATE_REQ_GID_GAUGE,
            FUELGAUGE_Min, 0,
            FUELGAUGE_Max, 100,
            FUELGAUGE_Level, 0,
            FUELGAUGE_Percent, TRUE,
            FUELGAUGE_Ticks, 0,
        FuelGaugeEnd;
        req->has_gauge = gauge != NULL;
        req->gadgets[OC_UPDATE_REQ_GID_GAUGE] = (struct Gadget *)gauge;
    }
    req->window_object = window_frame(screen, custom_screen, MSG_UPDATE_PROGRESS_TITLE, VGroupObject,
        LAYOUT_SpaceOuter, TRUE,
        LAYOUT_DeferLayout, FALSE,
        LAYOUT_AddChild, text_line(req->lines[0]), CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, req->gadgets[OC_UPDATE_REQ_GID_STATUS] = (struct Gadget *)ButtonObject,
            GA_ID, OC_UPDATE_REQ_GID_STATUS,
            GA_ReadOnly, TRUE,
            GA_Text, req->status,
            BUTTON_Justification, BCJ_LEFT,
        ButtonEnd, CHILD_WeightedHeight, 0, CHILD_MinWidth, 300,
        gauge != NULL ? LAYOUT_AddChild : TAG_IGNORE, gauge,
        CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, button(req, OC_UPDATE_REQ_GID_CANCEL, MSG_UPDATE_BUTTON_CANCEL), CHILD_WeightedHeight, 0,
    EndGroup);
    return open_window(req, OC_UPDATE_REQ_PROGRESS);
}

void oc_update_req_set_progress(oc_update_req *req, const char *status, unsigned long done, unsigned long total)
{
    if (req == NULL || req->kind != OC_UPDATE_REQ_PROGRESS || req->window == NULL) return;
    if (status != NULL && strcmp(status, req->status) != 0) {
        strncpy(req->status, status, sizeof(req->status) - 1U);
        req->status[sizeof(req->status) - 1U] = '\0';
        SetGadgetAttrs(req->gadgets[OC_UPDATE_REQ_GID_STATUS], req->window, NULL, GA_Text, (ULONG)req->status, TAG_END);
    }
    if (req->has_gauge && total > 0UL) {
        unsigned long percent;
        percent = done >= total ? 100UL : (done / 1024UL) * 100UL / ((total + 1023UL) / 1024UL);
        SetGadgetAttrs(req->gadgets[OC_UPDATE_REQ_GID_GAUGE], req->window, NULL, FUELGAUGE_Level, percent, TAG_END);
    }
}

static unsigned int check_index(oc_update_schedule schedule)
{
    unsigned int i;
    for (i = 0U; i < 4U; i++) if (check_order[i] == schedule) return i;
    return 1U;
}

static void ignored_line(oc_update_req *req, const oc_update_prefs *prefs)
{
    char version[64];
    if (prefs != NULL && prefs->ignore_set) {
        version_text(version, sizeof(version), &prefs->ignore);
        (void)oc_text_format(req->lines[0], OC_UPDATE_REQ_LINE, MSG_UPDATE_IGNORED, version, NULL);
    } else {
        strncpy(req->lines[0], oc_text(MSG_UPDATE_IGNORED_NONE), OC_UPDATE_REQ_LINE - 1U);
    }
}

int oc_update_req_open_options(oc_update_req *req, struct Screen *screen, int custom_screen,
    const oc_update_prefs *prefs)
{
    if (req == NULL || screen == NULL || prefs == NULL || req->window_object != NULL) return 0;
    if (ChooserBase == NULL || StringBase == NULL) return 0;
    NewList(&req->checks);
    NewList(&req->sources);
    req->lists_ready = 1;
    if (!make_list(&req->checks, check_texts, 4U) || !make_list(&req->sources, source_texts, 3U)) {
        free_lists(req);
        return 0;
    }
    strcpy(req->url, prefs->url);
    strcpy(req->drawer, prefs->drawer);
    ignored_line(req, prefs);
    req->window_object = window_frame(screen, custom_screen, MSG_UPDATE_OPTIONS_TITLE, VGroupObject,
        LAYOUT_SpaceOuter, TRUE,
        LAYOUT_DeferLayout, FALSE,
        LAYOUT_AddChild, req->gadgets[OC_UPDATE_REQ_GID_CHECK] = (struct Gadget *)ChooserObject,
            GA_ID, OC_UPDATE_REQ_GID_CHECK,
            GA_RelVerify, TRUE,
            CHOOSER_PopUp, TRUE,
            CHOOSER_Labels, &req->checks,
            CHOOSER_Selected, (ULONG)check_index(prefs->schedule),
        ChooserEnd,
        CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_UPDATE_LABEL_CHECK), LabelEnd,
        CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, req->gadgets[OC_UPDATE_REQ_GID_SOURCE] = (struct Gadget *)ChooserObject,
            GA_ID, OC_UPDATE_REQ_GID_SOURCE,
            GA_RelVerify, TRUE,
            CHOOSER_PopUp, TRUE,
            CHOOSER_Labels, &req->sources,
            CHOOSER_Selected, (ULONG)((unsigned int)prefs->source < 3U ? prefs->source : 0),
        ChooserEnd,
        CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_UPDATE_LABEL_SOURCE), LabelEnd,
        CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, req->gadgets[OC_UPDATE_REQ_GID_URL] = (struct Gadget *)StringObject,
            GA_ID, OC_UPDATE_REQ_GID_URL,
            GA_RelVerify, TRUE,
            GA_TabCycle, TRUE,
            STRINGA_MaxChars, OC_UPDATE_URL_MAX - 1U,
            STRINGA_TextVal, req->url,
        StringEnd,
        CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_UPDATE_LABEL_URL), LabelEnd,
        CHILD_WeightedHeight, 0, CHILD_MinWidth, 320,
        LAYOUT_AddChild, req->gadgets[OC_UPDATE_REQ_GID_DRAWER] = (struct Gadget *)StringObject,
            GA_ID, OC_UPDATE_REQ_GID_DRAWER,
            GA_RelVerify, TRUE,
            GA_TabCycle, TRUE,
            STRINGA_MaxChars, OC_UPDATE_DRAWER_MAX - 1U,
            STRINGA_TextVal, req->drawer,
        StringEnd,
        CHILD_Label, LabelObject, LABEL_Text, oc_text(MSG_UPDATE_LABEL_DRAWER), LabelEnd,
        CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, HGroupObject,
            LAYOUT_AddChild, req->gadgets[OC_UPDATE_REQ_GID_IGNORED] = (struct Gadget *)ButtonObject,
                GA_ID, OC_UPDATE_REQ_GID_IGNORED,
                GA_ReadOnly, TRUE,
                GA_Text, req->lines[0],
                BUTTON_Justification, BCJ_LEFT,
            ButtonEnd,
            LAYOUT_AddChild, button(req, OC_UPDATE_REQ_GID_RESET, MSG_UPDATE_BUTTON_RESET),
            CHILD_WeightedWidth, 0,
        EndGroup, CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, HGroupObject,
            LAYOUT_EvenSize, TRUE,
            LAYOUT_AddChild, button(req, OC_UPDATE_REQ_GID_CHECK_NOW, MSG_UPDATE_BUTTON_CHECK_NOW),
            LAYOUT_AddChild, button(req, OC_UPDATE_REQ_GID_SAVE, MSG_UPDATE_BUTTON_SAVE),
            LAYOUT_AddChild, button(req, OC_UPDATE_REQ_GID_CANCEL, MSG_UPDATE_BUTTON_CANCEL),
        EndGroup, CHILD_WeightedHeight, 0,
    EndGroup);
    if (req->window_object == NULL) {
        free_lists(req);
        return 0;
    }
    return open_window(req, OC_UPDATE_REQ_OPTIONS);
}

void oc_update_req_read_options(oc_update_req *req, oc_update_prefs *prefs)
{
    ULONG value;
    STRPTR text;
    if (req == NULL || prefs == NULL || req->kind != OC_UPDATE_REQ_OPTIONS) return;
    value = 1UL;
    GetAttr(CHOOSER_Selected, (Object *)req->gadgets[OC_UPDATE_REQ_GID_CHECK], &value);
    prefs->schedule = value < 4UL ? check_order[value] : OC_UPDATE_SCHEDULE_DAILY;
    value = 0UL;
    GetAttr(CHOOSER_Selected, (Object *)req->gadgets[OC_UPDATE_REQ_GID_SOURCE], &value);
    prefs->source = value < 3UL ? (oc_update_source_kind)value : OC_UPDATE_SOURCE_GITHUB;
    text = NULL;
    GetAttr(STRINGA_TextVal, (Object *)req->gadgets[OC_UPDATE_REQ_GID_URL], (ULONG *)&text);
    if (text != NULL && strlen((const char *)text) < sizeof(prefs->url)) strcpy(prefs->url, (const char *)text);
    text = NULL;
    GetAttr(STRINGA_TextVal, (Object *)req->gadgets[OC_UPDATE_REQ_GID_DRAWER], (ULONG *)&text);
    if (text != NULL && strlen((const char *)text) < sizeof(prefs->drawer)) strcpy(prefs->drawer, (const char *)text);
}

void oc_update_req_options_reset_shown(oc_update_req *req)
{
    if (req == NULL || req->kind != OC_UPDATE_REQ_OPTIONS || req->window == NULL) return;
    ignored_line(req, NULL);
    SetGadgetAttrs(req->gadgets[OC_UPDATE_REQ_GID_IGNORED], req->window, NULL, GA_Text, (ULONG)req->lines[0], TAG_END);
}

int oc_update_req_open_info(oc_update_req *req, struct Screen *screen, int custom_screen, const char *first,
    const char *second)
{
    if (req == NULL || screen == NULL || first == NULL || req->window_object != NULL) return 0;
    strncpy(req->lines[0], first, OC_UPDATE_REQ_LINE - 1U);
    strncpy(req->lines[1], second != NULL ? second : "", OC_UPDATE_REQ_LINE - 1U);
    req->window_object = window_frame(screen, custom_screen, MSG_UPDATE_TITLE, VGroupObject,
        LAYOUT_SpaceOuter, TRUE,
        LAYOUT_DeferLayout, FALSE,
        LAYOUT_AddChild, plain_line(req->lines[0], BCJ_LEFT), CHILD_WeightedHeight, 0,
        second != NULL && second[0] != '\0' ? LAYOUT_AddChild : TAG_IGNORE, plain_line(req->lines[1], BCJ_LEFT),
        CHILD_WeightedHeight, 0,
        LAYOUT_AddChild, button(req, OC_UPDATE_REQ_GID_OK, MSG_UPDATE_BUTTON_OK), CHILD_WeightedHeight, 0,
    EndGroup);
    return open_window(req, OC_UPDATE_REQ_INFO);
}

ULONG oc_update_req_sigmask(const oc_update_req *req)
{
    ULONG mask;
    if (req == NULL || req->window_object == NULL) return 0UL;
    mask = 0UL;
    GetAttr(WINDOW_SigMask, req->window_object, &mask);
    return mask;
}

oc_update_req_action oc_update_req_handle(oc_update_req *req)
{
    ULONG result;
    UWORD code;
    oc_update_req_action action;
    if (req == NULL || req->window_object == NULL) return OC_UPDATE_REQ_ACTION_NONE;
    action = OC_UPDATE_REQ_ACTION_NONE;
    while ((result = RA_HandleInput(req->window_object, &code)) != WMHI_LASTMSG) {
        if (action != OC_UPDATE_REQ_ACTION_NONE) continue;
        switch (result & WMHI_CLASSMASK) {
        case WMHI_CLOSEWINDOW:
            action = req->kind == OC_UPDATE_REQ_OFFER ? OC_UPDATE_REQ_ACTION_LATER :
                req->kind == OC_UPDATE_REQ_INFO ? OC_UPDATE_REQ_ACTION_OK : OC_UPDATE_REQ_ACTION_CANCEL;
            break;
        case WMHI_GADGETUP:
            switch (result & WMHI_GADGETMASK) {
            case OC_UPDATE_REQ_GID_UPDATE: action = OC_UPDATE_REQ_ACTION_UPDATE; break;
            case OC_UPDATE_REQ_GID_LATER: action = OC_UPDATE_REQ_ACTION_LATER; break;
            case OC_UPDATE_REQ_GID_IGNORE: action = OC_UPDATE_REQ_ACTION_IGNORE; break;
            case OC_UPDATE_REQ_GID_CANCEL: action = OC_UPDATE_REQ_ACTION_CANCEL; break;
            case OC_UPDATE_REQ_GID_OK: action = OC_UPDATE_REQ_ACTION_OK; break;
            case OC_UPDATE_REQ_GID_SAVE: action = OC_UPDATE_REQ_ACTION_SAVE; break;
            case OC_UPDATE_REQ_GID_CHECK_NOW: action = OC_UPDATE_REQ_ACTION_CHECK_NOW; break;
            case OC_UPDATE_REQ_GID_RESET: action = OC_UPDATE_REQ_ACTION_RESET; break;
            default: break;
            }
            break;
        default:
            break;
        }
    }
    return action;
}

static int geometry_line(const oc_update_req *req, unsigned int id, const char *name, char *text, size_t capacity)
{
    const struct Gadget *gadget;
    char number[12];
    long values[4];
    unsigned int i;
    gadget = req->gadgets[id];
    if (gadget == NULL || req->window == NULL) return 1;
    values[0] = (long)req->window->LeftEdge + (long)gadget->LeftEdge;
    values[1] = (long)req->window->TopEdge + (long)gadget->TopEdge;
    values[2] = (long)gadget->Width;
    values[3] = (long)gadget->Height;
    if (strlen(text) + strlen(name) + 4U * 12U + 2U > capacity) return 0;
    strcat(text, name);
    for (i = 0U; i < 4U; i++) {
        strcat(text, " ");
        strcat(text, oc_text_number(number, values[i] < 0L ? 0UL : (unsigned long)values[i]));
    }
    strcat(text, "\n");
    return 1;
}

int oc_update_req_geometry(const oc_update_req *req, char *text, size_t capacity)
{
    static const struct { unsigned int id; const char *name; } boxes[] = {
        { OC_UPDATE_REQ_GID_UPDATE, "updupdate" },
        { OC_UPDATE_REQ_GID_LATER, "updlater" },
        { OC_UPDATE_REQ_GID_IGNORE, "updignore" },
        { OC_UPDATE_REQ_GID_CANCEL, "updcancel" },
        { OC_UPDATE_REQ_GID_OK, "updok" },
        { OC_UPDATE_REQ_GID_CHECK, "updcheck" },
        { OC_UPDATE_REQ_GID_SOURCE, "updsource" },
        { OC_UPDATE_REQ_GID_URL, "updurl" },
        { OC_UPDATE_REQ_GID_DRAWER, "upddrawer" },
        { OC_UPDATE_REQ_GID_RESET, "updreset" },
        { OC_UPDATE_REQ_GID_SAVE, "updsave" },
        { OC_UPDATE_REQ_GID_CHECK_NOW, "updchecknow" },
        { OC_UPDATE_REQ_GID_NOTES, "updnotes" },
        { OC_UPDATE_REQ_GID_NOTES_SCROLL, "updnotesscroll" }
    };
    size_t i;
    if (req == NULL || text == NULL || capacity == 0U || req->window == NULL) return 0;
    text[0] = '\0';
    for (i = 0U; i < sizeof(boxes) / sizeof(boxes[0]); i++)
        if (!geometry_line(req, boxes[i].id, boxes[i].name, text, capacity)) return 0;
    return 1;
}

void oc_update_req_close(oc_update_req *req)
{
    if (req == NULL) return;
    if (req->window_object != NULL) DisposeObject(req->window_object);
    req->window_object = NULL;
    req->window = NULL;
    free_lists(req);
    memset(req->gadgets, 0, sizeof(req->gadgets));
    req->kind = OC_UPDATE_REQ_NONE;
    req->has_gauge = 0;
}
