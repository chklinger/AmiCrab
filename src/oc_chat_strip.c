#include <string.h>

#include "openclaw/oc_chat_strip.h"

unsigned int oc_chat_strip_height(unsigned int font_height)
{
    unsigned int height;
    if (font_height == 0U) font_height = 8U;
    /* Two text lines and a little: topaz/8 gives 22 pixels. */
    height = font_height * 2U + 6U;
    if (height < OC_CHAT_STRIP_HEIGHT_MIN) height = OC_CHAT_STRIP_HEIGHT_MIN;
    if (height > OC_CHAT_STRIP_HEIGHT_MAX) height = OC_CHAT_STRIP_HEIGHT_MAX;
    return height;
}

unsigned int oc_chat_strip_height_for(unsigned int font_height, unsigned long screen_height)
{
    unsigned int height;
    if (screen_height == 0UL || screen_height >= OC_CHAT_STRIP_SMALL_SCREEN)
        return oc_chat_strip_height(font_height);
    if (font_height == 0U) font_height = 8U;
    height = font_height + 8U;
    if (height < OC_CHAT_STRIP_SMALL_MIN) height = OC_CHAT_STRIP_SMALL_MIN;
    if (height > OC_CHAT_STRIP_HEIGHT_MAX) height = OC_CHAT_STRIP_HEIGHT_MAX;
    return height;
}

int oc_chat_strip_place(long left, long top, unsigned int width, unsigned int height,
    unsigned int count, oc_chat_strip_layout *layout)
{
    unsigned int slot_width;
    unsigned int slot_height;
    unsigned int gaps;
    unsigned int used;
    unsigned int i;
    if (layout == NULL) return 0;
    memset(layout, 0, sizeof(*layout));
    layout->text.left = left;
    layout->text.top = top;
    layout->text.width = width;
    layout->text.height = height;
    if (count == 0U) return 1;
    if (count > OC_CHAT_STRIP_SLOTS || height < 2U * OC_CHAT_STRIP_PAD + OC_CHAT_STRIP_SLOT_MIN ||
        width < 2U * OC_CHAT_STRIP_PAD)
        return 0;
    slot_height = height - 2U * OC_CHAT_STRIP_PAD;
    slot_width = slot_height * 4U / 3U;
    gaps = (count - 1U) * OC_CHAT_STRIP_GAP;
    if (width - 2U * OC_CHAT_STRIP_PAD < gaps + count * OC_CHAT_STRIP_SLOT_MIN) return 0;
    if (count * slot_width + gaps > width - 2U * OC_CHAT_STRIP_PAD)
        slot_width = (width - 2U * OC_CHAT_STRIP_PAD - gaps) / count;
    layout->count = count;
    for (i = 0U; i < count; i++) {
        layout->slots[i].left = left + (long)OC_CHAT_STRIP_PAD +
            (long)(i * (slot_width + OC_CHAT_STRIP_GAP));
        layout->slots[i].top = top + (long)OC_CHAT_STRIP_PAD;
        layout->slots[i].width = slot_width;
        layout->slots[i].height = slot_height;
    }
    used = OC_CHAT_STRIP_PAD + count * slot_width + gaps + OC_CHAT_STRIP_GAP;
    layout->text.left = left + (long)used;
    layout->text.width = used < width ? width - used : 0U;
    return 1;
}

int oc_chat_strip_hit(const oc_chat_strip_layout *layout, long x, long y)
{
    unsigned int i;
    if (layout == NULL) return -1;
    for (i = 0U; i < layout->count; i++) {
        const oc_chat_strip_box *box;
        box = &layout->slots[i];
        if (x >= box->left && x < box->left + (long)box->width &&
            y >= box->top && y < box->top + (long)box->height)
            return (int)i;
    }
    return -1;
}

int oc_chat_strip_fit(unsigned long picture_width, unsigned long picture_height,
    unsigned int box_width, unsigned int box_height, unsigned int *width, unsigned int *height)
{
    unsigned long w;
    unsigned long h;
    if (width == NULL || height == NULL) return 0;
    *width = 0U;
    *height = 0U;
    if (picture_width == 0UL || picture_height == 0UL || box_width == 0U || box_height == 0U)
        return 0;
    /* Pictures come from a 160 x 120 preview: no product overflows. */
    if (picture_width > 0xFFFFUL || picture_height > 0xFFFFUL) return 0;
    w = box_width;
    h = picture_height * w / picture_width;
    if (h > box_height) {
        h = box_height;
        w = picture_width * h / picture_height;
    }
    if (w == 0UL) w = 1UL;
    if (h == 0UL) h = 1UL;
    *width = (unsigned int)w;
    *height = (unsigned int)h;
    return 1;
}

int oc_chat_strip_scale(const unsigned char *rgb, unsigned int source_width,
    unsigned int source_height, unsigned char *output, unsigned int width, unsigned int height)
{
    unsigned int x;
    unsigned int y;
    if (rgb == NULL || output == NULL || source_width == 0U || source_height == 0U ||
        width == 0U || height == 0U || source_width > 0xFFFFU || source_height > 0xFFFFU ||
        width > 0xFFFFU || height > 0xFFFFU)
        return 0;
    for (y = 0U; y < height; y++) {
        unsigned long y0;
        unsigned long y1;
        y0 = (unsigned long)y * source_height / height;
        y1 = ((unsigned long)y + 1UL) * source_height / height;
        if (y1 <= y0) y1 = y0 + 1UL;
        for (x = 0U; x < width; x++) {
            unsigned long x0;
            unsigned long x1;
            unsigned long sum[3];
            unsigned long count;
            unsigned long sy;
            unsigned char *out;
            x0 = (unsigned long)x * source_width / width;
            x1 = ((unsigned long)x + 1UL) * source_width / width;
            if (x1 <= x0) x1 = x0 + 1UL;
            sum[0] = sum[1] = sum[2] = 0UL;
            count = 0UL;
            for (sy = y0; sy < y1; sy++) {
                unsigned long sx;
                const unsigned char *row;
                row = rgb + sy * (unsigned long)source_width * 3UL;
                for (sx = x0; sx < x1; sx++) {
                    sum[0] += row[sx * 3UL];
                    sum[1] += row[sx * 3UL + 1UL];
                    sum[2] += row[sx * 3UL + 2UL];
                    count++;
                }
            }
            out = output + ((unsigned long)y * width + x) * 3UL;
            out[0] = (unsigned char)((sum[0] + count / 2UL) / count);
            out[1] = (unsigned char)((sum[1] + count / 2UL) / count);
            out[2] = (unsigned char)((sum[2] + count / 2UL) / count);
        }
    }
    return 1;
}

int oc_chat_strip_page(unsigned int box_width, unsigned int box_height, oc_chat_strip_box *page,
    unsigned int *fold)
{
    unsigned int width;
    unsigned int height;
    if (page == NULL || fold == NULL) return 0;
    memset(page, 0, sizeof(*page));
    *fold = 0U;
    if (box_width < 5U || box_height < 6U) return 0;
    /* One pixel of air above and below the page. */
    height = box_height > 8U ? box_height - 2U : box_height;
    width = height * 3U / 4U;
    if (width > box_width) {
        width = box_width;
        height = width * 4U / 3U;
        if (height > box_height) height = box_height;
    }
    if (width < 5U) width = 5U;
    page->left = (long)(box_width - width) / 2L;
    page->top = (long)(box_height - height) / 2L;
    page->width = width;
    page->height = height;
    *fold = width / 3U;
    if (*fold < 2U) *fold = 2U;
    return 1;
}

/* --- Selection ------------------------------------------------------------ */

void oc_chat_strip_state_init(oc_chat_strip_state *state)
{
    if (state != NULL) memset(state, 0, sizeof(*state));
}

static int position_of(const unsigned long *ids, unsigned int count, unsigned long id)
{
    unsigned int i;
    if (id == 0UL) return -1;
    for (i = 0U; i < count; i++)
        if (ids[i] == id) return (int)i;
    return -1;
}

int oc_chat_strip_update(oc_chat_strip_state *state, const unsigned long *ids,
    unsigned int count, int same_chat)
{
    unsigned long selected;
    int changed;
    int old;
    if (state == NULL) return 0;
    if (ids == NULL) count = 0U;
    if (count > OC_CHAT_STRIP_SLOTS) count = OC_CHAT_STRIP_SLOTS;
    selected = same_chat ? state->selected : 0UL;
    if (selected != 0UL && position_of(ids, count, selected) < 0) {
        /* The selected picture went: its successor takes the place. */
        old = position_of(state->ids, state->count, selected);
        if (count == 0U || old < 0) selected = 0UL;
        else selected = ids[(unsigned int)old < count ? (unsigned int)old : count - 1U];
    }
    changed = count != state->count || selected != state->selected ||
        (count != 0U && memcmp(ids, state->ids, count * sizeof(ids[0])) != 0);
    memset(state->ids, 0, sizeof(state->ids));
    if (count != 0U) memcpy(state->ids, ids, count * sizeof(ids[0]));
    state->count = count;
    state->selected = selected;
    return changed;
}

int oc_chat_strip_select(oc_chat_strip_state *state, int index)
{
    if (state == NULL || index < 0 || (unsigned int)index >= state->count) return 0;
    if (state->selected == state->ids[index]) return 0;
    state->selected = state->ids[index];
    return 1;
}

unsigned long oc_chat_strip_remove_target(const oc_chat_strip_state *state)
{
    if (state == NULL || state->count == 0U) return 0UL;
    if (position_of(state->ids, state->count, state->selected) >= 0) return state->selected;
    return state->ids[state->count - 1U];
}

unsigned int oc_chat_strip_selected_position(const oc_chat_strip_state *state)
{
    int at;
    if (state == NULL) return 0U;
    at = position_of(state->ids, state->count, state->selected);
    return at < 0 ? 0U : (unsigned int)at + 1U;
}
