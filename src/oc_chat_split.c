#include <string.h>

#include "openclaw/oc_chat_split.h"

#define STORE_HEADER "AMICRAB-LAYOUT 1"

/* --- Geometry -------------------------------------------------------------- */

static int inside(long value, long start, long end)
{
    return value >= start && value < end;
}

unsigned int oc_split_hit(const oc_split_frame *frame, long x, long y)
{
    const oc_split_axis *tree;
    const oc_split_axis *composer;
    if (frame == NULL) return OC_SPLIT_NONE;
    tree = &frame->bar[OC_SPLIT_TREE];
    composer = &frame->bar[OC_SPLIT_COMPOSER];
    if (tree->present && inside(x, tree->zone_start, tree->zone_end) &&
            inside(y, tree->cross_start, tree->cross_end))
        return OC_SPLIT_TREE;
    if (composer->present && inside(y, composer->zone_start, composer->zone_end) &&
            inside(x, composer->cross_start, composer->cross_end))
        return OC_SPLIT_COMPOSER;
    return OC_SPLIT_NONE;
}

int oc_split_weights_set(const oc_split_weights *w)
{
    return w != NULL && w->first != 0U && w->second != 0U;
}

static unsigned long weight_of(unsigned int weight)
{
    if (weight < 1U) return 1UL;
    if (weight > OC_SPLIT_WEIGHT_MAX) return (unsigned long)OC_SPLIT_WEIGHT_MAX;
    return (unsigned long)weight;
}

long oc_split_first_of(const oc_split_weights *w, long total)
{
    unsigned long first;
    unsigned long second;
    if (w == NULL || !oc_split_weights_set(w) || total <= 0L) return 0L;
    first = weight_of(w->first);
    second = weight_of(w->second);
    return (long)((unsigned long)total * first / (first + second));
}

/* How far w lands from first, and how far its ratio is from the guide's
 * (|a/t - (2 first + 1) / (2 total)|, scaled by 2 total * 1024). */
static void weights_score(unsigned long a, unsigned long t, long first, long total,
    unsigned long *miss, unsigned long *error)
{
    long got;
    unsigned long lhs;
    unsigned long rhs;
    got = (long)((unsigned long)total * a / t);
    *miss = (unsigned long)(got > first ? got - first : first - got);
    lhs = a * 2UL * (unsigned long)total;
    rhs = (2UL * (unsigned long)first + 1UL) * t;
    *error = ((lhs > rhs ? lhs - rhs : rhs - lhs) * 1024UL) / t;
}

void oc_split_weights_for(long first, long total, oc_split_weights *w)
{
    unsigned long best_miss;
    unsigned long best_error;
    unsigned long t;
    w->first = 1U;
    w->second = 1U;
    if (total <= 0L) return;
    if (first < 0L) first = 0L;
    if (first > total) first = total;
    best_miss = 0xffffffffUL;
    best_error = 0xffffffffUL;
    /*
     * For each sum t = a + b the first pane's size grows with a, so only
     * the a next to the guide's ratio can win: a few candidates per sum
     * instead of all 10000 pairs (a 68020 decides on release at once).
     * A room narrower than t gives several a the same size; the nearest
     * ratio among them is the middle candidate.
     */
    for (t = 2UL; t <= 2UL * OC_SPLIT_WEIGHT_MAX; t++) {
        unsigned long centre;
        unsigned long low;
        unsigned long high;
        unsigned long a;
        centre = ((2UL * (unsigned long)first + 1UL) * t + (unsigned long)total) /
            (2UL * (unsigned long)total);
        low = centre > 2UL ? centre - 2UL : 1UL;
        high = centre + 2UL;
        /* 1 <= a <= 100 and 1 <= t - a <= 100. */
        if (t > OC_SPLIT_WEIGHT_MAX && low < t - OC_SPLIT_WEIGHT_MAX) low = t - OC_SPLIT_WEIGHT_MAX;
        if (high > OC_SPLIT_WEIGHT_MAX) high = OC_SPLIT_WEIGHT_MAX;
        if (high > t - 1UL) high = t - 1UL;
        for (a = low; a <= high; a++) {
            unsigned long miss;
            unsigned long error;
            weights_score(a, t, first, total, &miss, &error);
            if (miss > best_miss || (miss == best_miss && error >= best_error)) continue;
            best_miss = miss;
            best_error = error;
            w->first = (unsigned int)a;
            w->second = (unsigned int)(t - a);
        }
    }
}

unsigned long oc_split_permille(const oc_split_weights *w)
{
    unsigned long first;
    unsigned long second;
    if (w == NULL || !oc_split_weights_set(w)) return 0UL;
    first = weight_of(w->first);
    second = weight_of(w->second);
    return (first * 1000UL + (first + second) / 2UL) / (first + second);
}

long oc_split_clamp(long wanted, long total, long min_first, long min_second)
{
    long high;
    if (total <= 0L) return 0L;
    if (min_first < 0L) min_first = 0L;
    if (min_second < 0L) min_second = 0L;
    high = total - min_second;
    if (high < min_first) high = min_first;
    if (high > total) high = total;
    if (wanted > high) wanted = high;
    if (wanted < min_first) wanted = min_first;
    if (wanted > total) wanted = total;
    return wanted;
}

/* --- Input ----------------------------------------------------------------- */

void oc_split_ctl_init(oc_split_ctl *ctl)
{
    memset(ctl, 0, sizeof(*ctl));
}

static void plan_clear(oc_split_plan *plan)
{
    memset(plan, 0, sizeof(*plan));
}

static long along(unsigned int bar, long x, long y)
{
    return bar == OC_SPLIT_TREE ? x : y;
}

/* The pointer for where the pointer is now. */
static void follow_pointer(oc_split_ctl *ctl, unsigned int bar, oc_split_plan *plan)
{
    ctl->hover = bar;
    if (ctl->pointer == bar) return;
    ctl->pointer = bar;
    plan->pointer_change = 1;
    plan->pointer = bar;
}

static void end_drag(oc_split_ctl *ctl, oc_split_plan *plan)
{
    plan->bar = ctl->drag;
    if (ctl->guide_shown) {
        plan->erase = 1;
        plan->erase_at = ctl->guide_at;
    }
    plan->trap_end = 1;
    ctl->guide_shown = 0;
    ctl->drag = OC_SPLIT_NONE;
}

static void begin_drag(oc_split_ctl *ctl, const oc_split_axis *axis, unsigned int bar,
    long position, oc_split_plan *plan)
{
    long first_end;
    first_end = axis->first_start + axis->first_size;
    ctl->drag = bar;
    ctl->first_start = axis->first_start;
    ctl->total = axis->first_size + axis->second_size;
    ctl->min_first = axis->min_first;
    ctl->min_second = axis->min_second;
    ctl->grab = position - first_end;
    /* The guide stands in the middle of the bar's zone. */
    ctl->guide_offset = (axis->zone_start + axis->zone_end - 1L) / 2L - first_end;
    ctl->press_first = axis->first_size;
    ctl->first = axis->first_size;
    ctl->guide_at = first_end + ctl->guide_offset;
    ctl->guide_shown = 1;
    plan->bar = bar;
    plan->draw = 1;
    plan->draw_at = ctl->guide_at;
    plan->trap_begin = 1;
}

static void drag_to(oc_split_ctl *ctl, long position, oc_split_plan *plan)
{
    long first;
    long at;
    if (ctl->total - ctl->min_second < ctl->min_first)
        first = ctl->press_first;
    else
        first = oc_split_clamp(position - ctl->grab - ctl->first_start, ctl->total,
            ctl->min_first, ctl->min_second);
    ctl->first = first;
    at = ctl->first_start + first + ctl->guide_offset;
    plan->bar = ctl->drag;
    if (ctl->guide_shown && at == ctl->guide_at) return;
    if (ctl->guide_shown) {
        plan->erase = 1;
        plan->erase_at = ctl->guide_at;
    }
    plan->draw = 1;
    plan->draw_at = at;
    ctl->guide_at = at;
    ctl->guide_shown = 1;
}

void oc_split_step(oc_split_ctl *ctl, const oc_split_frame *frame,
    const oc_split_event *event, oc_split_plan *plan)
{
    unsigned int bar;
    plan_clear(plan);
    if (ctl == NULL || event == NULL) return;
    switch (event->kind) {
    case OC_SPLIT_EVENT_LOST:
        if (ctl->drag != OC_SPLIT_NONE) end_drag(ctl, plan);
        if (ctl->pointer != OC_SPLIT_NONE) {
            plan->pointer_change = 1;
            plan->pointer = OC_SPLIT_NONE;
        }
        oc_split_ctl_init(ctl);
        return;
    case OC_SPLIT_EVENT_MOVE:
        if (ctl->drag != OC_SPLIT_NONE) {
            plan->consumed = 1;
            drag_to(ctl, along(ctl->drag, event->x, event->y), plan);
            return;
        }
        follow_pointer(ctl, oc_split_hit(frame, event->x, event->y), plan);
        return;
    case OC_SPLIT_EVENT_PRESS:
        if (ctl->drag != OC_SPLIT_NONE) {
            plan->consumed = 1;
            return;
        }
        bar = oc_split_hit(frame, event->x, event->y);
        if (bar == OC_SPLIT_NONE) {
            ctl->last_press = OC_SPLIT_NONE;
            follow_pointer(ctl, bar, plan);
            return;
        }
        plan->consumed = 1;
        follow_pointer(ctl, bar, plan);
        if (event->double_click && ctl->last_press == bar) {
            /* The second press of a double click: back to the default. */
            ctl->last_press = OC_SPLIT_NONE;
            plan->bar = bar;
            plan->commit = 1;
            plan->reset = 1;
            plan->weights.first = 0U;
            plan->weights.second = 0U;
            return;
        }
        ctl->last_press = bar;
        if (frame->bar[bar].first_size + frame->bar[bar].second_size <= 0L) return;
        begin_drag(ctl, &frame->bar[bar], bar, along(bar, event->x, event->y), plan);
        return;
    case OC_SPLIT_EVENT_RELEASE:
        if (ctl->drag == OC_SPLIT_NONE) return;
        plan->consumed = 1;
        {
            unsigned int dragged;
            long first;
            long total;
            dragged = ctl->drag;
            first = ctl->first;
            total = ctl->total;
            if (first != ctl->press_first) {
                plan->commit = 1;
                oc_split_weights_for(first, total, &plan->weights);
                /* A drag is no first click of a double click. */
                ctl->last_press = OC_SPLIT_NONE;
            }
            end_drag(ctl, plan);
            plan->bar = dragged;
        }
        follow_pointer(ctl, oc_split_hit(frame, event->x, event->y), plan);
        return;
    case OC_SPLIT_EVENT_CANCEL:
        if (ctl->drag == OC_SPLIT_NONE) return;
        plan->consumed = 1;
        end_drag(ctl, plan);
        ctl->last_press = OC_SPLIT_NONE;
        follow_pointer(ctl, oc_split_hit(frame, event->x, event->y), plan);
        return;
    }
}

/* --- Least sizes ----------------------------------------------------------- */

static unsigned long min_ul(unsigned long a, unsigned long b)
{
    return a < b ? a : b;
}

static unsigned long max_ul(unsigned long a, unsigned long b)
{
    return a > b ? a : b;
}

void oc_split_limits_for(const oc_split_metrics *metrics, oc_split_limits *limits)
{
    unsigned long font;
    font = metrics->font_height != 0U ? (unsigned long)metrics->font_height : 8UL;
    /* 150 as in 0.9.35 on a normal window; a quarter of a narrow lores
     * window (a 320 pixel AGA screen still shows tree and chat). */
    limits->sidebar_min_width = min_ul(150UL, max_ul(72UL, metrics->window_width / 4UL));
    limits->transcript_min_width = min_ul(metrics->transcript_min_width,
        max_ul(120UL, metrics->window_width / 3UL));
    /* Four lines of the screen font stay visible above a grown composer. */
    limits->drag_min_transcript_height = max_ul(4UL * font + 8UL, 40UL);
    limits->transcript_min_height = min_ul(metrics->transcript_min_height,
        limits->drag_min_transcript_height);
    /* Two lines of text inside the editor's frame. */
    limits->composer_min_height = min_ul(metrics->composer_height, 2UL * font + 12UL);
    limits->tree_bar_width = metrics->screen_width >= 640UL ? 6UL : 4UL;
    limits->composer_bar_height = metrics->screen_height >= 400UL ? 6UL : 4UL;
    limits->guide = 2UL;
}

/* --- Store ----------------------------------------------------------------- */

void oc_split_store_init(oc_split_store *store)
{
    memset(store, 0, sizeof(*store));
}

static int find_entry(const oc_split_store *store, unsigned long width, unsigned long height)
{
    unsigned int i;
    for (i = 0U; i < store->count; i++)
        if (store->entries[i].width == width && store->entries[i].height == height)
            return (int)i;
    return -1;
}

/* Digits at text[*at]; 0 when there are none or the value overflows max. */
static int read_number(const char *text, size_t length, size_t *at, unsigned long max,
    unsigned long *value)
{
    unsigned long result;
    size_t start;
    result = 0UL;
    start = *at;
    while (*at < length && text[*at] >= '0' && text[*at] <= '9') {
        result = result * 10UL + (unsigned long)(text[*at] - '0');
        if (result > max) return 0;
        (*at)++;
    }
    if (*at == start) return 0;
    *value = result;
    return 1;
}

/* "0" or "A:B" (each 1 .. OC_SPLIT_WEIGHT_MAX) up to the token's end. */
static int read_weights(const char *text, size_t length, size_t *at, oc_split_weights *w)
{
    unsigned long first;
    unsigned long second;
    if (!read_number(text, length, at, OC_SPLIT_WEIGHT_MAX, &first)) return 0;
    if (first == 0UL) {
        w->first = w->second = 0U;
    } else {
        if (*at >= length || text[*at] != ':') return 0;
        (*at)++;
        if (!read_number(text, length, at, OC_SPLIT_WEIGHT_MAX, &second) || second == 0UL)
            return 0;
        w->first = (unsigned int)first;
        w->second = (unsigned int)second;
    }
    return *at >= length || text[*at] == ' ' || text[*at] == '\t';
}

/* One "WIDTHxHEIGHT key=value..." line (no line end); 1 when usable. */
static int parse_line(const char *text, size_t length, oc_split_entry *entry)
{
    size_t at;
    at = 0U;
    memset(entry, 0, sizeof(*entry));
    if (!read_number(text, length, &at, 65535UL, &entry->width) || entry->width == 0UL) return 0;
    if (at >= length || text[at] != 'x') return 0;
    at++;
    if (!read_number(text, length, &at, 65535UL, &entry->height) || entry->height == 0UL)
        return 0;
    while (at < length) {
        size_t key;
        size_t key_length;
        oc_split_weights value;
        if (text[at] == ' ' || text[at] == '\t') {
            at++;
            continue;
        }
        key = at;
        while (at < length && text[at] != '=' && text[at] != ' ' && text[at] != '\t') at++;
        key_length = at - key;
        if (at >= length || text[at] != '=') {
            /* A bare word of a later version. */
            continue;
        }
        at++;
        if (!read_weights(text, length, &at, &value)) {
            /* A value this version does not know: skip the token. */
            while (at < length && text[at] != ' ' && text[at] != '\t') at++;
            continue;
        }
        if (key_length == 4U && memcmp(text + key, "tree", 4U) == 0) entry->pos.tree = value;
        else if (key_length == 4U && memcmp(text + key, "chat", 4U) == 0)
            entry->pos.composer = value;
    }
    return 1;
}

unsigned int oc_split_store_parse(oc_split_store *store, const char *text, size_t length)
{
    size_t at;
    size_t header;
    oc_split_store_init(store);
    if (text == NULL) return 0U;
    header = strlen(STORE_HEADER);
    if (length < header || memcmp(text, STORE_HEADER, header) != 0) return 0U;
    at = header;
    if (at < length && text[at] == '\r') at++;
    if (at < length && text[at] != '\n') return 0U;
    while (at < length) {
        size_t start;
        size_t end;
        oc_split_entry entry;
        if (text[at] == '\n') {
            at++;
            continue;
        }
        start = at;
        while (at < length && text[at] != '\n') at++;
        end = at;
        if (end > start && text[end - 1U] == '\r') end--;
        if (store->count >= OC_SPLIT_STORE_MAX) break;
        if (!parse_line(text + start, end - start, &entry)) continue;
        if (!oc_split_weights_set(&entry.pos.tree) && !oc_split_weights_set(&entry.pos.composer))
            continue;
        /* The first line of a resolution is its newest. */
        if (find_entry(store, entry.width, entry.height) >= 0) continue;
        store->entries[store->count++] = entry;
    }
    return store->count;
}

static int append(char *output, size_t capacity, size_t *used, const char *text)
{
    size_t length;
    length = strlen(text);
    if (*used + length + 1U > capacity) return 0;
    memcpy(output + *used, text, length);
    *used += length;
    output[*used] = '\0';
    return 1;
}

static int append_number(char *output, size_t capacity, size_t *used, unsigned long value);

static int append_weights(char *output, size_t capacity, size_t *used, const oc_split_weights *w)
{
    if (!oc_split_weights_set(w)) return append(output, capacity, used, "0");
    return append_number(output, capacity, used, (unsigned long)w->first) &&
        append(output, capacity, used, ":") &&
        append_number(output, capacity, used, (unsigned long)w->second);
}

static int append_number(char *output, size_t capacity, size_t *used, unsigned long value)
{
    char digits[12];
    char text[12];
    unsigned int count;
    unsigned int i;
    count = 0U;
    do {
        digits[count++] = (char)('0' + (int)(value % 10UL));
        value /= 10UL;
    } while (value != 0UL && count < sizeof(digits));
    for (i = 0U; i < count; i++) text[i] = digits[count - 1U - i];
    text[count] = '\0';
    return append(output, capacity, used, text);
}

size_t oc_split_store_format(const oc_split_store *store, char *output, size_t capacity)
{
    size_t used;
    unsigned int i;
    if (output == NULL || capacity == 0U) return 0U;
    used = 0U;
    output[0] = '\0';
    if (!append(output, capacity, &used, STORE_HEADER "\n")) return 0U;
    for (i = 0U; i < store->count && i < OC_SPLIT_STORE_MAX; i++) {
        const oc_split_entry *entry;
        entry = &store->entries[i];
        if (!append_number(output, capacity, &used, entry->width) ||
                !append(output, capacity, &used, "x") ||
                !append_number(output, capacity, &used, entry->height) ||
                !append(output, capacity, &used, " tree=") ||
                !append_weights(output, capacity, &used, &entry->pos.tree) ||
                !append(output, capacity, &used, " chat=") ||
                !append_weights(output, capacity, &used, &entry->pos.composer) ||
                !append(output, capacity, &used, "\n"))
            return 0U;
    }
    return used;
}

void oc_split_store_get(const oc_split_store *store, unsigned long width,
    unsigned long height, oc_split_pos *pos)
{
    int index;
    memset(pos, 0, sizeof(*pos));
    if (store == NULL) return;
    index = find_entry(store, width, height);
    if (index >= 0) *pos = store->entries[index].pos;
}

int oc_split_store_put(oc_split_store *store, unsigned long width, unsigned long height,
    const oc_split_pos *pos)
{
    oc_split_entry entry;
    int index;
    unsigned int last;
    unsigned int i;
    if (store == NULL || pos == NULL || width == 0UL || height == 0UL) return 0;
    index = find_entry(store, width, height);
    if (!oc_split_weights_set(&pos->tree) && !oc_split_weights_set(&pos->composer)) {
        if (index < 0) return 0;
        for (i = (unsigned int)index; i + 1U < store->count; i++)
            store->entries[i] = store->entries[i + 1U];
        store->count--;
        return 1;
    }
    if (index == 0 && memcmp(&store->entries[0].pos, pos, sizeof(*pos)) == 0) return 0;
    entry.width = width;
    entry.height = height;
    entry.pos = *pos;
    /* Shift the newer ones down over the old place (or the oldest). */
    last = index >= 0 ? (unsigned int)index
        : (store->count < OC_SPLIT_STORE_MAX ? store->count : OC_SPLIT_STORE_MAX - 1U);
    if (index < 0 && store->count < OC_SPLIT_STORE_MAX) store->count++;
    for (i = last; i > 0U; i--) store->entries[i] = store->entries[i - 1U];
    store->entries[0] = entry;
    return 1;
}
