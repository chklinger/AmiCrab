#include <stdio.h>
#include <string.h>

#include <dos/dos.h>
#include <dos/var.h>
#include <exec/memory.h>
#include <graphics/rastport.h>
#include <intuition/gadgetclass.h>
#include <intuition/intuition.h>
#include <intuition/intuitionbase.h>
#include <intuition/pointerclass.h>
#include <intuition/screens.h>
#include <gadgets/layout.h>
#include <gadgets/space.h>
#include <reaction/reaction.h>
#include <reaction/reaction_macros.h>
#include <utility/tagitem.h>

#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/layout.h>
#include <proto/space.h>
#include <clib/alib_protos.h>

#include "openclaw/oc_chat_split_amiga.h"
#include "openclaw/oc_chat_window_amiga.h"

/* The store's global variable (ENV:, and ENVARC: on every save). */
#define SPLIT_VAR "OpenClaw/AmiCrabLayout.prefs"
#define SPLIT_ENVARC_FILE "ENVARC:OpenClaw/AmiCrabLayout.prefs"
/* No upper bound for a weighted composer. */
#define SPLIT_COMPOSER_MAX 16383UL

/* --- Pointers -------------------------------------------------------------- */

/* The pre-V47 sprites: a double arrow, drawn in sprite colour 18. */
#define EW_WIDTH 15U
#define EW_HEIGHT 7U
static const char *const ew_shape[EW_HEIGHT] = {
    "...X.......X...",
    "..XX.......XX..",
    ".XXXXXXXXXXXXX.",
    "XXXXXXXXXXXXXXX",
    ".XXXXXXXXXXXXX.",
    "..XX.......XX..",
    "...X.......X..."
};

static int shape_bit(unsigned int bar, unsigned int row, unsigned int column)
{
    /* The north-south arrow is the east-west one turned by 90 degrees. */
    if (bar == OC_SPLIT_TREE)
        return row < EW_HEIGHT && column < EW_WIDTH && ew_shape[row][column] == 'X';
    return column < EW_HEIGHT && row < EW_WIDTH && ew_shape[column][row] == 'X';
}

static UWORD *make_sprite(oc_chat_split_amiga *split, unsigned int bar, unsigned int *height)
{
    unsigned int rows;
    unsigned int columns;
    unsigned int row;
    UWORD *data;
    rows = bar == OC_SPLIT_TREE ? EW_HEIGHT : EW_WIDTH;
    columns = bar == OC_SPLIT_TREE ? EW_WIDTH : EW_HEIGHT;
    *height = rows;
    if (split->sprites[bar] != NULL) return split->sprites[bar];
    /* Two control words, two words per row, two end words. */
    data = (UWORD *)AllocMem((ULONG)((2U + 2U * rows + 2U) * sizeof(UWORD)), MEMF_CHIP | MEMF_CLEAR);
    if (data == NULL) return NULL;
    for (row = 0U; row < rows; row++) {
        unsigned int column;
        UWORD plane;
        plane = 0U;
        for (column = 0U; column < columns; column++)
            if (shape_bit(bar, row, column)) plane |= (UWORD)(0x8000U >> column);
        /* Plane 1 only: colour 18 (the pointer's dark colour). */
        data[2U + 2U * row] = 0U;
        data[3U + 2U * row] = plane;
    }
    split->sprites[bar] = data;
    return data;
}

static int builtin_pointers(void)
{
    return IntuitionBase != NULL &&
        ((struct Library *)IntuitionBase)->lib_Version >= 47U;
}

static void show_pointer(oc_chat_split_amiga *split, struct Window *window, unsigned int bar)
{
    if (window == NULL) return;
    if (builtin_pointers()) {
        ULONG type;
        type = bar == OC_SPLIT_TREE ? POINTERTYPE_EASTWESTRESIZE
            : bar == OC_SPLIT_COMPOSER ? POINTERTYPE_NORTHSOUTHRESIZE : POINTERTYPE_NORMAL;
        SetWindowPointer(window, WA_PointerType, type, TAG_END);
        return;
    }
    if (bar == OC_SPLIT_NONE) {
        ClearPointer(window);
    } else {
        UWORD *sprite;
        unsigned int height;
        sprite = make_sprite(split, bar, &height);
        if (sprite == NULL) return;
        if (bar == OC_SPLIT_TREE)
            SetPointer(window, sprite, (LONG)height, 16L, -(LONG)(EW_WIDTH / 2U), -(LONG)(EW_HEIGHT / 2U));
        else
            SetPointer(window, sprite, (LONG)height, 16L, -(LONG)(EW_HEIGHT / 2U), -(LONG)(EW_WIDTH / 2U));
    }
}

/* --- Proof files ----------------------------------------------------------- */

static void log_text(oc_chat_split_amiga *split, const char *text)
{
    if (split->log_path[0] == '\0') return;
    if (split->log == (BPTR)0) {
        (void)DeleteFile((CONST_STRPTR)split->log_path);
        /* A shared lock: the proof reads the log while it grows. */
        split->log = Open((CONST_STRPTR)split->log_path, MODE_READWRITE);
        if (split->log == (BPTR)0) return;
        (void)Seek(split->log, 0L, OFFSET_END);
    }
    (void)Write(split->log, (APTR)text, (LONG)strlen(text));
    (void)Write(split->log, (APTR)"\n", 1L);
}

typedef struct split_box {
    int present;
    long left;
    long top;
    long width;
    long height;
} split_box;

static split_box box_of(Object *object)
{
    split_box box;
    const struct Gadget *gadget;
    memset(&box, 0, sizeof(box));
    gadget = (const struct Gadget *)object;
    if (gadget == NULL) return box;
    box.left = (long)gadget->LeftEdge;
    box.top = (long)gadget->TopEdge;
    box.width = (long)gadget->Width;
    box.height = (long)gadget->Height;
    box.present = box.width > 0L && box.height > 0L;
    return box;
}

static const char *bar_name(unsigned int bar)
{
    return bar == OC_SPLIT_TREE ? "tree" : bar == OC_SPLIT_COMPOSER ? "chat" : "none";
}

/* The panes' sizes, for the proof log. */
static void log_sizes(oc_chat_split_amiga *split, const char *what, const char *detail)
{
    char line[256];
    split_box sidebar;
    split_box conversation;
    split_box pane;
    split_box composer;
    if (split->log_path[0] == '\0') return;
    sidebar = box_of(split->sidebar);
    conversation = box_of(split->detail);
    pane = box_of(split->transcript_pane);
    composer = box_of(split->composer);
    sprintf(line, "SPLIT %s%s%s screen=%lux%lu tree=%u:%u chat=%u:%u sidebar=%ld detail=%ld pane=%ld composer=%ld",
        what, detail[0] != '\0' ? " " : "", detail, split->screen_width, split->screen_height,
        split->pos.tree.first, split->pos.tree.second, split->pos.composer.first,
        split->pos.composer.second, sidebar.width, conversation.width, pane.height,
        composer.height);
    log_text(split, line);
}

static void geo_line(BPTR file, const char *name, const struct Window *window, long left,
    long top, long width, long height)
{
    char line[96];
    if (width <= 0L || height <= 0L) return;
    sprintf(line, "%s %ld %ld %ld %ld\n", name, (long)window->LeftEdge + left,
        (long)window->TopEdge + top, width, height);
    (void)Write(file, (APTR)line, (LONG)strlen(line));
}

static void geo_box(BPTR file, const char *name, const struct Window *window, Object *object)
{
    split_box box;
    box = box_of(object);
    if (box.present) geo_line(file, name, window, box.left, box.top, box.width, box.height);
}

static void measure(const oc_chat_split_amiga *split, oc_split_frame *frame);

/* The bars' grab zones and the panes in screen coordinates. */
static void write_geometry(oc_chat_split_amiga *split, const struct Window *window)
{
    char temporary[OC_CHAT_SPLIT_PATH_CAPACITY + 8U];
    char line[96];
    oc_split_frame frame;
    BPTR file;
    int attempt;
    if (split->geo_path[0] == '\0' || window == NULL) return;
    strcpy(temporary, split->geo_path);
    strcat(temporary, ".tmp");
    file = Open((CONST_STRPTR)temporary, MODE_NEWFILE);
    if (file == (BPTR)0) return;
    measure(split, &frame);
    if (frame.bar[OC_SPLIT_TREE].present) {
        const oc_split_axis *axis;
        axis = &frame.bar[OC_SPLIT_TREE];
        geo_line(file, "treebar", window, axis->zone_start, axis->cross_start,
            axis->zone_end - axis->zone_start, axis->cross_end - axis->cross_start);
    }
    if (frame.bar[OC_SPLIT_COMPOSER].present) {
        const oc_split_axis *axis;
        axis = &frame.bar[OC_SPLIT_COMPOSER];
        geo_line(file, "chatbar", window, axis->cross_start, axis->zone_start,
            axis->cross_end - axis->cross_start, axis->zone_end - axis->zone_start);
    }
    geo_box(file, "treegrip", window, split->tree_bar);
    geo_box(file, "chatgrip", window, split->composer_bar);
    geo_box(file, "sidebar", window, split->sidebar);
    geo_box(file, "detail", window, split->detail);
    geo_box(file, "pane", window, split->transcript_pane);
    geo_box(file, "input", window, split->composer);
    geo_box(file, "status", window, split->status);
    sprintf(line, "split %lu %lu %lu %lu\n", oc_split_permille(&split->pos.tree),
        oc_split_permille(&split->pos.composer), split->commits, split->saves);
    (void)Write(file, (APTR)line, (LONG)strlen(line));
    sprintf(line, "window %ld %ld %ld %ld\n", (long)window->LeftEdge, (long)window->TopEdge,
        (long)window->Width, (long)window->Height);
    (void)Write(file, (APTR)line, (LONG)strlen(line));
    Close(file);
    /* The reader may hold the old file for a moment. */
    for (attempt = 0; attempt < 25; attempt++) {
        (void)DeleteFile((CONST_STRPTR)split->geo_path);
        if (Rename((CONST_STRPTR)temporary, (CONST_STRPTR)split->geo_path)) break;
        Delay(2UL);
    }
}

/* --- Store ------------------------------------------------------------------ */

static void load_store(oc_chat_split_amiga *split)
{
    char text[OC_SPLIT_STORE_TEXT_CAPACITY];
    LONG length;
    length = GetVar((CONST_STRPTR)SPLIT_VAR, (STRPTR)text, (LONG)sizeof(text),
        (LONG)(GVF_GLOBAL_ONLY | GVF_BINARY_VAR | GVF_DONT_NULL_TERM));
    if (length < 0L) {
        /* ENV: may not have been filled from ENVARC: (a fresh RAM disk). */
        BPTR file;
        file = Open((CONST_STRPTR)SPLIT_ENVARC_FILE, MODE_OLDFILE);
        length = -1L;
        if (file != (BPTR)0) {
            length = Read(file, (APTR)text, (LONG)sizeof(text));
            Close(file);
        }
    }
    if (length > (LONG)sizeof(text)) length = (LONG)sizeof(text);
    if (length <= 0L) {
        oc_split_store_init(&split->store);
        return;
    }
    (void)oc_split_store_parse(&split->store, text, (size_t)length);
}

static void make_drawer(const char *path)
{
    BPTR lock;
    lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (lock == (BPTR)0) lock = CreateDir((CONST_STRPTR)path);
    if (lock != (BPTR)0) UnLock(lock);
}

/* The window's splits for its resolution, merged into what is stored now
 * (another AmiCrab on another screen may have saved meanwhile). */
static int save_store(oc_chat_split_amiga *split)
{
    char text[OC_SPLIT_STORE_TEXT_CAPACITY];
    size_t length;
    load_store(split);
    (void)oc_split_store_put(&split->store, split->screen_width, split->screen_height, &split->pos);
    length = oc_split_store_format(&split->store, text, sizeof(text));
    if (length == 0U) return 0;
    make_drawer("ENV:OpenClaw");
    make_drawer("ENVARC:OpenClaw");
    return SetVar((CONST_STRPTR)SPLIT_VAR, (CONST_STRPTR)text, (LONG)length,
        (LONG)(GVF_GLOBAL_ONLY | GVF_BINARY_VAR | GVF_DONT_NULL_TERM | GVF_SAVE_VAR)) != FALSE;
}

/* --- The bars --------------------------------------------------------------- */

/* A short grip of five raised dots in the middle of the bar. */
static ULONG bar_render(struct Hook *hook, APTR object, struct gpRender *message)
{
    oc_chat_split_amiga *split;
    struct IBox *area;
    struct RastPort *rp;
    struct DrawInfo *info;
    ULONG shine;
    ULONG shadow;
    long middle_x;
    long middle_y;
    long right;
    long bottom;
    int vertical;
    int k;
    if (hook == NULL || object == NULL || message == NULL || message->gpr_RPort == NULL) return 0UL;
    split = (oc_chat_split_amiga *)hook->h_Data;
    area = NULL;
    GetAttr(SPACE_AreaBox, (Object *)object, (ULONG *)&area);
    if (split == NULL || area == NULL || area->Width <= 0 || area->Height <= 0) return 0UL;
    rp = message->gpr_RPort;
    right = (long)area->Left + (long)area->Width - 1L;
    bottom = (long)area->Top + (long)area->Height - 1L;
    /* The window's own background (pattern or pen), like the spacing. */
    EraseRect(rp, (LONG)area->Left, (LONG)area->Top, (LONG)right, (LONG)bottom);
    info = message->gpr_GInfo != NULL ? message->gpr_GInfo->gi_DrInfo : NULL;
    shine = info != NULL ? (ULONG)info->dri_Pens[SHINEPEN] : 2UL;
    shadow = info != NULL ? (ULONG)info->dri_Pens[SHADOWPEN] : 1UL;
    vertical = (Object *)object == split->tree_bar;
    middle_x = (long)area->Left + ((long)area->Width - 2L) / 2L;
    middle_y = (long)area->Top + ((long)area->Height - 2L) / 2L;
    SetDrMd(rp, JAM1);
    for (k = -2; k <= 2; k++) {
        long x;
        long y;
        x = vertical ? middle_x : middle_x + (long)k * 4L;
        y = vertical ? middle_y + (long)k * 4L : middle_y;
        if (x < (long)area->Left || y < (long)area->Top || x + 1L > right || y + 1L > bottom) continue;
        SetAPen(rp, shine);
        WritePixel(rp, (LONG)x, (LONG)y);
        SetAPen(rp, shadow);
        WritePixel(rp, (LONG)x + 1L, (LONG)y + 1L);
    }
    return 0UL;
}

oc_chat_split_amiga *oc_chat_split_amiga_new(const char *proof_base)
{
    oc_chat_split_amiga *split;
    split = (oc_chat_split_amiga *)AllocVec((ULONG)sizeof(*split), MEMF_ANY | MEMF_CLEAR);
    if (split == NULL) return NULL;
    oc_split_ctl_init(&split->ctl);
    split->bar_hook.h_Entry = (HOOKFUNC)HookEntry;
    split->bar_hook.h_SubEntry = (HOOKFUNC)bar_render;
    split->bar_hook.h_Data = split;
    if (proof_base != NULL && proof_base[0] != '\0' &&
            strlen(proof_base) + 12U < OC_CHAT_SPLIT_PATH_CAPACITY) {
        strcpy(split->log_path, proof_base);
        strcat(split->log_path, ".split");
        strcpy(split->geo_path, proof_base);
        strcat(split->geo_path, ".sgeo");
    }
    load_store(split);
    return split;
}

void oc_chat_split_amiga_prepare(oc_chat_split_amiga *split, const oc_split_metrics *metrics)
{
    oc_split_limits_for(metrics, &split->limits);
    split->screen_width = metrics->screen_width;
    split->screen_height = metrics->screen_height;
    split->composer_height = metrics->composer_height;
    oc_split_store_get(&split->store, split->screen_width, split->screen_height, &split->pos);
    oc_split_ctl_init(&split->ctl);
}

Object *oc_chat_split_amiga_bar(oc_chat_split_amiga *split, unsigned int bar)
{
    Object *object;
    object = SpaceObject,
        GA_ReadOnly, TRUE,
        SPACE_Transparent, TRUE,
        SPACE_RenderHook, &split->bar_hook,
    SpaceEnd;
    if (bar == OC_SPLIT_TREE) split->tree_bar = object;
    else split->composer_bar = object;
    return object;
}

ULONG oc_chat_split_amiga_weight(const oc_chat_split_amiga *split, unsigned int pane)
{
    int tree;
    int composer;
    tree = oc_split_weights_set(&split->pos.tree);
    composer = oc_split_weights_set(&split->pos.composer);
    switch (pane) {
    case OC_CHAT_SPLIT_PANE_SIDEBAR:
        return tree ? (ULONG)split->pos.tree.first : OC_SPLIT_TREE_DEFAULT_WEIGHT;
    case OC_CHAT_SPLIT_PANE_DETAIL:
        return tree ? (ULONG)split->pos.tree.second : OC_SPLIT_DETAIL_DEFAULT_WEIGHT;
    case OC_CHAT_SPLIT_PANE_TRANSCRIPT:
        return composer ? (ULONG)split->pos.composer.first : 100UL;
    default:
        return composer ? (ULONG)split->pos.composer.second : 0UL;
    }
}

ULONG oc_chat_split_amiga_composer_min(const oc_chat_split_amiga *split)
{
    return oc_split_weights_set(&split->pos.composer) ? (ULONG)split->limits.composer_min_height
        : (ULONG)split->composer_height;
}

ULONG oc_chat_split_amiga_composer_max(const oc_chat_split_amiga *split)
{
    return oc_split_weights_set(&split->pos.composer) ? (ULONG)SPLIT_COMPOSER_MAX
        : (ULONG)split->composer_height;
}

void oc_chat_split_amiga_objects(oc_chat_split_amiga *split, const oc_chat_split_objects *objects)
{
    if (objects == NULL) {
        split->root = split->sidebar = split->detail = split->tree_bar = NULL;
        split->transcript_pane = split->composer_bar = split->composer = split->status = NULL;
        return;
    }
    split->root = objects->root;
    split->sidebar = objects->sidebar;
    split->detail = objects->detail;
    split->tree_bar = objects->tree_bar;
    split->transcript_pane = objects->transcript_pane;
    split->composer_bar = objects->composer_bar;
    split->composer = objects->composer;
    split->status = objects->status;
}

/* --- Measuring, the guide, applying ------------------------------------------ */

/* A group's least size as layout.gadget computes it (0 when unknown). */
static void group_min(Object *group, struct Window *window, long *width, long *height)
{
    struct LayoutLimits limits;
    *width = 0L;
    *height = 0L;
    if (group == NULL || window == NULL || window->WScreen == NULL || window->RPort == NULL) return;
    memset(&limits, 0, sizeof(limits));
    LayoutLimits((struct Gadget *)group, &limits, window->RPort->Font, window->WScreen);
    *width = (long)limits.MinWidth;
    *height = (long)limits.MinHeight;
}

static long max_long(long a, long b)
{
    return a > b ? a : b;
}

static void measure(const oc_chat_split_amiga *split, oc_split_frame *frame)
{
    split_box sidebar;
    split_box conversation;
    split_box tree_bar;
    split_box pane;
    split_box composer_bar;
    split_box composer;
    split_box status;
    memset(frame, 0, sizeof(*frame));
    sidebar = box_of(split->sidebar);
    conversation = box_of(split->detail);
    tree_bar = box_of(split->tree_bar);
    pane = box_of(split->transcript_pane);
    composer_bar = box_of(split->composer_bar);
    composer = box_of(split->composer);
    status = box_of(split->status);
    if (sidebar.present && conversation.present && tree_bar.present && pane.present) {
        oc_split_axis *axis;
        axis = &frame->bar[OC_SPLIT_TREE];
        axis->present = 1;
        axis->first_start = sidebar.left;
        axis->first_size = sidebar.width;
        axis->second_size = conversation.width;
        /* The bar and the layout spacing on both sides of it. */
        axis->zone_start = sidebar.left + sidebar.width;
        axis->zone_end = conversation.left;
        if (axis->zone_end <= axis->zone_start) {
            axis->zone_start = tree_bar.left;
            axis->zone_end = tree_bar.left + tree_bar.width;
        }
        axis->cross_start = tree_bar.top;
        axis->cross_end = tree_bar.top + tree_bar.height;
        /* What layout.gadget itself will not go below (the sidebar's and
         * the column's button rows may need more than the set minimums). */
        axis->min_first = max_long((long)split->limits.sidebar_min_width, split->min_sidebar);
        axis->min_second = max_long(conversation.width - pane.width +
            (long)split->limits.transcript_min_width, split->min_detail);
    }
    if (pane.present && composer_bar.present && composer.present && status.present) {
        oc_split_axis *axis;
        axis = &frame->bar[OC_SPLIT_COMPOSER];
        axis->present = 1;
        axis->first_start = pane.top;
        axis->first_size = pane.height;
        axis->second_size = composer.height;
        axis->zone_start = pane.top + pane.height;
        axis->zone_end = status.top;
        if (axis->zone_end <= axis->zone_start) {
            axis->zone_start = composer_bar.top;
            axis->zone_end = composer_bar.top + composer_bar.height;
        }
        axis->cross_start = composer_bar.left;
        axis->cross_end = composer_bar.left + composer_bar.width;
        axis->min_first = max_long((long)split->limits.drag_min_transcript_height, split->min_pane);
        axis->min_second = (long)split->limits.composer_min_height;
    }
}

/* The guide is its own inverse: COMPLEMENT twice at one place restores it. */
static void draw_guide(oc_chat_split_amiga *split, struct Window *window, const oc_split_frame *frame,
    unsigned int bar, long at)
{
    struct RastPort *rp;
    const oc_split_axis *axis;
    ULONG mode;
    long thickness;
    if (window == NULL || bar == OC_SPLIT_NONE || bar >= OC_SPLIT_BARS) return;
    axis = &frame->bar[bar];
    if (!axis->present || axis->cross_end <= axis->cross_start) return;
    rp = window->RPort;
    thickness = (long)split->limits.guide;
    mode = GetDrMd(rp);
    SetDrMd(rp, COMPLEMENT);
    if (bar == OC_SPLIT_TREE)
        RectFill(rp, (LONG)at, (LONG)axis->cross_start, (LONG)(at + thickness - 1L),
            (LONG)(axis->cross_end - 1L));
    else
        RectFill(rp, (LONG)axis->cross_start, (LONG)at, (LONG)(axis->cross_end - 1L),
            (LONG)(at + thickness - 1L));
    SetDrMd(rp, mode);
}

static void apply(oc_chat_split_amiga *split, struct Window *window, unsigned int bar)
{
    if (split->root == NULL || window == NULL) return;
    if (bar == OC_SPLIT_TREE && split->sidebar != NULL && split->detail != NULL) {
        SetGadgetAttrs((struct Gadget *)split->root, window, NULL,
            LAYOUT_ModifyChild, split->sidebar,
            CHILD_WeightedWidth, oc_chat_split_amiga_weight(split, OC_CHAT_SPLIT_PANE_SIDEBAR),
            LAYOUT_ModifyChild, split->detail,
            CHILD_WeightedWidth, oc_chat_split_amiga_weight(split, OC_CHAT_SPLIT_PANE_DETAIL),
            TAG_END);
    } else if (bar == OC_SPLIT_COMPOSER && split->detail != NULL &&
            split->transcript_pane != NULL && split->composer != NULL) {
        SetGadgetAttrs((struct Gadget *)split->detail, window, NULL,
            LAYOUT_ModifyChild, split->transcript_pane,
            CHILD_WeightedHeight, oc_chat_split_amiga_weight(split, OC_CHAT_SPLIT_PANE_TRANSCRIPT),
            LAYOUT_ModifyChild, split->composer,
            CHILD_MinHeight, oc_chat_split_amiga_composer_min(split),
            CHILD_MaxHeight, oc_chat_split_amiga_composer_max(split),
            CHILD_WeightedHeight, oc_chat_split_amiga_weight(split, OC_CHAT_SPLIT_PANE_COMPOSER),
            TAG_END);
    } else {
        return;
    }
    (void)RethinkLayout((struct Gadget *)split->root, window, NULL, TRUE);
}

static void trap(oc_chat_split_amiga *split, struct Window *window, int begin)
{
    if (window == NULL) return;
    if (begin) {
        if (split->rmb_trapped) return;
        split->rmb_saved = (window->Flags & WFLG_RMBTRAP) != 0UL;
        Forbid();
        window->Flags |= WFLG_RMBTRAP;
        Permit();
        split->rmb_trapped = 1;
    } else if (split->rmb_trapped) {
        Forbid();
        if (split->rmb_saved) window->Flags |= WFLG_RMBTRAP;
        else window->Flags &= ~WFLG_RMBTRAP;
        Permit();
        split->rmb_trapped = 0;
    }
}

/* Carries a plan out; OC_CHAT_SPLIT_* bits. */
static unsigned int carry_out(oc_chat_split_amiga *split, struct Window *window,
    const oc_split_frame *frame, const oc_split_plan *plan, int released)
{
    unsigned int result;
    char detail[96];
    result = plan->consumed ? OC_CHAT_SPLIT_CONSUMED : 0U;
    if (plan->erase) draw_guide(split, window, frame, plan->bar, plan->erase_at);
    if (plan->draw) draw_guide(split, window, frame, plan->bar, plan->draw_at);
    if (plan->trap_begin) {
        trap(split, window, 1);
        sprintf(detail, "bar=%s first=%ld total=%ld at=%ld", bar_name(plan->bar), split->ctl.first,
            split->ctl.total, plan->draw_at);
        log_sizes(split, "press", detail);
    } else if (plan->draw && split->log_path[0] != '\0') {
        sprintf(detail, "SPLIT guide bar=%s first=%ld at=%ld", bar_name(plan->bar), split->ctl.first,
            plan->draw_at);
        log_text(split, detail);
    }
    if (plan->trap_end) trap(split, window, 0);
    if (plan->pointer_change) {
        show_pointer(split, window, plan->pointer);
        if (split->log_path[0] != '\0') {
            sprintf(detail, "SPLIT pointer bar=%s type=%s", bar_name(plan->pointer),
                builtin_pointers() ? "builtin" : "sprite");
            log_text(split, detail);
        }
    }
    if (plan->commit) {
        long want;
        int saved;
        want = split->ctl.first;
        if (plan->bar == OC_SPLIT_TREE) split->pos.tree = plan->weights;
        else if (plan->bar == OC_SPLIT_COMPOSER) split->pos.composer = plan->weights;
        apply(split, window, plan->bar);
        split->commits++;
        saved = save_store(split);
        if (saved) split->saves++;
        if (plan->reset)
            sprintf(detail, "bar=%s saved=%d", bar_name(plan->bar), saved);
        else
            sprintf(detail, "bar=%s weights=%u:%u permille=%lu want=%ld saved=%d", bar_name(plan->bar),
                plan->weights.first, plan->weights.second, oc_split_permille(&plan->weights),
                want, saved);
        log_sizes(split, plan->reset ? "reset" : "commit", detail);
        write_geometry(split, window);
        result |= OC_CHAT_SPLIT_RELAYOUT;
    } else if (plan->trap_end && released) {
        sprintf(detail, "bar=%s", bar_name(plan->bar));
        log_sizes(split, "unchanged", detail);
    }
    return result;
}

/* A new window (opened, uniconified): the old one's state is gone. */
static void follow_window(oc_chat_split_amiga *split, struct Window *window)
{
    if (split->window == window) return;
    oc_split_ctl_init(&split->ctl);
    split->rmb_trapped = 0;
    split->window = window;
}

void oc_chat_split_amiga_opened(oc_chat_split_amiga *split, struct Window *window)
{
    char detail[64];
    if (split == NULL) return;
    follow_window(split, window);
    oc_split_ctl_init(&split->ctl);
    if (window == NULL) return;
    sprintf(detail, "pointers=%s", builtin_pointers() ? "builtin" : "sprite");
    log_sizes(split, "open", detail);
    write_geometry(split, window);
}

unsigned int oc_chat_split_amiga_input(oc_chat_split_amiga *split, struct Window *window,
    const struct IntuiMessage *message)
{
    oc_split_event event;
    oc_split_frame frame;
    oc_split_plan plan;
    if (split == NULL || window == NULL || message == NULL || split->root == NULL) return 0U;
    follow_window(split, window);
    memset(&event, 0, sizeof(event));
    event.x = (long)message->MouseX;
    event.y = (long)message->MouseY;
    switch (message->Class) {
    case IDCMP_MOUSEMOVE:
        event.kind = OC_SPLIT_EVENT_MOVE;
        break;
    case IDCMP_MOUSEBUTTONS:
        if (message->Code == SELECTDOWN) event.kind = OC_SPLIT_EVENT_PRESS;
        else if (message->Code == SELECTUP) event.kind = OC_SPLIT_EVENT_RELEASE;
        else if (message->Code == MENUDOWN && split->ctl.drag != OC_SPLIT_NONE)
            event.kind = OC_SPLIT_EVENT_CANCEL;
        else if (message->Code == MENUUP && split->ctl.drag != OC_SPLIT_NONE)
            return OC_CHAT_SPLIT_CONSUMED;
        else return 0U;
        break;
    case IDCMP_RAWKEY:
        /* Esc during a drag. */
        if (message->Code != 0x45U || split->ctl.drag == OC_SPLIT_NONE) return 0U;
        event.kind = OC_SPLIT_EVENT_CANCEL;
        break;
    default:
        return 0U;
    }
    /* During a drag the frame of the press: the guide is erased exactly
     * where it was drawn even if something was laid out meanwhile. */
    if (split->ctl.drag != OC_SPLIT_NONE) frame = split->drag_frame;
    else {
        if (event.kind == OC_SPLIT_EVENT_PRESS) {
            long unused;
            group_min(split->sidebar, window, &split->min_sidebar, &unused);
            group_min(split->detail, window, &split->min_detail, &unused);
            group_min(split->transcript_pane, window, &unused, &split->min_pane);
        }
        measure(split, &frame);
    }
    if (event.kind == OC_SPLIT_EVENT_PRESS && oc_split_hit(&frame, event.x, event.y) != OC_SPLIT_NONE) {
        event.double_click = DoubleClick(split->press_seconds, split->press_micros,
            message->Seconds, message->Micros) != FALSE;
        split->press_seconds = message->Seconds;
        split->press_micros = message->Micros;
    }
    oc_split_step(&split->ctl, &frame, &event, &plan);
    if (plan.trap_begin) split->drag_frame = frame;
    if (event.kind == OC_SPLIT_EVENT_CANCEL && plan.consumed) log_sizes(split, "cancel", "");
    return carry_out(split, window, &frame, &plan, event.kind == OC_SPLIT_EVENT_RELEASE);
}

void oc_chat_split_amiga_lost(oc_chat_split_amiga *split, struct Window *window)
{
    oc_split_event event;
    oc_split_frame frame;
    oc_split_plan plan;
    if (split == NULL) return;
    if (window != split->window) {
        /* Another window or none: nothing can be drawn on the old one. */
        oc_split_ctl_init(&split->ctl);
        split->rmb_trapped = 0;
        split->window = window;
        return;
    }
    memset(&event, 0, sizeof(event));
    event.kind = OC_SPLIT_EVENT_LOST;
    if (split->ctl.drag != OC_SPLIT_NONE) frame = split->drag_frame;
    else measure(split, &frame);
    oc_split_step(&split->ctl, &frame, &event, &plan);
    (void)carry_out(split, window, &frame, &plan, 0);
}

void oc_chat_split_amiga_resized(oc_chat_split_amiga *split, struct Window *window)
{
    if (split == NULL || window == NULL) return;
    oc_chat_split_amiga_lost(split, window);
    log_sizes(split, "resize", "");
    write_geometry(split, window);
}

void oc_chat_split_amiga_free(oc_chat_split_amiga *split)
{
    unsigned int bar;
    if (split == NULL) return;
    for (bar = 0U; bar < OC_SPLIT_BARS; bar++) {
        if (split->sprites[bar] != NULL) {
            unsigned int rows;
            rows = bar == OC_SPLIT_TREE ? EW_HEIGHT : EW_WIDTH;
            FreeMem(split->sprites[bar], (ULONG)((2U + 2U * rows + 2U) * sizeof(UWORD)));
            split->sprites[bar] = NULL;
        }
    }
    if (split->log != (BPTR)0) {
        Close(split->log);
        split->log = (BPTR)0;
    }
    FreeVec(split);
}
