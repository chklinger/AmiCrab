#include <string.h>

#include "openclaw/oc_shot.h"
#include "openclaw/oc_text_ids.h"

static void copy_bounded(char *output, size_t capacity, const char *text)
{
    size_t length;
    if (text == NULL) text = "";
    length = strlen(text);
    if (length >= capacity) length = capacity - 1U;
    memcpy(output, text, length);
    output[length] = '\0';
}

/* --- Options ------------------------------------------------------------- */

static const char *const mode_names[OC_SHOT_MODES] = { "SCREEN", "WINDOW", "RECT" };

const oc_shot_mode oc_shot_hotkey_order[OC_SHOT_MODES] = {
    OC_SHOT_MODE_RECT, OC_SHOT_MODE_SCREEN, OC_SHOT_MODE_WINDOW
};

void oc_shot_options_defaults(oc_shot_options *options)
{
    if (options == NULL) return;
    memset(options, 0, sizeof(*options));
    options->mode = OC_SHOT_MODE_SCREEN;
    options->hotkey_enabled = 1;
    copy_bounded(options->hotkey, sizeof(options->hotkey), OC_SHOT_HOTKEY_RECT_DEFAULT);
    copy_bounded(options->hotkey_screen, sizeof(options->hotkey_screen),
        OC_SHOT_HOTKEY_SCREEN_DEFAULT);
    copy_bounded(options->hotkey_window, sizeof(options->hotkey_window),
        OC_SHOT_HOTKEY_WINDOW_DEFAULT);
}

char *oc_shot_options_hotkey_slot(oc_shot_options *options, oc_shot_mode mode)
{
    if (options == NULL) return NULL;
    switch (mode) {
    case OC_SHOT_MODE_SCREEN:
        return options->hotkey_screen;
    case OC_SHOT_MODE_WINDOW:
        return options->hotkey_window;
    case OC_SHOT_MODE_RECT:
        break;
    }
    return options->hotkey;
}

const char *oc_shot_options_hotkey(const oc_shot_options *options, oc_shot_mode mode)
{
    if (options == NULL) return "";
    return oc_shot_options_hotkey_slot((oc_shot_options *)options, mode);
}

void oc_shot_hotkey_options(const oc_shot_options *saved, oc_shot_mode mode,
    oc_shot_options *options)
{
    if (options == NULL) return;
    if (saved != NULL) *options = *saved;
    else oc_shot_options_defaults(options);
    options->mode = (unsigned int)mode < OC_SHOT_MODES ? mode : OC_SHOT_MODE_SCREEN;
    options->delay = 0U;
    options->hide = 0;
}

void oc_shot_options_take_choice(oc_shot_options *options, const oc_shot_options *choice)
{
    if (options == NULL || choice == NULL) return;
    options->mode = (unsigned int)choice->mode < OC_SHOT_MODES ? choice->mode : OC_SHOT_MODE_SCREEN;
    options->delay = choice->delay <= OC_SHOT_DELAY_MAX ? choice->delay : OC_SHOT_DELAY_MAX;
    options->hide = choice->hide != 0;
}

int oc_shot_options_same_choice(const oc_shot_options *a, const oc_shot_options *b)
{
    if (a == NULL || b == NULL) return 0;
    return a->mode == b->mode && a->delay == b->delay && (a->hide != 0) == (b->hide != 0);
}

const char *oc_shot_mode_name(oc_shot_mode mode)
{
    if ((unsigned int)mode >= OC_SHOT_MODES) return mode_names[0];
    return mode_names[(unsigned int)mode];
}

int oc_shot_mode_parse(const char *name, oc_shot_mode *mode)
{
    unsigned int i;
    if (name == NULL || mode == NULL) return 0;
    for (i = 0U; i < OC_SHOT_MODES; i++) {
        if (strcmp(name, mode_names[i]) == 0) {
            *mode = (oc_shot_mode)i;
            return 1;
        }
    }
    return 0;
}

int oc_shot_hotkey_plausible(const char *description)
{
    size_t i;
    int visible;
    if (description == NULL) return 0;
    visible = 0;
    for (i = 0U; description[i] != '\0'; i++) {
        unsigned char c;
        c = (unsigned char)description[i];
        if (i + 1U >= OC_SHOT_HOTKEY_CAPACITY || c < 0x20U || c > 0x7eU) return 0;
        if (c != ' ') visible = 1;
    }
    return visible;
}

int oc_shot_hotkey_copy(char *output, size_t capacity, const char *description)
{
    size_t start;
    size_t end;
    if (output == NULL || capacity == 0U) return 0;
    output[0] = '\0';
    if (!oc_shot_hotkey_plausible(description)) return 0;
    start = 0U;
    while (description[start] == ' ') start++;
    end = strlen(description);
    while (end > start && description[end - 1U] == ' ') end--;
    if (end - start >= capacity) return 0;
    memcpy(output, description + start, end - start);
    output[end - start] = '\0';
    return 1;
}

/* The words of a description, lower case, sorted (at most 16 of 63
 * characters); the count, or -1 when there are more. */
#define HOTKEY_WORDS_MAX 16
static int hotkey_words(const char *description, char words[HOTKEY_WORDS_MAX][OC_SHOT_HOTKEY_CAPACITY])
{
    int count;
    size_t i;
    int a;
    int b;
    count = 0;
    i = 0U;
    while (description[i] != '\0') {
        size_t length;
        while (description[i] == ' ' || description[i] == '\t') i++;
        if (description[i] == '\0') break;
        if (count == HOTKEY_WORDS_MAX) return -1;
        length = 0U;
        while (description[i] != '\0' && description[i] != ' ' && description[i] != '\t') {
            char c;
            c = description[i++];
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            if (length + 1U < OC_SHOT_HOTKEY_CAPACITY) words[count][length++] = c;
        }
        words[count][length] = '\0';
        count++;
    }
    /* Insertion sort: a handful of words. */
    for (a = 1; a < count; a++) {
        for (b = a; b > 0 && strcmp(words[b - 1], words[b]) > 0; b--) {
            char swap[OC_SHOT_HOTKEY_CAPACITY];
            memcpy(swap, words[b], sizeof(swap));
            memcpy(words[b], words[b - 1], sizeof(swap));
            memcpy(words[b - 1], swap, sizeof(swap));
        }
    }
    return count;
}

int oc_shot_hotkey_same(const char *a, const char *b)
{
    char first[HOTKEY_WORDS_MAX][OC_SHOT_HOTKEY_CAPACITY];
    char second[HOTKEY_WORDS_MAX][OC_SHOT_HOTKEY_CAPACITY];
    int count;
    int i;
    if (!oc_shot_hotkey_plausible(a) || !oc_shot_hotkey_plausible(b)) return 0;
    count = hotkey_words(a, first);
    if (count <= 0 || hotkey_words(b, second) != count) return 0;
    for (i = 0; i < count; i++)
        if (strcmp(first[i], second[i]) != 0) return 0;
    return 1;
}

void oc_shot_hotkey_plan(const oc_shot_options *options, unsigned int *used,
    unsigned int *same)
{
    unsigned int i;
    unsigned int built;
    unsigned int doubled;
    built = 0U;
    doubled = 0U;
    if (options != NULL && options->hotkey_enabled) {
        for (i = 0U; i < OC_SHOT_MODES; i++) {
            oc_shot_mode mode;
            const char *key;
            unsigned int j;
            int repeated;
            mode = oc_shot_hotkey_order[i];
            key = oc_shot_options_hotkey(options, mode);
            if (!oc_shot_hotkey_plausible(key)) continue;
            repeated = 0;
            for (j = 0U; j < i; j++) {
                oc_shot_mode before;
                before = oc_shot_hotkey_order[j];
                if ((built & (1U << before)) != 0U &&
                    oc_shot_hotkey_same(oc_shot_options_hotkey(options, before), key))
                    repeated = 1;
            }
            if (repeated) doubled |= 1U << mode;
            else built |= 1U << mode;
        }
    }
    if (used != NULL) *used = built;
    if (same != NULL) *same = doubled;
}

const char *oc_shot_hotkey_default(oc_shot_mode mode)
{
    if (mode == OC_SHOT_MODE_RECT) return OC_SHOT_HOTKEY_RECT_DEFAULT;
    if (mode == OC_SHOT_MODE_WINDOW) return OC_SHOT_HOTKEY_WINDOW_DEFAULT;
    return OC_SHOT_HOTKEY_SCREEN_DEFAULT;
}

oc_shot_key_state oc_shot_key_state_of(const oc_shot_options *options, oc_shot_mode mode,
    const oc_shot_key_report *report)
{
    const char *key;
    unsigned int bit;
    if (options == NULL || (unsigned int)mode >= OC_SHOT_MODES) return OC_SHOT_KEY_EMPTY;
    if (!options->hotkey_enabled) return OC_SHOT_KEY_ALL_OFF;
    key = oc_shot_options_hotkey(options, mode);
    if (key == NULL || key[0] == '\0') return OC_SHOT_KEY_EMPTY;
    bit = 1U << (unsigned int)mode;
    /* A key the plan refuses before commodities.library sees it. */
    if (!oc_shot_hotkey_plausible(key) || (report != NULL && (report->invalid & bit) != 0U))
        return OC_SHOT_KEY_INVALID;
    if (report != NULL && (report->same & bit) != 0U) return OC_SHOT_KEY_SAME;
    if (report == NULL) return OC_SHOT_KEY_UNAVAILABLE;
    if (report->paused) return OC_SHOT_KEY_PAUSED;
    if (report->unavailable || (report->live & bit) == 0U) return OC_SHOT_KEY_UNAVAILABLE;
    return oc_shot_hotkey_same(key, oc_shot_hotkey_default(mode)) ? OC_SHOT_KEY_LIVE
                                                                   : OC_SHOT_KEY_LIVE_CUSTOM;
}

unsigned long oc_shot_key_state_text(oc_shot_key_state state)
{
    switch (state) {
    case OC_SHOT_KEY_ALL_OFF: return MSG_SHOT_KEY_ALL_OFF;
    case OC_SHOT_KEY_EMPTY: return MSG_SHOT_KEY_EMPTY;
    case OC_SHOT_KEY_INVALID: return MSG_SHOT_KEY_INVALID;
    case OC_SHOT_KEY_SAME: return MSG_SHOT_KEY_SAME;
    case OC_SHOT_KEY_PAUSED: return MSG_SHOT_KEY_PAUSED;
    case OC_SHOT_KEY_UNAVAILABLE: return MSG_SHOT_KEY_UNAVAILABLE;
    case OC_SHOT_KEY_LIVE_CUSTOM: return MSG_SHOT_KEY_CUSTOM;
    case OC_SHOT_KEY_LIVE: break;
    }
    return 0UL;
}

/* --- Geometry ------------------------------------------------------------ */

void oc_shot_rect_from_drag(long x0, long y0, long x1, long y1, oc_shot_rect *rect)
{
    if (rect == NULL) return;
    rect->left = x0 < x1 ? x0 : x1;
    rect->top = y0 < y1 ? y0 : y1;
    rect->width = (unsigned long)((x0 < x1 ? x1 - x0 : x0 - x1) + 1L);
    rect->height = (unsigned long)((y0 < y1 ? y1 - y0 : y0 - y1) + 1L);
}

int oc_shot_drag_is_click(long x0, long y0, long x1, long y1)
{
    long dx;
    long dy;
    dx = x0 < x1 ? x1 - x0 : x0 - x1;
    dy = y0 < y1 ? y1 - y0 : y0 - y1;
    return dx < OC_SHOT_DRAG_MIN && dy < OC_SHOT_DRAG_MIN;
}

/* One axis: start and length cut to 0..limit; 0 when nothing remains. */
static int clip_axis(long *start, unsigned long *length, unsigned long limit)
{
    long from;
    unsigned long count;
    from = *start;
    count = *length;
    if (count == 0UL || limit == 0UL) return 0;
    if (from < 0L) {
        unsigned long outside;
        /* -from without overflowing for the most negative value. */
        outside = (unsigned long)(-(from + 1L)) + 1UL;
        if (outside >= count) return 0;
        count -= outside;
        from = 0L;
    }
    if ((unsigned long)from >= limit) return 0;
    if (count > limit - (unsigned long)from) count = limit - (unsigned long)from;
    *start = from;
    *length = count;
    return 1;
}

int oc_shot_rect_clip(oc_shot_rect *rect, unsigned long width, unsigned long height)
{
    oc_shot_rect clipped;
    if (rect == NULL) return 0;
    clipped = *rect;
    if (!clip_axis(&clipped.left, &clipped.width, width) ||
        !clip_axis(&clipped.top, &clipped.height, height))
        return 0;
    *rect = clipped;
    return 1;
}

/* value * numerator / denominator for screen-sized numbers; the product
 * stays below 2^32 for sides up to 65535. */
static unsigned long scale(unsigned long value, unsigned long numerator, unsigned long denominator)
{
    if (value > 65535UL) value = 65535UL;
    if (numerator > 65535UL) numerator = 65535UL;
    return value * numerator / denominator;
}

void oc_shot_fit(unsigned long width, unsigned long height,
    unsigned long max_width, unsigned long max_height,
    unsigned long *out_width, unsigned long *out_height)
{
    unsigned long w;
    unsigned long h;
    if (out_width == NULL || out_height == NULL) return;
    w = width;
    h = height;
    if (max_width != 0UL && w > max_width) {
        h = scale(h, max_width, w);
        w = max_width;
    }
    if (max_height != 0UL && h > max_height) {
        w = scale(w, max_height, h);
        h = max_height;
    }
    if (w == 0UL) w = 1UL;
    if (h == 0UL) h = 1UL;
    *out_width = w;
    *out_height = h;
}

void oc_shot_ehb_palette(unsigned char *palette)
{
    unsigned int i;
    if (palette == NULL) return;
    for (i = 0U; i < 32U * 3U; i++) palette[32U * 3U + i] = (unsigned char)(palette[i] >> 1);
}

int oc_shot_read_complete(long count, unsigned long wanted)
{
    return count >= 0L && (unsigned long)count >= wanted;
}

int oc_shot_ham_row(const unsigned char *pens, unsigned long count, unsigned int depth,
    const unsigned char *palette, unsigned char *rgb)
{
    unsigned char color[3];
    unsigned long x;
    if (pens == NULL || palette == NULL || rgb == NULL || (depth != 6U && depth != 8U)) return 0;
    color[0] = palette[0];
    color[1] = palette[1];
    color[2] = palette[2];
    for (x = 0UL; x < count; x++) {
        unsigned int pen;
        unsigned int control;
        unsigned int value;
        unsigned int channel;
        pen = (unsigned int)pens[x];
        if (depth == 6U) {
            control = (pen >> 4) & 3U;
            value = pen & 15U;
        } else {
            control = pen & 3U;
            value = pen >> 2;
        }
        if (control == 0U) {
            color[0] = palette[value * 3U];
            color[1] = palette[value * 3U + 1U];
            color[2] = palette[value * 3U + 2U];
        } else {
            /* 01 blue, 10 red, 11 green. */
            channel = control == 1U ? 2U : (control == 2U ? 0U : 1U);
            if (depth == 6U)
                color[channel] = (unsigned char)((value << 4) | value);
            else
                color[channel] = (unsigned char)((value << 2) | (color[channel] & 3U));
        }
        rgb[x * 3UL] = color[0];
        rgb[x * 3UL + 1UL] = color[1];
        rgb[x * 3UL + 2UL] = color[2];
    }
    return 1;
}

int oc_shot_hint_box(unsigned long screen_width, unsigned long screen_height,
    unsigned long text_width, unsigned long font_height, unsigned long bar_height,
    oc_shot_rect *box)
{
    unsigned long width;
    unsigned long height;
    unsigned long top;
    if (box == NULL) return 0;
    memset(box, 0, sizeof(*box));
    if (text_width == 0UL || font_height == 0UL || screen_width > 65535UL ||
        screen_height > 65535UL || text_width > 65535UL || font_height > 1024UL)
        return 0;
    width = text_width + 2UL * OC_SHOT_HINT_PAD_X;
    height = font_height + 2UL * OC_SHOT_HINT_PAD_Y;
    if (width > screen_width) width = screen_width;
    /* The frame alone needs room; a hint without its text is none. */
    if (width < 2UL * OC_SHOT_HINT_PAD_X || bar_height >= screen_height ||
        height > screen_height - bar_height)
        return 0;
    top = bar_height + (screen_height - bar_height) / 4UL;
    if (top + height > screen_height) top = screen_height - height;
    box->left = (long)((screen_width - width) / 2UL);
    box->top = (long)top;
    box->width = width;
    box->height = height;
    return 1;
}

void oc_shot_cross_row(unsigned int row, unsigned int *low_plane, unsigned int *high_plane)
{
    unsigned int x;
    unsigned int low;
    unsigned int high;
    low = 0U;
    high = 0U;
    for (x = 0U; row < OC_SHOT_CROSS_SIZE && x < OC_SHOT_CROSS_SIZE; x++) {
        unsigned int dx;
        unsigned int dy;
        unsigned int bit;
        dx = x > OC_SHOT_CROSS_CENTER ? x - OC_SHOT_CROSS_CENTER : OC_SHOT_CROSS_CENTER - x;
        dy = row > OC_SHOT_CROSS_CENTER ? row - OC_SHOT_CROSS_CENTER : OC_SHOT_CROSS_CENTER - row;
        bit = 0x8000U >> x;
        if (dx == 0U || dy == 0U) {
            low |= bit;
            high |= bit;
        } else if (dx == 1U || dy == 1U) {
            high |= bit;
        }
    }
    if (low_plane != NULL) *low_plane = low;
    if (high_plane != NULL) *high_plane = high;
}

unsigned long oc_shot_countdown_seconds(unsigned long left_ticks)
{
    return left_ticks / OC_SHOT_TICKS_PER_SECOND +
        (left_ticks % OC_SHOT_TICKS_PER_SECOND != 0UL ? 1UL : 0UL);
}

int oc_shot_countdown_clear_due(unsigned long left_ticks)
{
    return left_ticks <= OC_SHOT_NOTICE_CLEAR_TICKS;
}

/* --- One capture --------------------------------------------------------- */

void oc_shot_flow_init(oc_shot_flow *flow)
{
    if (flow == NULL) return;
    memset(flow, 0, sizeof(*flow));
    flow->phase = OC_SHOT_PHASE_IDLE;
    oc_shot_options_defaults(&flow->options);
}

int oc_shot_flow_active(const oc_shot_flow *flow)
{
    return flow != NULL && flow->phase != OC_SHOT_PHASE_IDLE;
}

int oc_shot_flow_visible(const oc_shot_flow *flow)
{
    if (flow == NULL) return 0;
    return flow->phase == OC_SHOT_PHASE_OPTIONS || flow->phase == OC_SHOT_PHASE_REVIEW ||
        (flow->phase == OC_SHOT_PHASE_WAIT && flow->counting);
}

/* The flow is over: idle again; `hidden` and `end` stay for the caller. */
static oc_shot_step finish(oc_shot_flow *flow, oc_shot_end end)
{
    flow->phase = OC_SHOT_PHASE_IDLE;
    flow->stopping = 0;
    flow->end = end;
    return OC_SHOT_STEP_END;
}

static oc_shot_step wait_for(oc_shot_flow *flow, unsigned long ticks, int counting)
{
    flow->phase = OC_SHOT_PHASE_WAIT;
    flow->wait_ticks = ticks;
    flow->counting = counting;
    return OC_SHOT_STEP_WAIT;
}

/* Whether the user still has to point at something. */
static int needs_pick(const oc_shot_flow *flow)
{
    if (flow->selected) return 0;
    if (flow->options.mode == OC_SHOT_MODE_RECT) return 1;
    /* The requester's window (button or settings item): the chat window
     * is the active one, so the wanted window is clicked. The hotkey
     * takes the active window. */
    return flow->options.mode == OC_SHOT_MODE_WINDOW && flow->origin != OC_SHOT_ORIGIN_HOTKEY;
}

/*
 * The one place that orders a capture: the delay, the active window (read
 * before the chat window leaves, which would change it), hiding and the
 * redraw pause, the pick and its redraw pause, the capture.
 */
static oc_shot_step advance(oc_shot_flow *flow)
{
    if (!flow->delayed) {
        flow->delayed = 1;
        if (flow->options.delay != 0U)
            return wait_for(flow, (unsigned long)flow->options.delay * OC_SHOT_TICKS_PER_SECOND, 1);
    }
    if (!flow->sampled) {
        flow->sampled = 1;
        if (flow->options.mode == OC_SHOT_MODE_WINDOW && flow->origin == OC_SHOT_ORIGIN_HOTKEY) {
            flow->phase = OC_SHOT_PHASE_WAIT;
            flow->counting = 0;
            return OC_SHOT_STEP_SAMPLE;
        }
    }
    if (!flow->hide_settled) {
        if (flow->options.hide && flow->window_visible && !flow->target_own && !flow->hidden) {
            flow->phase = OC_SHOT_PHASE_WAIT;
            flow->counting = 0;
            return OC_SHOT_STEP_HIDE;
        }
        flow->hide_settled = 1;
        if (flow->hidden) return wait_for(flow, OC_SHOT_HIDE_SETTLE_TICKS, 0);
    }
    if (needs_pick(flow)) {
        flow->phase = OC_SHOT_PHASE_SELECT;
        flow->pick_window = flow->options.mode == OC_SHOT_MODE_WINDOW;
        return OC_SHOT_STEP_SELECT;
    }
    if (!flow->select_settled) {
        flow->select_settled = 1;
        /* Only a pick left a frame to be redrawn. */
        if (flow->selected) return wait_for(flow, OC_SHOT_SELECT_SETTLE_TICKS, 0);
    }
    flow->phase = OC_SHOT_PHASE_GRAB;
    return OC_SHOT_STEP_GRAB;
}

static void begin(oc_shot_flow *flow, const oc_shot_options *options)
{
    flow->options = *options;
    if (flow->options.delay > OC_SHOT_DELAY_MAX) flow->options.delay = OC_SHOT_DELAY_MAX;
    if ((unsigned int)flow->options.mode >= OC_SHOT_MODES) flow->options.mode = OC_SHOT_MODE_SCREEN;
    memset(&flow->target, 0, sizeof(flow->target));
    flow->target.whole = 1;
}

oc_shot_step oc_shot_flow_trigger(oc_shot_flow *flow, const oc_shot_trigger *trigger,
    const oc_shot_options *options)
{
    oc_shot_options used;
    int can_capture;
    if (flow == NULL || trigger == NULL || options == NULL) return OC_SHOT_STEP_NONE;
    if (oc_shot_flow_active(flow)) return OC_SHOT_STEP_NONE;
    can_capture = !trigger->refused && trigger->refusal == 0UL && trigger->session_key != NULL &&
        trigger->session_key[0] != '\0' &&
        strlen(trigger->session_key) < sizeof(flow->session_key);
    /* A full draft is the caller's (the cue); here it only keeps Capture
     * off in the settings item's requester. */
    if (trigger->origin != OC_SHOT_ORIGIN_SETTINGS &&
        (trigger->refused || trigger->session_key == NULL || trigger->session_key[0] == '\0' ||
            strlen(trigger->session_key) >= sizeof(flow->session_key)))
        return OC_SHOT_STEP_NONE;
    oc_shot_flow_init(flow);
    flow->origin = trigger->origin;
    flow->refused = trigger->refused != 0;
    flow->window_visible = trigger->window_visible != 0;
    if (can_capture)
        copy_bounded(flow->session_key, sizeof(flow->session_key), trigger->session_key);
    if (trigger->origin == OC_SHOT_ORIGIN_HOTKEY) {
        oc_shot_hotkey_options(options, trigger->mode, &used);
        begin(flow, &used);
        return advance(flow);
    }
    begin(flow, options);
    flow->capture_allowed = trigger->origin == OC_SHOT_ORIGIN_BUTTON || can_capture;
    flow->phase = OC_SHOT_PHASE_OPTIONS;
    return OC_SHOT_STEP_OPTIONS;
}

unsigned long oc_shot_trigger_none_text(const oc_shot_trigger *trigger)
{
    return trigger != NULL && trigger->refused ? MSG_SHOT_NO_IDENTITY : MSG_SHOT_NO_CHAT;
}

unsigned long oc_shot_flow_capture_off_text(const oc_shot_flow *flow)
{
    return flow != NULL && flow->refused ? MSG_SHOT_NO_IDENTITY : MSG_SHOT_OPTIONS_FULL;
}

oc_shot_step oc_shot_flow_options(oc_shot_flow *flow, oc_shot_choice choice,
    const oc_shot_options *options)
{
    if (flow == NULL || flow->phase != OC_SHOT_PHASE_OPTIONS) return OC_SHOT_STEP_NONE;
    if (options == NULL || choice == OC_SHOT_CHOICE_CANCEL) return finish(flow, OC_SHOT_END_CANCELLED);
    if (choice == OC_SHOT_CHOICE_APPLY) {
        /* The new defaults; the caller saves them. Nothing is captured. */
        oc_shot_options_take_choice(&flow->options, options);
        return finish(flow, OC_SHOT_END_APPLIED);
    }
    if (choice != OC_SHOT_CHOICE_CAPTURE || !flow->capture_allowed)
        return finish(flow, OC_SHOT_END_CANCELLED);
    begin(flow, options);
    return advance(flow);
}

oc_shot_step oc_shot_flow_waited(oc_shot_flow *flow, int completed)
{
    if (flow == NULL || flow->phase != OC_SHOT_PHASE_WAIT) return OC_SHOT_STEP_NONE;
    if (flow->stopping || !completed) return finish(flow, OC_SHOT_END_CANCELLED);
    return advance(flow);
}

oc_shot_step oc_shot_flow_sampled(oc_shot_flow *flow, int valid, int own,
    const oc_shot_rect *rect, const char *screen)
{
    if (flow == NULL || flow->phase != OC_SHOT_PHASE_WAIT) return OC_SHOT_STEP_NONE;
    if (valid && rect != NULL && rect->width != 0UL && rect->height != 0UL) {
        flow->target.whole = 0;
        flow->target.rect = *rect;
        copy_bounded(flow->target.screen, sizeof(flow->target.screen), screen);
        flow->target_own = own != 0;
    }
    return advance(flow);
}

oc_shot_step oc_shot_flow_hidden(oc_shot_flow *flow, int hidden)
{
    if (flow == NULL || flow->phase != OC_SHOT_PHASE_WAIT) return OC_SHOT_STEP_NONE;
    flow->hidden = hidden != 0;
    flow->hide_settled = !flow->hidden;
    /* Not hidden: carry on with the window where it is, never try again. */
    if (!flow->hidden) flow->window_visible = 0;
    return advance(flow);
}

oc_shot_step oc_shot_flow_selected(oc_shot_flow *flow, int picked,
    const oc_shot_rect *rect, const char *screen)
{
    if (flow == NULL || flow->phase != OC_SHOT_PHASE_SELECT) return OC_SHOT_STEP_NONE;
    if (!picked || rect == NULL || rect->width == 0UL || rect->height == 0UL)
        return finish(flow, OC_SHOT_END_CANCELLED);
    flow->selected = 1;
    flow->target.whole = 0;
    flow->target.rect = *rect;
    copy_bounded(flow->target.screen, sizeof(flow->target.screen), screen);
    return advance(flow);
}

oc_shot_step oc_shot_flow_grabbed(oc_shot_flow *flow, int ok)
{
    if (flow == NULL || flow->phase != OC_SHOT_PHASE_GRAB) return OC_SHOT_STEP_NONE;
    if (flow->stopping) return finish(flow, OC_SHOT_END_CANCELLED);
    if (!ok) return finish(flow, OC_SHOT_END_FAILED);
    flow->phase = OC_SHOT_PHASE_REVIEW;
    return OC_SHOT_STEP_REVIEW;
}

oc_shot_step oc_shot_flow_reviewed(oc_shot_flow *flow, int attach)
{
    if (flow == NULL || flow->phase != OC_SHOT_PHASE_REVIEW) return OC_SHOT_STEP_NONE;
    return finish(flow, attach ? OC_SHOT_END_ATTACH : OC_SHOT_END_DISCARDED);
}

oc_shot_step oc_shot_flow_cancel(oc_shot_flow *flow)
{
    if (flow == NULL) return OC_SHOT_STEP_NONE;
    switch (flow->phase) {
    case OC_SHOT_PHASE_IDLE:
        return OC_SHOT_STEP_NONE;
    case OC_SHOT_PHASE_WAIT:
    case OC_SHOT_PHASE_GRAB:
        if (flow->stopping) return OC_SHOT_STEP_NONE;
        flow->stopping = 1;
        return OC_SHOT_STEP_STOP;
    case OC_SHOT_PHASE_REVIEW:
        return finish(flow, OC_SHOT_END_DISCARDED);
    case OC_SHOT_PHASE_OPTIONS:
    case OC_SHOT_PHASE_SELECT:
        break;
    }
    return finish(flow, OC_SHOT_END_CANCELLED);
}

int oc_shot_work_overdue(unsigned long started, unsigned long now, unsigned long wait_ticks)
{
    if (now < started) return 0;
    return now - started > wait_ticks + OC_SHOT_WORK_LIMIT_TICKS;
}

unsigned long oc_shot_end_text(oc_shot_end end)
{
    switch (end) {
    case OC_SHOT_END_ATTACH:
        return MSG_SHOT_ATTACHED;
    case OC_SHOT_END_DISCARDED:
        return MSG_SHOT_DISCARDED;
    case OC_SHOT_END_CANCELLED:
        return MSG_SHOT_CANCELLED;
    case OC_SHOT_END_FAILED:
        return MSG_SHOT_FAILED;
    case OC_SHOT_END_APPLIED:
        return MSG_SHOT_APPLIED;
    case OC_SHOT_END_NONE:
        break;
    }
    return 0UL;
}

/* --- The cue of a refused press ------------------------------------------- */

void oc_shot_refusal_init(oc_shot_refusal *refusal)
{
    if (refusal == NULL) return;
    memset(refusal, 0, sizeof(*refusal));
    refusal->pending_origin = OC_SHOT_ORIGIN_BUTTON;
}

/* Ticks from since to now; a clock that went backwards counts as long ago. */
static unsigned long refusal_elapsed(unsigned long since, unsigned long now, unsigned long limit)
{
    if (now < since) return limit;
    return now - since;
}

int oc_shot_refusal_press(oc_shot_refusal *refusal, unsigned long now)
{
    if (refusal == NULL) return 0;
    refusal->since = now;
    if (refusal->shown) {
        refusal->presses++;
        return 0;
    }
    refusal->presses = 1UL;
    return 1;
}

void oc_shot_refusal_opened(oc_shot_refusal *refusal, int shown)
{
    if (refusal == NULL) return;
    refusal->shown = shown != 0;
    if (!refusal->shown) refusal->presses = 0UL;
}

oc_shot_refusal_go oc_shot_refusal_capture(oc_shot_refusal *refusal, oc_shot_origin origin,
    unsigned long now)
{
    if (refusal == NULL) return OC_SHOT_REFUSAL_GO_NOW;
    if (refusal->pending) return OC_SHOT_REFUSAL_GO_IGNORE;
    if (!refusal->shown) return OC_SHOT_REFUSAL_GO_NOW;
    refusal->shown = 0;
    refusal->presses = 0UL;
    refusal->pending = 1;
    refusal->pending_origin = origin;
    refusal->pending_since = now;
    return OC_SHOT_REFUSAL_GO_CLEAR;
}

oc_shot_refusal_event oc_shot_refusal_step(oc_shot_refusal *refusal, unsigned long now,
    oc_shot_origin *origin)
{
    if (refusal == NULL) return OC_SHOT_REFUSAL_NONE;
    if (refusal->pending && refusal_elapsed(refusal->pending_since, now,
            OC_SHOT_NOTICE_CLEAR_TICKS) >= OC_SHOT_NOTICE_CLEAR_TICKS) {
        refusal->pending = 0;
        if (origin != NULL) *origin = refusal->pending_origin;
        return OC_SHOT_REFUSAL_START;
    }
    if (refusal->shown && refusal_elapsed(refusal->since, now,
            OC_SHOT_REFUSAL_CUE_TICKS) >= OC_SHOT_REFUSAL_CUE_TICKS) {
        refusal->shown = 0;
        refusal->presses = 0UL;
        return OC_SHOT_REFUSAL_CLOSE;
    }
    return OC_SHOT_REFUSAL_NONE;
}

unsigned long oc_shot_refusal_wake(const oc_shot_refusal *refusal, unsigned long now)
{
    unsigned long left;
    unsigned long elapsed;
    if (refusal == NULL) return 0UL;
    left = 0UL;
    if (refusal->pending) {
        elapsed = refusal_elapsed(refusal->pending_since, now, OC_SHOT_NOTICE_CLEAR_TICKS);
        left = elapsed >= OC_SHOT_NOTICE_CLEAR_TICKS ? 1UL : OC_SHOT_NOTICE_CLEAR_TICKS - elapsed;
    }
    if (refusal->shown) {
        unsigned long cue;
        elapsed = refusal_elapsed(refusal->since, now, OC_SHOT_REFUSAL_CUE_TICKS);
        cue = elapsed >= OC_SHOT_REFUSAL_CUE_TICKS ? 1UL : OC_SHOT_REFUSAL_CUE_TICKS - elapsed;
        if (left == 0UL || cue < left) left = cue;
    }
    return left;
}

void oc_shot_refusal_reset(oc_shot_refusal *refusal)
{
    oc_shot_refusal_init(refusal);
}
