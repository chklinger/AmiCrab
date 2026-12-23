#include "openclaw/oc_transcript_view.h"

#include <string.h>

#include "openclaw/oc_transcript_layout.h"

unsigned long oc_tv_last_top(unsigned long total, unsigned long visible)
{
    return total > visible ? total - visible : 0UL;
}

void oc_tv_metrics(unsigned long line_count, unsigned int font_height,
    unsigned int area_height, unsigned long *top, unsigned long *total,
    unsigned long *visible)
{
    unsigned long last_top;
    *total = line_count != 0UL ? line_count : 1UL;
    *visible = font_height != 0U ? (unsigned long)area_height / (unsigned long)font_height : 1UL;
    if (*visible == 0UL) *visible = 1UL;
    last_top = oc_tv_last_top(*total, *visible);
    if (*top > last_top) *top = last_top;
}

int oc_tv_wrap_limit(int width, int italic, int baseline)
{
    int limit;
    limit = width;
    if (italic) limit -= baseline / 2 + 1;
    return limit > 0 ? limit : 1;
}

void oc_tv_follow_init(oc_tv_follow *follow)
{
    memset(follow, 0, sizeof(*follow));
    follow->follow = 1;
}

unsigned long oc_tv_wanted_first(const oc_tv_follow *follow, unsigned long total,
    unsigned long visible)
{
    unsigned long last_top;
    last_top = oc_tv_last_top(total, visible);
    if (follow->follow || follow->anchor_tail == 0UL) return last_top;
    if (follow->anchor_tail >= total) return 0UL;
    return total - follow->anchor_tail < last_top ? total - follow->anchor_tail : last_top;
}

oc_tv_check oc_tv_follow_check(oc_tv_follow *follow, unsigned long first,
    unsigned long total, unsigned long visible, int user, unsigned long *want)
{
    int changed;
    changed = first != follow->set_first || total != follow->seen_total ||
        visible != follow->seen_visible;
    if (user && first != follow->set_first) {
        follow->set_first = first;
        follow->seen_total = total;
        follow->seen_visible = visible;
        follow->follow = first + visible >= total;
        follow->anchor_tail = total - first;
        return OC_TV_CHECK_USER;
    }
    if (!changed) return OC_TV_CHECK_SAME;
    *want = oc_tv_wanted_first(follow, total, visible);
    if (first != *want) {
        follow->seen_total = total;
        follow->seen_visible = visible;
        return OC_TV_CHECK_CORRECT;
    }
    follow->set_first = first;
    follow->seen_total = total;
    follow->seen_visible = visible;
    return OC_TV_CHECK_GADGET;
}

void oc_tv_follow_scrolled(oc_tv_follow *follow, unsigned long first)
{
    follow->set_first = first;
}

void oc_tv_follow_applied(oc_tv_follow *follow, unsigned long total,
    unsigned long visible)
{
    follow->seen_total = total;
    follow->seen_visible = visible;
}

void oc_tv_follow_settle(oc_tv_follow *follow, int changed, int window_check)
{
    if (changed) follow->settled_checks = 0U;
    else if (window_check && follow->settled_checks < 3U) follow->settled_checks++;
}

void oc_tv_follow_contents(oc_tv_follow *follow, int follow_newest)
{
    follow->settled_checks = 0U;
    if (follow_newest) follow->follow = 1;
}

void oc_tv_follow_user_scrolled(oc_tv_follow *follow)
{
    follow->user_input = 1;
}

void oc_tv_follow_dragged(oc_tv_follow *follow)
{
    follow->follow = 0;
    follow->user_input = 1;
}

void oc_tv_follow_relayout(oc_tv_follow *follow)
{
    follow->relayout = 1;
}

oc_tv_check oc_tv_follow_track(oc_tv_follow *follow, unsigned long first,
    unsigned long total, unsigned long visible, unsigned long *want)
{
    int user;
    user = follow->user_input;
    follow->user_input = 0;
    return oc_tv_follow_check(follow, first, total, visible, user, want);
}

const char *oc_tv_follow_correct_reason(const oc_tv_follow *follow)
{
    if (follow->relayout) return "resize";
    return follow->follow ? "settle" : "anchor";
}

void oc_tv_follow_tracked(oc_tv_follow *follow, int changed, int window_check)
{
    oc_tv_follow_settle(follow, changed, window_check);
    follow->relayout = 0;
}

int oc_tv_follow_wants_older(const oc_tv_follow *follow, unsigned long first,
    unsigned long total, unsigned long visible)
{
    /* The line count of new contents is valid only once the view settled. */
    if (follow->settled_checks < 2U) return 0;
    /* Only a reader who scrolled up to the top asks for more; a following
     * view at the top merely shows a transcript shorter than the window. */
    return first == 0UL && !(follow->follow && total > visible);
}

int oc_tv_select(oc_tv_selection *selection, size_t start, size_t end,
    size_t *old_start, size_t *old_end)
{
    *old_start = selection->start;
    *old_end = selection->end;
    if (start > end) {
        size_t swap;
        swap = start;
        start = end;
        end = swap;
    }
    if (*old_start == start && *old_end == end) return 0;
    selection->start = start;
    selection->end = end;
    return 1;
}

int oc_tv_word_byte(unsigned char byte)
{
    return (byte >= (unsigned char)'0' && byte <= (unsigned char)'9') ||
        (byte >= (unsigned char)'A' && byte <= (unsigned char)'Z') ||
        (byte >= (unsigned char)'a' && byte <= (unsigned char)'z') ||
        byte == (unsigned char)'_' || byte >= 0x80U;
}

int oc_tv_word_at(const char *text, size_t length, size_t offset,
    size_t *start, size_t *end)
{
    if (text == NULL) return 0;
    if (offset >= length) {
        if (length == 0U) return 0;
        offset = length - 1U;
    }
    if (text[offset] == '\n' || text[offset] == '\r') return 0;
    *start = offset;
    *end = offset + 1U;
    if (oc_tv_word_byte((unsigned char)text[offset])) {
        while (*start > 0U && oc_tv_word_byte((unsigned char)text[*start - 1U]))
            (*start)--;
        while (*end < length && oc_tv_word_byte((unsigned char)text[*end]))
            (*end)++;
    }
    return 1;
}

int oc_tv_select_track(oc_tv_selection *selection, size_t offset, int pressed,
    size_t *start, size_t *end)
{
    if (!selection->selecting) {
        if (!pressed) return 0;
        selection->selecting = 1;
        selection->anchor = offset;
    }
    *start = offset < selection->anchor ? offset : selection->anchor;
    *end = offset < selection->anchor ? selection->anchor : offset;
    if (!pressed) selection->selecting = 0;
    return 1;
}

int oc_tv_selection_keep(oc_tv_selection *selection, const char *old_text,
    const char *new_text)
{
    if (selection->start >= selection->end) return 1;
    if (old_text != NULL && strlen(new_text) >= selection->end &&
            memcmp(old_text, new_text, selection->end) == 0)
        return 1;
    selection->start = 0U;
    selection->end = 0U;
    selection->anchor = 0U;
    selection->selecting = 0;
    return 0;
}

int oc_tv_marked(const oc_tv_selection *selection, const char *text,
    size_t *start, size_t *length)
{
    if (text == NULL || selection->start >= selection->end ||
            selection->end > strlen(text))
        return 0;
    *start = selection->start;
    *length = selection->end - selection->start;
    return 1;
}

int oc_tv_click_near(int x0, int y0, int x1, int y1)
{
    int dx;
    int dy;
    dx = x1 > x0 ? x1 - x0 : x0 - x1;
    dy = y1 > y0 ? y1 - y0 : y0 - y1;
    return dx <= OC_TV_DOUBLE_CLICK_SLOP && dy <= OC_TV_DOUBLE_CLICK_SLOP;
}

int oc_tv_drag(int selecting, int *x, int y, unsigned int area_height,
    unsigned int font_height, unsigned long *top, unsigned long total,
    unsigned long visible, unsigned long *line)
{
    unsigned long last_top;
    int scrolled;
    scrolled = 0;
    last_top = oc_tv_last_top(total, visible);
    if (selecting && y < 0) {
        if (*top > 0UL) {
            (*top)--;
            scrolled = 1;
        }
        *line = *top;
        *x = 0;
    } else if (selecting && y >= (int)area_height) {
        if (*top < last_top) {
            (*top)++;
            scrolled = 1;
        }
        *line = *top + visible - 1UL;
        *x = 0x7FFF;
    } else {
        if (y < 0) y = 0;
        *line = *top + (unsigned long)y / (unsigned long)font_height;
    }
    return scrolled;
}

void oc_tv_plan(int drawn_valid, unsigned long drawn_top, unsigned long top,
    unsigned long visible, unsigned long dirty_from, oc_tv_paint_plan *plan)
{
    plan->full = 0;
    plan->scroll = 0L;
    plan->head_rows = 0UL;
    plan->from = visible;
    if (!drawn_valid) {
        plan->full = 1;
        return;
    }
    if (top != drawn_top) {
        unsigned long distance;
        distance = top > drawn_top ? top - drawn_top : drawn_top - top;
        if (distance >= visible) {
            plan->full = 1;
            return;
        }
        if (top > drawn_top) {
            plan->scroll = (long)distance;
            plan->from = visible - distance;
        } else {
            plan->scroll = -(long)distance;
            plan->head_rows = distance;
        }
    }
    if (dirty_from != OC_TL_NONE && dirty_from < top + visible) {
        unsigned long row;
        row = dirty_from > top ? dirty_from - top : 0UL;
        if (row < plan->from) plan->from = row;
    }
}
