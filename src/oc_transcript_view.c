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

/* --- byte anchors (0.9.40) ---------------------------------------------- */

static int layout_usable(const oc_transcript_layout *layout)
{
    return layout != NULL && layout->valid && layout->lines != NULL && layout->count != 0UL;
}

unsigned long oc_tv_line_of(const oc_transcript_layout *layout, size_t offset)
{
    unsigned long low;
    unsigned long high;
    unsigned long start;
    if (!layout_usable(layout)) return 0UL;
    /* The last line starting at or before offset. */
    low = 0UL;
    high = layout->count;
    while (high - low > 1UL) {
        unsigned long middle;
        middle = low + (high - low) / 2UL;
        if ((size_t)layout->lines[middle].start <= offset) low = middle;
        else high = middle;
    }
    /* Rows of a picture share one start: the first of them. */
    start = layout->lines[low].start;
    while (low > 0UL && layout->lines[low - 1UL].start == start) low--;
    return low;
}

size_t oc_tv_common_prefix(const char *old_text, const char *new_text)
{
    size_t i;
    if (old_text == NULL || new_text == NULL) return 0U;
    i = 0U;
    while (old_text[i] != '\0' && old_text[i] == new_text[i]) i++;
    return i;
}

size_t oc_tv_line_start(const char *text, size_t offset)
{
    while (offset > 0U && text[offset - 1U] != '\n') offset--;
    return offset;
}

void oc_tv_change_of(oc_tv_change *change, const char *old_text, const char *new_text)
{
    size_t old_length;
    size_t new_length;
    size_t prefix;
    size_t suffix;
    new_length = new_text != NULL ? strlen(new_text) : 0U;
    old_length = old_text != NULL ? strlen(old_text) : 0U;
    prefix = oc_tv_common_prefix(old_text, new_text);
    suffix = 0U;
    if (old_text != NULL && new_text != NULL) {
        while (suffix < old_length - prefix && suffix < new_length - prefix &&
                old_text[old_length - 1U - suffix] == new_text[new_length - 1U - suffix])
            suffix++;
    }
    change->old_length = old_length;
    change->new_length = new_length;
    change->prefix = prefix;
    change->suffix = suffix;
}

size_t oc_tv_relocate(const char *old_text, const char *new_text, size_t offset)
{
    oc_tv_change change;
    if (new_text == NULL || old_text == NULL) return 0U;
    oc_tv_change_of(&change, old_text, new_text);
    return oc_tv_relocate_with(&change, old_text, new_text, offset);
}

size_t oc_tv_relocate_with(const oc_tv_change *change, const char *old_text,
    const char *new_text, size_t offset)
{
    size_t old_length;
    size_t new_length;
    size_t prefix;
    size_t context;
    const char *wanted;
    if (new_text == NULL || old_text == NULL) return 0U;
    old_length = change->old_length;
    new_length = change->new_length;
    prefix = change->prefix;
    if (offset > old_length) offset = old_length;
    if (offset <= prefix) return offset;
    /* Everything from offset on unchanged: moved by what changed above. */
    if (old_length - offset <= change->suffix) return new_length - (old_length - offset);
    /* Else after the bytes before it, where they end nearest to it. */
    context = offset > OC_TV_CONTEXT ? OC_TV_CONTEXT : offset;
    wanted = old_text + offset - context;
    if (context >= 8U && new_length >= context) {
        const char *at;
        const char *last;
        size_t best;
        size_t best_distance;
        int found;
        found = 0;
        best = 0U;
        best_distance = 0U;
        at = new_text;
        last = new_text + (new_length - context);
        while (at <= last) {
            at = (const char *)memchr(at, (unsigned char)wanted[0], (size_t)(last - at) + 1U);
            if (at == NULL) break;
            if (memcmp(at, wanted, context) == 0) {
                size_t end;
                size_t distance;
                end = (size_t)(at - new_text) + context;
                distance = end > offset ? end - offset : offset - end;
                if (!found || distance < best_distance) {
                    found = 1;
                    best = end;
                    best_distance = distance;
                }
            }
            at++;
        }
        if (found) return best;
    }
    return oc_tv_line_start(new_text, prefix);
}

static int pin_line(const oc_tv_follow *follow, unsigned long *line)
{
    if (!follow->pin || !layout_usable(follow->layout)) return 0;
    *line = oc_tv_line_of(follow->layout, follow->pin_offset);
    return 1;
}

int oc_tv_follow_pin_line(const oc_tv_follow *follow, unsigned long *line)
{
    return pin_line(follow, line);
}

void oc_tv_follow_set_layout(oc_tv_follow *follow, const oc_transcript_layout *layout)
{
    follow->layout = layout;
}

void oc_tv_follow_bottom(oc_tv_follow *follow)
{
    follow->follow = 1;
    follow->anchor_tail = 0UL;
    follow->pin = 0;
    follow->read = 0;
    follow->news = 0;
    follow->reply = 0;
    follow->hold = 0;
    follow->top_known = 0;
    follow->top_by_line = 0;
    follow->news_pending = 0;
}

void oc_tv_follow_reply_done(oc_tv_follow *follow)
{
    follow->reply = 0;
}

/* The byte at line first of the current wrap (the top while following). */
static void note_top(oc_tv_follow *follow, unsigned long first)
{
    const oc_transcript_layout *layout;
    layout = follow->layout;
    if (!layout_usable(layout) || first >= layout->count) return;
    follow->top_offset = (size_t)layout->lines[first].start;
    follow->top_rows = first - oc_tv_line_of(layout, follow->top_offset);
    follow->top_known = 1;
    follow->top_by_line = 0;
}

/* The held top line in the current wrap; 0 without a hold. */
static int hold_line(const oc_tv_follow *follow, unsigned long *line)
{
    unsigned long base;
    if (!follow->hold || !follow->top_known || !layout_usable(follow->layout)) return 0;
    base = follow->top_by_line ? follow->top_line
        : oc_tv_line_of(follow->layout, follow->top_offset) + follow->top_rows;
    if (base >= follow->layout->count) base = follow->layout->count - 1UL;
    *line = base;
    return 1;
}

unsigned long oc_tv_follow_floor(const oc_tv_follow *follow, unsigned long first,
    unsigned long visible)
{
    if (!follow->follow || !follow->hold || !layout_usable(follow->layout)) return 0UL;
    return first + visible;
}

void oc_tv_follow_newest(oc_tv_follow *follow)
{
    oc_tv_follow_bottom(follow);
    follow->settled_checks = 0U;
}

void oc_tv_follow_text(oc_tv_follow *follow, const char *old_text, const char *new_text,
    oc_tv_text kind, unsigned long first, unsigned long total, unsigned long visible)
{
    oc_tv_change change;
    if (new_text == NULL) {
        follow->settled_checks = 0U;
        return;
    }
    oc_tv_change_of(&change, old_text, new_text);
    oc_tv_follow_text_with(follow, old_text, new_text, &change, kind, first, total, visible);
}

void oc_tv_follow_text_with(oc_tv_follow *follow, const char *old_text, const char *new_text,
    const oc_tv_change *change, oc_tv_text kind, unsigned long first, unsigned long total,
    unsigned long visible)
{
    const oc_transcript_layout *layout;
    size_t new_length;
    size_t old_length;
    size_t prefix;
    size_t suffix;
    follow->settled_checks = 0U;
    if (new_text == NULL) return;
    /* Measured once for every step below (#32). */
    new_length = change->new_length;
    old_length = change->old_length;
    /* The layout still holds old_text's wrap. */
    layout = layout_usable(follow->layout) ? follow->layout : NULL;
    if (follow->pin) {
        follow->pin_offset = oc_tv_relocate_with(change, old_text, new_text, follow->pin_offset);
        if (follow->pin_offset > new_length) follow->pin_offset = new_length;
    }
    if (follow->read) {
        follow->read_offset = oc_tv_relocate_with(change, old_text, new_text,
            follow->read_offset);
        if (follow->read_offset > new_length) follow->read_offset = new_length;
    }
    /* News of the previous text not yet looked at: with its own wrap. */
    if (follow->news_pending) oc_tv_follow_arrow(follow, first, total, visible);
    prefix = change->prefix;
    suffix = change->suffix;
    /* The line the following view shows at the top now (the layout still
     * holds old_text), carried into new_text: unchanged before the first
     * changed byte, moved with an unchanged end; rewritten or removed,
     * the same line number (the lines above it did not change). */
    follow->top_by_line = 0;
    if (follow->follow && layout != NULL && first < layout->count) {
        follow->top_offset = (size_t)layout->lines[first].start;
        follow->top_rows = first - oc_tv_line_of(layout, follow->top_offset);
        follow->top_known = 1;
    }
    if (follow->top_known && old_text != NULL && follow->top_offset > prefix) {
        if (follow->top_offset <= old_length && old_length - follow->top_offset <= suffix) {
            follow->top_offset = new_length - (old_length - follow->top_offset);
        } else if (layout != NULL) {
            follow->top_by_line = 1;
            follow->top_line = oc_tv_line_of(layout, follow->top_offset) + follow->top_rows;
            follow->top_offset = oc_tv_line_start(new_text,
                prefix < new_length ? prefix : new_length);
            follow->top_rows = 0UL;
        } else {
            follow->top_offset = oc_tv_relocate_with(change, old_text, new_text,
                follow->top_offset);
        }
    }
    if (follow->top_offset > new_length) follow->top_offset = new_length;
    if (kind == OC_TV_TEXT_ANCHOR || old_text == NULL) return;
    /* More output of the reply that is still open: never a new pin. */
    if (kind == OC_TV_TEXT_REPLY && follow->reply) kind = OC_TV_TEXT_MORE;
    if (prefix == new_length && prefix == old_length) return;
    /* Where the changed text ends: news when that is below the view the
     * window then shows (oc_tv_follow_arrow, with the new wrap). */
    if (new_length - suffix > prefix) {
        follow->news_pending = 1;
        follow->news_end = new_length - suffix;
    }
    if (kind == OC_TV_TEXT_REPLY) {
        follow->reply = 1;
        /* A following view does not move back while it arrives. */
        if (follow->follow) follow->hold = 1;
    }
    /* Changed bytes from the last row in view on: news below the view. */
    if (layout != NULL) {
        if (oc_tv_line_of(layout, prefix) + 1UL >= first + visible) follow->news = 1;
    } else if (first < oc_tv_last_top(total, visible)) {
        follow->news = 1;
    }
    if (kind == OC_TV_TEXT_REPLY && follow->follow &&
            (!follow->pin || first >= oc_tv_last_top(total, visible))) {
        size_t pin;
        pin = oc_tv_line_start(new_text, prefix);
        /* Never above the line the reader sees at the top now. */
        if (layout != NULL && first < layout->count) {
            size_t floor;
            floor = oc_tv_relocate_with(change, old_text, new_text,
                (size_t)layout->lines[first].start);
            if (floor > pin) pin = floor;
        }
        if (pin < new_length) {
            follow->pin = 1;
            follow->pin_offset = pin;
        }
    }
}

int oc_tv_follow_arrow(oc_tv_follow *follow, unsigned long first, unsigned long total,
    unsigned long visible)
{
    if (follow->news_pending) {
        follow->news_pending = 0;
        if (layout_usable(follow->layout) && follow->news_end > 0U &&
                oc_tv_line_of(follow->layout, follow->news_end - 1U) >= first + visible)
            follow->news = 1;
    }
    if (first >= oc_tv_last_top(total, visible)) follow->news = 0;
    return follow->news;
}

unsigned long oc_tv_wanted_first(const oc_tv_follow *follow, unsigned long total,
    unsigned long visible)
{
    unsigned long last_top;
    unsigned long line;
    unsigned long held;
    /* The text's own lines; total may include the window's empty rows
     * below a held view (oc_tv_follow_floor). */
    if (layout_usable(follow->layout)) total = follow->layout->count;
    last_top = oc_tv_last_top(total, visible);
    if (follow->follow) {
        unsigned long target;
        target = last_top;
        /* A pinned reply is followed until its first line is the top. */
        if (pin_line(follow, &line) && line < target) target = line;
        /* During a reply the view never goes back by itself. */
        if (hold_line(follow, &held) && held > target) target = held;
        return target;
    }
    if (follow->read && layout_usable(follow->layout)) {
        line = oc_tv_line_of(follow->layout, follow->read_offset) + follow->read_rows;
        return line < last_top ? line : last_top;
    }
    if (follow->anchor_tail == 0UL) return last_top;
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
        /* Explicit scrolling wins over any hold. */
        follow->hold = 0;
        if (follow->follow) {
            unsigned long line;
            /* Back at the newest line: following again. A pin still in
             * view stays; one scrolled past is done. */
            follow->read = 0;
            follow->news = 0;
            if (pin_line(follow, &line) && line < first) follow->pin = 0;
            /* During the reply the view holds again from here. */
            if (follow->reply) {
                follow->hold = 1;
                note_top(follow, first);
            }
        } else {
            /* A pin stays parked: back at the bottom with the reply's
             * first line still in view, the reply is held again. */
            follow->read = 0;
            if (layout_usable(follow->layout) && first < follow->layout->count) {
                follow->read = 1;
                follow->read_offset = (size_t)follow->layout->lines[first].start;
                follow->read_rows = first - oc_tv_line_of(follow->layout, follow->read_offset);
            }
        }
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
    if (follow->follow) note_top(follow, first);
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
    /* The window's new size is filled again (pin and reader as before);
     * a hold resumes from the view set then. */
    follow->top_known = 0;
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
    oc_tv_change change;
    if (selection->start >= selection->end) return 1;
    oc_tv_change_of(&change, old_text, new_text);
    return oc_tv_selection_keep_with(selection, &change);
}

/* Its bytes and all before them unchanged: within the common prefix (which
 * never reaches past either text's end). */
int oc_tv_selection_keep_with(oc_tv_selection *selection, const oc_tv_change *change)
{
    if (selection->start >= selection->end) return 1;
    if (change->prefix >= selection->end) return 1;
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
