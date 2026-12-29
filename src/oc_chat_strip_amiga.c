#include <string.h>

#include <exec/memory.h>
#include <gadgets/space.h>
#include <graphics/rastport.h>
#include <graphics/text.h>
#include <intuition/gadgetclass.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <clib/alib_protos.h>

#include "openclaw/oc_chat_strip.h"
#include "openclaw/oc_chat_thumb_amiga.h"

struct oc_chat_strip_amiga {
    struct Hook render_hook;
    oc_chat_thumb_amiga painter;
    oc_chat_strip_state state;
    /* The pictures' sizes in the frames (from the strip's height). */
    unsigned int fit_width[OC_CHAT_STRIP_SLOTS];
    unsigned int fit_height[OC_CHAT_STRIP_SLOTS];
    /* Slot i holds a file (its page is drawn); and the next update's. */
    unsigned char files[OC_CHAT_STRIP_SLOTS];
    unsigned char next_files[OC_CHAT_STRIP_SLOTS];
    unsigned int height;
    char text[OC_CHAT_STRIP_TEXT_CAPACITY];
    struct Screen *screen;
    struct Window *window;
    struct Gadget *gadget;
    /* As last drawn (window coordinates), for presses and proofs. */
    oc_chat_strip_layout layout;
    int layout_valid;
    /* The area the hook last drew into, and the one the fits are for. */
    unsigned int area_width;
    unsigned int area_height;
    unsigned int fitted_width;
    unsigned int fitted_height;
    ULONG pen_text;
    ULONG pen_background;
    ULONG pen_shadow;
    ULONG pen_fill;
    /* Proof counters. */
    unsigned long paints;
    unsigned long pictures_drawn;
};

static ULONG render_hook(struct Hook *hook, APTR object, struct gpRender *message);

oc_chat_strip_amiga *oc_chat_strip_amiga_new(void)
{
    oc_chat_strip_amiga *strip;
    strip = (oc_chat_strip_amiga *)AllocVec((ULONG)sizeof(*strip), MEMF_ANY | MEMF_CLEAR);
    if (strip == NULL) return NULL;
    oc_chat_thumb_amiga_init(&strip->painter);
    oc_chat_strip_state_init(&strip->state);
    strip->height = oc_chat_strip_height(8U);
    strip->pen_text = 1UL;
    strip->pen_background = 0UL;
    strip->pen_shadow = 1UL;
    strip->pen_fill = 3UL;
    strip->render_hook.h_Entry = (HOOKFUNC)HookEntry;
    strip->render_hook.h_SubEntry = (HOOKFUNC)render_hook;
    strip->render_hook.h_Data = strip;
    return strip;
}

void oc_chat_strip_amiga_free(oc_chat_strip_amiga *strip)
{
    if (strip == NULL) return;
    oc_chat_strip_amiga_release(strip);
    FreeVec(strip);
}

void oc_chat_strip_amiga_set_font(oc_chat_strip_amiga *strip, unsigned int font_height,
    unsigned long screen_height)
{
    if (strip != NULL) strip->height = oc_chat_strip_height_for(font_height, screen_height);
}

unsigned int oc_chat_strip_amiga_height(const oc_chat_strip_amiga *strip)
{
    return strip != NULL ? strip->height : oc_chat_strip_height(8U);
}

struct Hook *oc_chat_strip_amiga_hook(oc_chat_strip_amiga *strip)
{
    return strip != NULL ? &strip->render_hook : NULL;
}

void oc_chat_strip_amiga_set_window(oc_chat_strip_amiga *strip, struct Window *window,
    struct Gadget *gadget)
{
    if (strip == NULL) return;
    strip->window = window;
    strip->gadget = gadget;
    if (window == NULL) strip->layout_valid = 0;
}

/* The screen's pens, as every ReAction gadget draws with them. */
static void adopt_pens(oc_chat_strip_amiga *strip, struct Screen *screen)
{
    struct DrawInfo *draw_info;
    if (screen == NULL) return;
    draw_info = GetScreenDrawInfo(screen);
    if (draw_info == NULL) return;
    strip->pen_text = draw_info->dri_Pens[TEXTPEN];
    strip->pen_background = draw_info->dri_Pens[BACKGROUNDPEN];
    strip->pen_shadow = draw_info->dri_Pens[SHADOWPEN];
    strip->pen_fill = draw_info->dri_Pens[FILLPEN];
    FreeScreenDrawInfo(screen, draw_info);
}

void oc_chat_strip_amiga_refresh(oc_chat_strip_amiga *strip)
{
    if (strip == NULL || strip->window == NULL || strip->gadget == NULL) return;
    RefreshGList(strip->gadget, strip->window, NULL, 1L);
}

void oc_chat_strip_amiga_set_files(oc_chat_strip_amiga *strip, const unsigned char *files,
    unsigned int count)
{
    unsigned int i;
    if (strip == NULL) return;
    for (i = 0U; i < OC_CHAT_STRIP_SLOTS; i++)
        strip->next_files[i] = (unsigned char)(files != NULL && i < count && files[i] != 0U);
}

int oc_chat_strip_amiga_update(oc_chat_strip_amiga *strip, struct Screen *screen,
    const oc_chat_thumbs *thumbs, const char *session_key, const unsigned long *ids,
    unsigned int count, int same_chat, const char *text)
{
    unsigned long shown[OC_CHAT_STRIP_SLOTS];
    unsigned int widths[OC_CHAT_STRIP_SLOTS];
    unsigned int heights[OC_CHAT_STRIP_SLOTS];
    unsigned int i;
    int changed;
    if (strip == NULL) return 0;
    if (ids == NULL) count = 0U;
    if (count > OC_CHAT_STRIP_SLOTS) count = OC_CHAT_STRIP_SLOTS;
    if (screen != strip->screen) {
        strip->screen = screen;
        adopt_pens(strip, screen);
    }
    changed = oc_chat_strip_update(&strip->state, ids, count, same_chat);
    if (memcmp(strip->files, strip->next_files, sizeof(strip->files)) != 0) {
        memcpy(strip->files, strip->next_files, sizeof(strip->files));
        changed = 1;
    }
    memset(strip->next_files, 0, sizeof(strip->next_files));
    if (text == NULL) text = "";
    if (strcmp(strip->text, text) != 0) {
        size_t length;
        length = strlen(text);
        if (length >= sizeof(strip->text)) length = sizeof(strip->text) - 1U;
        memcpy(strip->text, text, length);
        strip->text[length] = '\0';
        changed = 1;
    }
    /* The frames' insides as the hook places them in the area it last
     * drew (before the first draw: the configured height). */
    {
        oc_chat_strip_layout placed;
        unsigned int area_width;
        unsigned int area_height;
        area_width = strip->area_width != 0U ? strip->area_width : 640U;
        area_height = strip->area_height != 0U ? strip->area_height : strip->height;
        if (!oc_chat_strip_place(0L, 0L, area_width, area_height, count, &placed)) placed.count = 0U;
        if (strip->fitted_width != area_width || strip->fitted_height != area_height) changed = 1;
        strip->fitted_width = area_width;
        strip->fitted_height = area_height;
        for (i = 0U; i < count; i++) {
            const oc_chat_thumb *thumb;
            unsigned int inner_width;
            unsigned int inner_height;
            inner_width = i < placed.count && placed.slots[i].width > 2U ? placed.slots[i].width - 2U : 0U;
            inner_height = i < placed.count && placed.slots[i].height > 2U ? placed.slots[i].height - 2U : 0U;
            shown[i] = ids[i];
            widths[i] = 0U;
            heights[i] = 0U;
            thumb = oc_chat_thumbs_find(thumbs, ids[i], session_key);
            if (thumb != NULL && inner_width != 0U && inner_height != 0U)
                (void)oc_chat_strip_fit(thumb->width, thumb->height, inner_width, inner_height,
                    &widths[i], &heights[i]);
            if (widths[i] != strip->fit_width[i] || heights[i] != strip->fit_height[i]) changed = 1;
            strip->fit_width[i] = widths[i];
            strip->fit_height[i] = heights[i];
        }
    }
    for (; i < OC_CHAT_STRIP_SLOTS; i++) {
        strip->fit_width[i] = 0U;
        strip->fit_height[i] = 0U;
    }
    oc_chat_thumb_amiga_prepare_scaled(&strip->painter, screen, thumbs, session_key, shown,
        widths, heights, count);
    if (changed) oc_chat_strip_amiga_refresh(strip);
    return changed;
}

int oc_chat_strip_amiga_hit(const oc_chat_strip_amiga *strip, long x, long y)
{
    if (strip == NULL || !strip->layout_valid) return -1;
    return oc_chat_strip_hit(&strip->layout, x, y);
}

int oc_chat_strip_amiga_press(oc_chat_strip_amiga *strip, long x, long y)
{
    int slot;
    slot = oc_chat_strip_amiga_hit(strip, x, y);
    if (slot < 0) return -1;
    if (oc_chat_strip_select(&strip->state, slot)) oc_chat_strip_amiga_refresh(strip);
    return slot;
}

unsigned long oc_chat_strip_amiga_selected(const oc_chat_strip_amiga *strip)
{
    if (strip == NULL || oc_chat_strip_selected_position(&strip->state) == 0U) return 0UL;
    return strip->state.selected;
}

unsigned int oc_chat_strip_amiga_selected_position(const oc_chat_strip_amiga *strip)
{
    return oc_chat_strip_selected_position(strip != NULL ? &strip->state : NULL);
}

unsigned long oc_chat_strip_amiga_remove_target(const oc_chat_strip_amiga *strip)
{
    return oc_chat_strip_remove_target(strip != NULL ? &strip->state : NULL);
}

unsigned int oc_chat_strip_amiga_count(const oc_chat_strip_amiga *strip)
{
    return strip != NULL ? strip->state.count : 0U;
}

unsigned int oc_chat_strip_amiga_slots(const oc_chat_strip_amiga *strip,
    oc_chat_strip_amiga_slot *slots, unsigned int capacity)
{
    unsigned int i;
    unsigned int count;
    if (strip == NULL || !strip->layout_valid || slots == NULL) return 0U;
    count = strip->layout.count < capacity ? strip->layout.count : capacity;
    for (i = 0U; i < count; i++) {
        slots[i].id = strip->state.ids[i];
        slots[i].left = strip->layout.slots[i].left;
        slots[i].top = strip->layout.slots[i].top;
        slots[i].width = strip->layout.slots[i].width;
        slots[i].height = strip->layout.slots[i].height;
        slots[i].picture_width = strip->fit_width[i];
        slots[i].picture_height = strip->fit_height[i];
        slots[i].file = strip->files[i] != 0U;
    }
    return count;
}

void oc_chat_strip_amiga_counters(const oc_chat_strip_amiga *strip, unsigned long *paints,
    unsigned long *pictures_drawn)
{
    if (paints != NULL) *paints = strip != NULL ? strip->paints : 0UL;
    if (pictures_drawn != NULL) *pictures_drawn = strip != NULL ? strip->pictures_drawn : 0UL;
}

void oc_chat_strip_amiga_release(oc_chat_strip_amiga *strip)
{
    if (strip == NULL) return;
    oc_chat_thumb_amiga_release(&strip->painter);
    strip->screen = NULL;
}

static void frame(struct RastPort *rp, long left, long top, long width, long height)
{
    if (width < 2L || height < 2L) return;
    Move(rp, (WORD)left, (WORD)top);
    Draw(rp, (WORD)(left + width - 1L), (WORD)top);
    Draw(rp, (WORD)(left + width - 1L), (WORD)(top + height - 1L));
    Draw(rp, (WORD)left, (WORD)(top + height - 1L));
    Draw(rp, (WORD)left, (WORD)top);
}

/* A file: a page with a folded corner and two lines of "text" on it. */
static void paint_page(oc_chat_strip_amiga *strip, struct RastPort *rp, long left, long top,
    unsigned int inner_width, unsigned int inner_height)
{
    oc_chat_strip_box page;
    unsigned int fold;
    long x0;
    long y0;
    long x1;
    long y1;
    if (!oc_chat_strip_page(inner_width, inner_height, &page, &fold)) return;
    x0 = left + page.left;
    y0 = top + page.top;
    x1 = x0 + (long)page.width - 1L;
    y1 = y0 + (long)page.height - 1L;
    SetAPen(rp, strip->pen_text);
    Move(rp, (WORD)x0, (WORD)y0);
    Draw(rp, (WORD)(x1 - (long)fold), (WORD)y0);
    Draw(rp, (WORD)x1, (WORD)(y0 + (long)fold));
    Draw(rp, (WORD)x1, (WORD)y1);
    Draw(rp, (WORD)x0, (WORD)y1);
    Draw(rp, (WORD)x0, (WORD)y0);
    /* The folded corner. */
    Move(rp, (WORD)(x1 - (long)fold), (WORD)y0);
    Draw(rp, (WORD)(x1 - (long)fold), (WORD)(y0 + (long)fold));
    Draw(rp, (WORD)x1, (WORD)(y0 + (long)fold));
    /* Lines of writing, where there is room for them. */
    if (page.height >= 10U && page.width >= 6U) {
        long y;
        for (y = y0 + (long)fold + 2L; y <= y1 - 2L; y += 2L) {
            Move(rp, (WORD)(x0 + 2L), (WORD)y);
            Draw(rp, (WORD)(x1 - 2L), (WORD)y);
        }
    }
}

static void paint_text(oc_chat_strip_amiga *strip, struct RastPort *rp, const oc_chat_strip_box *box)
{
    struct TextExtent extent;
    struct TextFont *font;
    ULONG fit;
    size_t length;
    long top;
    font = rp->Font;
    length = strlen(strip->text);
    if (font == NULL || length == 0U || box->width < 4U || box->height < font->tf_YSize) return;
    fit = TextFit(rp, (STRPTR)strip->text, (UWORD)length, &extent, NULL, 1,
        (UWORD)box->width, (UWORD)box->height);
    if (fit == 0UL) return;
    top = box->top + ((long)box->height - (long)font->tf_YSize) / 2L;
    SetAPen(rp, strip->pen_text);
    SetDrMd(rp, JAM1);
    Move(rp, (WORD)box->left, (WORD)(top + (long)font->tf_Baseline));
    Text(rp, (STRPTR)strip->text, (UWORD)fit);
}

static ULONG render_hook(struct Hook *hook, APTR object, struct gpRender *message)
{
    oc_chat_strip_amiga *strip;
    struct IBox *area;
    struct RastPort *rp;
    ULONG foreground;
    ULONG mode;
    unsigned int i;
    if (hook == NULL || object == NULL || message == NULL || message->gpr_RPort == NULL)
        return 0UL;
    strip = (oc_chat_strip_amiga *)hook->h_Data;
    area = NULL;
    GetAttr(SPACE_AreaBox, (Object *)object, (ULONG *)&area);
    rp = message->gpr_RPort;
    if (strip == NULL || area == NULL || area->Width <= 0 || area->Height <= 0) return 0UL;
    foreground = GetAPen(rp);
    mode = GetDrMd(rp);
    SetAPen(rp, strip->pen_background);
    SetDrMd(rp, JAM1);
    RectFill(rp, area->Left, area->Top, area->Left + area->Width - 1, area->Top + area->Height - 1);
    if (!oc_chat_strip_place(area->Left, area->Top, (unsigned int)area->Width,
            (unsigned int)area->Height, strip->state.count, &strip->layout))
        (void)oc_chat_strip_place(area->Left, area->Top, (unsigned int)area->Width,
            (unsigned int)area->Height, 0U, &strip->layout);
    strip->layout_valid = 1;
    /* A changed area is fitted anew by the next update (window's task). */
    strip->area_width = (unsigned int)area->Width;
    strip->area_height = (unsigned int)area->Height;
    for (i = 0U; i < strip->layout.count; i++) {
        const oc_chat_strip_box *box;
        unsigned int inner_width;
        unsigned int inner_height;
        unsigned int drawn;
        long left;
        long top;
        int selected;
        box = &strip->layout.slots[i];
        selected = strip->state.ids[i] == strip->state.selected && strip->state.selected != 0UL;
        SetAPen(rp, selected ? strip->pen_fill : strip->pen_shadow);
        frame(rp, box->left, box->top, (long)box->width, (long)box->height);
        if (selected) frame(rp, box->left + 1L, box->top + 1L, (long)box->width - 2L,
            (long)box->height - 2L);
        inner_width = box->width > 2U ? box->width - 2U : 0U;
        inner_height = box->height > 2U ? box->height - 2U : 0U;
        if (strip->files[i]) {
            paint_page(strip, rp, box->left + 1L, box->top + 1L, inner_width, inner_height);
            continue;
        }
        if (strip->fit_width[i] == 0U || strip->fit_height[i] == 0U ||
            strip->fit_width[i] > inner_width || strip->fit_height[i] > inner_height)
            continue;
        /* Centred in the frame; a narrowed slot cuts it at its right edge. */
        left = box->left + 1L + (strip->fit_width[i] < inner_width
            ? (long)(inner_width - strip->fit_width[i]) / 2L : 0L);
        top = box->top + 1L + (strip->fit_height[i] < inner_height
            ? (long)(inner_height - strip->fit_height[i]) / 2L : 0L);
        drawn = 0U;
        if (oc_chat_thumb_amiga_draw(&strip->painter, rp, strip->state.ids[i], left, top, 0U,
                strip->fit_height[i] < inner_height ? strip->fit_height[i] : inner_height,
                inner_width - (unsigned int)(left - box->left - 1L), &drawn))
            strip->pictures_drawn++;
        /* The selected frame stays visible over the picture's edge. */
        if (selected && drawn != 0U) {
            SetAPen(rp, strip->pen_fill);
            frame(rp, box->left + 1L, box->top + 1L, (long)box->width - 2L, (long)box->height - 2L);
        }
    }
    paint_text(strip, rp, &strip->layout.text);
    SetAPen(rp, foreground);
    SetDrMd(rp, mode);
    strip->paints++;
    return 0UL;
}
