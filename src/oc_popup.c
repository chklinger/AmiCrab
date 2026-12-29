#include "openclaw/oc_popup.h"

#include <stddef.h>

int oc_popup_place_at(oc_popup_place *place, int font_height, long title_width,
    const long *item_widths, unsigned int count, long screen_x, long screen_y,
    long screen_width, long screen_height)
{
    unsigned int i;
    if (count == 0U || count > OC_POPUP_ITEMS) return 0;
    place->line = font_height + OC_POPUP_LINE_PAD;
    place->width = title_width + OC_POPUP_TITLE_PAD;
    for (i = 0U; i < count; i++) {
        long item_width;
        item_width = item_widths[i] + OC_POPUP_ITEM_PAD;
        if (item_width > place->width) place->width = item_width;
    }
    if (place->width > screen_width) place->width = screen_width;
    place->height = (long)place->line * (long)(count + 1U) + 8L;
    place->left = screen_x - 4L;
    place->top = screen_y - (long)place->line / 2L;
    if (place->left + place->width > screen_width) place->left = screen_width - place->width;
    if (place->top + place->height > screen_height) place->top = screen_height - place->height;
    if (place->left < 0L) place->left = 0L;
    if (place->top < 0L) place->top = 0L;
    return 1;
}

int oc_popup_item_top(int line, unsigned int index)
{
    return 3 + line * (int)(index + 1U) + 2;
}

int oc_popup_item_at(long width, int x, int y, int line, unsigned int count)
{
    long index;
    if (line <= 0 || x < 2 || (long)x >= width - 2L || y < 3 + line + 2) return -1;
    index = ((long)y - (long)(3 + line + 2)) / (long)line;
    return index >= 0L && index < (long)count ? (int)index : -1;
}

void oc_popup_start(oc_popup_state *state)
{
    state->hover = -1;
    state->result = -1;
    state->done = 0;
    state->released = 0;
    state->ticks = 0UL;
    state->interrupted = 0;
}

void oc_popup_wake_split(oc_popup_wake *wake, unsigned long received,
    unsigned long popup_mask, unsigned long interrupt_mask)
{
    wake->input = (received & popup_mask) != 0UL;
    wake->repost = received & interrupt_mask & ~popup_mask;
    wake->interrupt = wake->repost != 0UL;
}

int oc_popup_input(oc_popup_state *state, oc_popup_event event, int item,
    int outside, unsigned int key)
{
    switch (event) {
    case OC_POPUP_MOVE:
        if (item == state->hover) return 0;
        state->hover = item;
        return 1;
    case OC_POPUP_SELECT_UP:
    case OC_POPUP_MENU_UP:
        if (item >= 0) {
            state->result = item;
            state->done = 1;
        } else if (event == OC_POPUP_MENU_UP && !state->released && !outside) {
            /* Pressed and released at once: stay open for a click. */
            state->released = 1;
        } else if (outside || state->released) {
            state->done = 1;
        }
        if (event == OC_POPUP_MENU_UP) state->released = 1;
        return 0;
    case OC_POPUP_SELECT_DOWN:
    case OC_POPUP_MENU_DOWN:
        if (outside) state->done = 1;
        return 0;
    case OC_POPUP_OTHER_BUTTON:
        return 0;
    case OC_POPUP_INACTIVE:
        state->done = 1;
        return 0;
    case OC_POPUP_KEY:
        if (key == OC_POPUP_KEY_ESCAPE) {
            state->done = 1;
        } else if ((key == OC_POPUP_KEY_RETURN || key == OC_POPUP_KEY_ENTER) &&
                state->hover >= 0) {
            state->result = state->hover;
            state->done = 1;
        }
        return 0;
    case OC_POPUP_TICK:
        if (++state->ticks > OC_POPUP_TIMEOUT_TICKS) state->done = 1;
        return 0;
    case OC_POPUP_DEADLINE:
        state->result = -1;
        state->done = 1;
        return 0;
    case OC_POPUP_INTERRUPT:
        state->result = -1;
        state->done = 1;
        state->interrupted = 1;
        return 0;
    }
    return 0;
}

int oc_popup_hit_begin(oc_popup_hit *hit, const oc_popup_rows *rows, int x, int y,
    int box_left, int box_top, int box_height, int drawn_right, long top, long visible)
{
    hit->rows = *rows;
    hit->top = top;
    hit->visible = visible;
    hit->ordinal = 0L;
    hit->ref_slot = -1L;
    hit->pitch = 0L;
    hit->ref_y = 0;
    hit->y = y;
    hit->found = -1;
    hit->failed = 0;
    if (x < box_left || x > drawn_right || y < box_top || y >= box_top + box_height ||
            top < 0L) {
        hit->failed = 1;
        return 0;
    }
    return 1;
}

int oc_popup_hit_node(oc_popup_hit *hit, int hidden, unsigned long data)
{
    long slot;
    unsigned long row;
    int row_y;
    if (hit->failed) return 0;
    if (hidden) return 1;
    slot = hit->ordinal - hit->top;
    hit->ordinal++;
    if (data == 0UL || data > hit->rows.count || slot < 0L ||
            (hit->visible > 0L && slot >= hit->visible))
        return 1;
    row = data - 1UL;
    if (hit->rows.drawn_top[row] != hit->top) return 1;
    row_y = (int)hit->rows.drawn_y[row];
    if (hit->ref_slot < 0L) {
        hit->ref_slot = slot;
        hit->ref_y = row_y;
    } else {
        long step;
        long delta;
        delta = (long)row_y - (long)hit->ref_y;
        step = delta / (slot - hit->ref_slot);
        if (step <= 0L || step * (slot - hit->ref_slot) != delta ||
                (hit->pitch != 0L && step != hit->pitch)) {
            hit->failed = 1;
            return 0;
        }
        hit->pitch = step;
    }
    if (hit->y >= row_y && hit->y < row_y + (int)hit->rows.drawn_h[row]) {
        if (hit->found >= 0) {
            hit->failed = 1;
            return 0;
        }
        hit->found = (int)row;
    }
    return 1;
}

int oc_popup_hit_row(const oc_popup_hit *hit)
{
    return hit->failed ? -1 : hit->found;
}
