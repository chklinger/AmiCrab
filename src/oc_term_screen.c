#include <string.h>

#include "openclaw/oc_term_screen.h"

/* Parser states. */
enum {
    ST_GROUND = 0,
    ST_ESC = 1,
    ST_CSI = 2,
    ST_CSI_IGNORE = 3,
    ST_OSC = 4,
    ST_OSC_ESC = 5,
    ST_STRING = 6,
    ST_STRING_ESC = 7,
    ST_CHARSET = 8,
    ST_ESC_HASH = 9,
    ST_ESC_PERCENT = 10
};

#define CHARSET_ASCII 0U
#define CHARSET_DEC 1U
#define PARAM_MAX 65535U

/* --- Storage and access ----------------------------------------------- */

size_t oc_term_screen_cells(unsigned int stride, unsigned int rows_max)
{
    unsigned long lines;
    unsigned long cells;
    if (stride == 0U || rows_max == 0U) return 0U;
    if (rows_max > OC_TERM_ROWS_MAX || stride > OC_TERM_COLS_MAX) return 0U;
    /* The normal screen, the alternate screen, the scratch line. */
    lines = (unsigned long)rows_max * 2UL + 1UL;
    cells = lines * (unsigned long)stride;
    if (cells / (unsigned long)stride != lines) return 0U;
    if ((size_t)cells != cells) return 0U;
    return (size_t)cells;
}

static oc_term_cell *row_cells(oc_term_screen *t, unsigned int y)
{
    if (t->alt_active) return t->alt + (size_t)y * t->stride;
    return t->ring + (size_t)((t->top + y) % t->ring_lines) * t->stride;
}

static oc_term_cell *ring_line(oc_term_screen *t, unsigned int physical)
{
    return t->ring + (size_t)(physical % t->ring_lines) * t->stride;
}

static void blank_cell(const oc_term_screen *t, oc_term_cell *cell)
{
    cell->ch = (unsigned char)' ';
    cell->attr = 0U;
    cell->fg = (unsigned char)OC_TERM_COLOUR_DEFAULT;
    cell->bg = t->bg;
}

static void clear_cells(const oc_term_screen *t, oc_term_cell *cells, unsigned int from, unsigned int to)
{
    unsigned int x;
    for (x = from; x < to; x++) blank_cell(t, &cells[x]);
}

static void clear_cells_default(oc_term_cell *cells, unsigned int from, unsigned int to)
{
    unsigned int x;
    for (x = from; x < to; x++) {
        cells[x].ch = (unsigned char)' ';
        cells[x].attr = 0U;
        cells[x].fg = (unsigned char)OC_TERM_COLOUR_DEFAULT;
        cells[x].bg = (unsigned char)OC_TERM_COLOUR_DEFAULT;
    }
}

/* --- History (1.0.19) ---------------------------------------------------- */

/* A history line: `length` cells follow, the rest of the row is `fill`;
 * `room` cells were allocated (reused for a later line that fits). */
struct oc_term_hline {
    unsigned short length;
    unsigned short room;
    oc_term_cell fill;
};

#define HLINE_CELLS(h) ((oc_term_cell *)((h) + 1))
#define HISTORY_FIRST_SLOTS 64U
/* Line memory grows in steps of this many cells, so a recycled line fits
 * most later ones. */
#define HLINE_GRAIN 8U

static size_t hline_bytes(unsigned int room)
{
    return sizeof(struct oc_term_hline) + (size_t)room * sizeof(oc_term_cell);
}

static void *store_alloc(oc_term_screen *t, size_t bytes)
{
    void *block;
    if (t->store.alloc == NULL || bytes == 0U) return NULL;
    block = t->store.alloc(t->store.user, bytes);
    if (block != NULL) t->history_bytes += (unsigned long)bytes;
    return block;
}

static void store_release(oc_term_screen *t, void *block, size_t bytes)
{
    if (block == NULL) return;
    if (t->store.release != NULL) t->store.release(t->store.user, block, bytes);
    t->history_bytes -= (unsigned long)bytes;
}

static struct oc_term_hline **history_at(const oc_term_screen *t, unsigned int i)
{
    return &t->history[(t->history_head + i) % t->history_slots];
}

/* Takes the oldest line out of the history (the caller owns it). */
static struct oc_term_hline *history_detach_oldest(oc_term_screen *t)
{
    struct oc_term_hline *h;
    if (t->scrollback == 0U) return NULL;
    h = t->history[t->history_head];
    t->history[t->history_head] = NULL;
    t->history_head = (t->history_head + 1U) % t->history_slots;
    t->scrollback--;
    if (t->view_offset > t->scrollback) t->view_offset = t->scrollback;
    return h;
}

static void history_drop_oldest(oc_term_screen *t)
{
    struct oc_term_hline *h = history_detach_oldest(t);
    if (h != NULL) store_release(t, h, hline_bytes(h->room));
}

/* A table of twice the slots (at most the capacity), oldest line first. */
static int history_grow_table(oc_term_screen *t)
{
    struct oc_term_hline **table;
    unsigned int want;
    unsigned int i;
    want = t->history_slots == 0U ? HISTORY_FIRST_SLOTS : t->history_slots * 2U;
    if (want > t->scrollback_capacity || want < t->history_slots) want = t->scrollback_capacity;
    if (want <= t->history_slots) return 0;
    table = (struct oc_term_hline **)store_alloc(t, (size_t)want * sizeof(*table));
    if (table == NULL) return 0;
    for (i = 0U; i < want; i++) table[i] = i < t->scrollback ? *history_at(t, i) : NULL;
    store_release(t, t->history, (size_t)t->history_slots * sizeof(*table));
    t->history = table;
    t->history_slots = want;
    t->history_head = 0U;
    return 1;
}

static void history_release_all(oc_term_screen *t)
{
    while (t->scrollback > 0U) history_drop_oldest(t);
    store_release(t, t->history, (size_t)t->history_slots * sizeof(*t->history));
    t->history = NULL;
    t->history_slots = 0U;
    t->history_head = 0U;
    t->history_limited = 0;
    t->view_offset = 0U;
}

static int same_cell(const oc_term_cell *a, const oc_term_cell *b)
{
    return a->ch == b->ch && a->attr == b->attr && a->fg == b->fg && a->bg == b->bg;
}

/* A normal screen line (its first t->cols cells) joins the history. */
static void history_push(oc_term_screen *t, const oc_term_cell *cells)
{
    struct oc_term_hline *h = NULL;
    oc_term_cell fill;
    unsigned int length = t->cols;
    unsigned int room;
    if (t->scrollback_capacity == 0U) return;
    /* A blank end (spaces of one background) is kept as the fill only. */
    fill.ch = (unsigned char)' ';
    fill.attr = 0U;
    fill.fg = (unsigned char)OC_TERM_COLOUR_DEFAULT;
    fill.bg = (unsigned char)OC_TERM_COLOUR_DEFAULT;
    if (length > 0U && cells[length - 1U].ch == ' ' && cells[length - 1U].attr == 0U) {
        fill.bg = cells[length - 1U].bg;
        fill.fg = cells[length - 1U].fg;
        while (length > 0U && same_cell(&cells[length - 1U], &fill)) length--;
    }
    room = (length + HLINE_GRAIN - 1U) / HLINE_GRAIN * HLINE_GRAIN;
    /* Full (or no room for another pointer): the oldest line makes way. */
    if (t->scrollback >= t->scrollback_capacity ||
        (t->scrollback >= t->history_slots && !history_grow_table(t))) {
        if (t->scrollback < t->scrollback_capacity) t->history_limited = 1;
        if (t->scrollback == 0U) {
            t->history_lost++;
            return;
        }
        h = history_detach_oldest(t);
        if (h != NULL && h->room < length) {
            store_release(t, h, hline_bytes(h->room));
            h = NULL;
        }
    }
    if (h == NULL) {
        h = (struct oc_term_hline *)store_alloc(t, hline_bytes(room));
        if (h != NULL) h->room = (unsigned short)room;
        /* Low on memory: older lines give theirs. */
        while (h == NULL && t->scrollback > 0U) {
            struct oc_term_hline *old = history_detach_oldest(t);
            t->history_limited = 1;
            if (old->room >= length) {
                h = old;
            } else {
                store_release(t, old, hline_bytes(old->room));
                h = (struct oc_term_hline *)store_alloc(t, hline_bytes(room));
                if (h != NULL) h->room = (unsigned short)room;
            }
        }
        if (h == NULL) {
            t->history_limited = 1;
            t->history_lost++;
            return;
        }
    }
    h->length = (unsigned short)length;
    h->fill = fill;
    if (length > 0U) memcpy(HLINE_CELLS(h), cells, (size_t)length * sizeof(oc_term_cell));
    *history_at(t, t->scrollback) = h;
    t->scrollback++;
}

/* Lays history line i (0 = oldest) out in a full row of stride cells. */
static void history_expand(const oc_term_screen *t, unsigned int i, oc_term_cell *row)
{
    const struct oc_term_hline *h = *history_at(t, i);
    unsigned int x;
    unsigned int length = h->length > t->stride ? t->stride : h->length;
    memcpy(row, HLINE_CELLS(h), (size_t)length * sizeof(oc_term_cell));
    for (x = length; x < t->stride; x++) row[x] = h->fill;
    /* A wrap mark is only kept on a row's last cell (never trimmed), so
     * the line was pushed at width h->length; at another width it means
     * nothing (no reflow) and must not join rows in a copy. */
    if (length > 0U && length != t->cols) row[length - 1U].attr &= (unsigned char)~OC_TERM_ATTR_WRAPPED;
}

/* The newest history line back into row (resize). */
static void history_pop_newest(oc_term_screen *t, oc_term_cell *row)
{
    struct oc_term_hline **slot;
    if (t->scrollback == 0U) return;
    history_expand(t, t->scrollback - 1U, row);
    slot = history_at(t, t->scrollback - 1U);
    store_release(t, *slot, hline_bytes((*slot)->room));
    *slot = NULL;
    t->scrollback--;
}

void oc_term_screen_free(oc_term_screen *t)
{
    if (t != NULL) history_release_all(t);
}

void oc_term_screen_set_scrollback(oc_term_screen *t, unsigned int lines)
{
    if (t == NULL) return;
    if (lines > OC_TERM_SCROLLBACK_MAX) lines = OC_TERM_SCROLLBACK_MAX;
    while (t->scrollback > lines) history_drop_oldest(t);
    t->scrollback_capacity = lines;
    t->history_limited = 0;
    if (lines == 0U) history_release_all(t);
    if (t->view_offset > t->scrollback) t->view_offset = t->scrollback;
    t->all_dirty = 1;
}

/* --- Damage ------------------------------------------------------------ */

static void mark_visible(oc_term_screen *t, unsigned int visible_y)
{
    if (visible_y < t->rows) t->dirty[visible_y / 8U] |= (unsigned char)(1U << (visible_y % 8U));
}

/* A change at screen row y. */
static void mark_row(oc_term_screen *t, unsigned int y)
{
    if (t->alt_active || t->view_offset == 0U) mark_visible(t, y);
    else mark_visible(t, y + t->view_offset);
}

static void mark_rows(oc_term_screen *t, unsigned int from, unsigned int to)
{
    unsigned int y;
    for (y = from; y <= to && y < t->rows; y++) mark_row(t, y);
}

void oc_term_screen_touch_all(oc_term_screen *t)
{
    if (t != NULL) t->all_dirty = 1;
}

/* The whole live screen moved up one line: the renderer may blit. */
static void damage_scroll_up(oc_term_screen *t)
{
    unsigned int y;
    if (t->all_dirty) return;
    for (y = 0U; y + 1U < t->rows; y++) {
        unsigned int below = y + 1U;
        if (t->dirty[below / 8U] & (1U << (below % 8U)))
            t->dirty[y / 8U] |= (unsigned char)(1U << (y % 8U));
        else
            t->dirty[y / 8U] &= (unsigned char)~(1U << (y % 8U));
    }
    mark_visible(t, t->rows - 1U);
    t->pending_scroll++;
    if (t->pending_scroll >= t->rows) t->all_dirty = 1;
}

int oc_term_screen_take_damage(oc_term_screen *t, unsigned int *scroll, unsigned char *rows)
{
    unsigned int y;
    int any;
    if (t == NULL || scroll == NULL || rows == NULL) return 0;
    any = t->all_dirty || t->pending_scroll != 0U;
    for (y = 0U; y < t->rows; y++) {
        rows[y] = (unsigned char)(t->all_dirty || (t->dirty[y / 8U] & (1U << (y % 8U))) ? 1U : 0U);
        if (rows[y]) any = 1;
    }
    *scroll = t->all_dirty ? 0U : t->pending_scroll;
    memset(t->dirty, 0, sizeof(t->dirty));
    t->all_dirty = 0;
    t->pending_scroll = 0U;
    return any;
}

/* --- Setup ------------------------------------------------------------- */

static void default_tabs(oc_term_screen *t, unsigned int from)
{
    unsigned int x;
    for (x = from; x < OC_TERM_COLS_MAX; x++) {
        if (x % 8U == 0U && x != 0U) t->tabs[x / 8U] |= (unsigned char)(1U << (x % 8U));
        else t->tabs[x / 8U] &= (unsigned char)~(1U << (x % 8U));
    }
}

static void reset_modes(oc_term_screen *t)
{
    t->attr = 0U;
    t->fg = (unsigned char)OC_TERM_COLOUR_DEFAULT;
    t->bg = (unsigned char)OC_TERM_COLOUR_DEFAULT;
    t->scroll_top = 0U;
    t->scroll_bottom = t->rows - 1U;
    t->origin_mode = 0;
    t->autowrap = 1;
    t->insert_mode = 0;
    t->cursor_visible = 1;
    t->app_cursor = 0;
    t->app_keypad = 0;
    t->bracketed_paste = 0;
    t->reverse_screen = 0;
    t->g[0] = (unsigned char)CHARSET_ASCII;
    t->g[1] = (unsigned char)CHARSET_ASCII;
    t->gl = 0U;
    t->wrap_pending = 0;
    t->state = ST_GROUND;
    t->utf8_need = 0U;
    memset(&t->saved, 0, sizeof(t->saved));
    t->saved.fg = t->saved.bg = (unsigned char)OC_TERM_COLOUR_DEFAULT;
    t->saved_alt = t->saved;
    default_tabs(t, 0U);
}

int oc_term_screen_init(oc_term_screen *t, oc_term_cell *cells, size_t cell_count,
    unsigned int stride, unsigned int rows_max, unsigned int scrollback,
    const oc_term_store *store, unsigned int cols, unsigned int rows)
{
    size_t needed;
    unsigned int i;
    if (t == NULL || cells == NULL || stride < OC_TERM_COLS_MIN || stride > OC_TERM_COLS_MAX ||
        rows_max < OC_TERM_ROWS_MIN || rows_max > OC_TERM_ROWS_MAX)
        return 0;
    needed = oc_term_screen_cells(stride, rows_max);
    if (needed == 0U || cell_count < needed) return 0;
    memset(t, 0, sizeof(*t));
    t->stride = stride;
    t->rows_max = rows_max;
    if (store != NULL) t->store = *store;
    if (scrollback > OC_TERM_SCROLLBACK_MAX) scrollback = OC_TERM_SCROLLBACK_MAX;
    t->scrollback_capacity = t->store.alloc != NULL ? scrollback : 0U;
    t->ring_lines = rows_max;
    t->ring = cells;
    t->alt = cells + (size_t)t->ring_lines * stride;
    t->scratch = t->alt + (size_t)rows_max * stride;
    if (cols < OC_TERM_COLS_MIN) cols = OC_TERM_COLS_MIN;
    if (cols > stride) cols = stride;
    if (rows < OC_TERM_ROWS_MIN) rows = OC_TERM_ROWS_MIN;
    if (rows > rows_max) rows = rows_max;
    t->cols = cols;
    t->rows = rows;
    reset_modes(t);
    for (i = 0U; i < t->ring_lines; i++) clear_cells_default(ring_line(t, i), 0U, stride);
    for (i = 0U; i < rows_max; i++) clear_cells_default(t->alt + (size_t)i * stride, 0U, stride);
    clear_cells_default(t->scratch, 0U, stride);
    t->all_dirty = 1;
    return 1;
}

/* --- Scrolling --------------------------------------------------------- */

static void copy_row(oc_term_screen *t, unsigned int to, unsigned int from)
{
    memcpy(row_cells(t, to), row_cells(t, from), (size_t)t->stride * sizeof(oc_term_cell));
}

static void scroll_up(oc_term_screen *t, unsigned int top, unsigned int bottom, unsigned int n)
{
    unsigned int height;
    unsigned int y;
    if (top > bottom || bottom >= t->rows) return;
    height = bottom - top + 1U;
    if (n > height) n = height;
    if (n == 0U) return;
    if (!t->alt_active && top == 0U && bottom == t->rows - 1U) {
        unsigned int i;
        for (i = 0U; i < n; i++) {
            history_push(t, row_cells(t, 0U));
            t->top = (t->top + 1U) % t->ring_lines;
            t->scrolled++;
            clear_cells(t, row_cells(t, t->rows - 1U), 0U, t->stride);
            if (t->view_offset > 0U) {
                if (t->view_offset < t->scrollback) t->view_offset++;
                t->all_dirty = 1;
            } else {
                damage_scroll_up(t);
            }
        }
        return;
    }
    for (y = top; y + n <= bottom; y++) copy_row(t, y, y + n);
    for (y = bottom + 1U - n; y <= bottom; y++) clear_cells(t, row_cells(t, y), 0U, t->stride);
    mark_rows(t, top, bottom);
}

static void scroll_down(oc_term_screen *t, unsigned int top, unsigned int bottom, unsigned int n)
{
    unsigned int height;
    unsigned int y;
    if (top > bottom || bottom >= t->rows) return;
    height = bottom - top + 1U;
    if (n > height) n = height;
    if (n == 0U) return;
    for (y = bottom; y >= top + n; y--) {
        copy_row(t, y, y - n);
        if (y == 0U) break;
    }
    for (y = top; y < top + n; y++) clear_cells(t, row_cells(t, y), 0U, t->stride);
    mark_rows(t, top, bottom);
}

static void index_down(oc_term_screen *t)
{
    if (t->cy == t->scroll_bottom) scroll_up(t, t->scroll_top, t->scroll_bottom, 1U);
    else if (t->cy + 1U < t->rows) t->cy++;
}

static void reverse_index(oc_term_screen *t)
{
    if (t->cy == t->scroll_top) scroll_down(t, t->scroll_top, t->scroll_bottom, 1U);
    else if (t->cy > 0U) t->cy--;
}

/* --- Characters -------------------------------------------------------- */

static unsigned char dec_graphic(unsigned char c)
{
    switch (c) {
    case '`': return (unsigned char)'+';
    case 'a': return (unsigned char)'#';
    case 'f': return (unsigned char)0xB0;
    case 'g': return (unsigned char)0xB1;
    case 'j': case 'k': case 'l': case 'm': case 'n':
    case 't': case 'u': case 'v': case 'w':
        return (unsigned char)'+';
    case 'o': case 'p': case 'q': case 'r': case 's':
        return (unsigned char)'-';
    case 'x': return (unsigned char)'|';
    case 'y': return (unsigned char)'<';
    case 'z': return (unsigned char)'>';
    case '{': return (unsigned char)'p';
    case '|': return (unsigned char)'#';
    case '}': return (unsigned char)0xA3;
    case '~': return (unsigned char)0xB7;
    default: return c;
    }
}

static int in_range(unsigned long c, unsigned long low, unsigned long high)
{
    return c >= low && c <= high;
}

unsigned char oc_term_glyph(unsigned long c, unsigned int *width)
{
    unsigned int w;
    unsigned char g;
    w = 1U;
    if (c < 0x20UL || c == 0x7FUL || in_range(c, 0x80UL, 0x9FUL)) {
        w = 0U;
        g = (unsigned char)' ';
    } else if (c < 0x7FUL || in_range(c, 0xA0UL, 0xFFUL)) {
        g = (unsigned char)c;
    } else if (in_range(c, 0x0300UL, 0x036FUL) || in_range(c, 0x1AB0UL, 0x1AFFUL) ||
        in_range(c, 0x1DC0UL, 0x1DFFUL) || in_range(c, 0x20D0UL, 0x20FFUL) ||
        in_range(c, 0xFE20UL, 0xFE2FUL) || in_range(c, 0x200BUL, 0x200FUL) ||
        in_range(c, 0x2060UL, 0x2064UL) || in_range(c, 0xFE00UL, 0xFE0FUL) ||
        c == 0xFEFFUL || c == 0x00ADUL || in_range(c, 0xE0100UL, 0xE01EFUL)) {
        w = 0U;
        g = (unsigned char)' ';
    } else if (in_range(c, 0x2500UL, 0x257FUL)) {
        switch (c) {
        case 0x2500UL: case 0x2501UL: case 0x2504UL: case 0x2505UL: case 0x2508UL:
        case 0x2509UL: case 0x254CUL: case 0x254DUL: case 0x2550UL: case 0x2574UL:
        case 0x2576UL: case 0x2578UL: case 0x257AUL: case 0x257CUL: case 0x257EUL:
            g = (unsigned char)'-';
            break;
        case 0x2502UL: case 0x2503UL: case 0x2506UL: case 0x2507UL: case 0x250AUL:
        case 0x250BUL: case 0x254EUL: case 0x254FUL: case 0x2551UL: case 0x2575UL:
        case 0x2577UL: case 0x2579UL: case 0x257BUL: case 0x257DUL: case 0x257FUL:
            g = (unsigned char)'|';
            break;
        case 0x2571UL: g = (unsigned char)'/'; break;
        case 0x2572UL: g = (unsigned char)'\\'; break;
        case 0x2573UL: g = (unsigned char)'X'; break;
        default: g = (unsigned char)'+'; break;
        }
    } else if (in_range(c, 0x2580UL, 0x259FUL)) {
        g = (unsigned char)'#';
    } else if (in_range(c, 0x2010UL, 0x2015UL) || c == 0x2212UL) {
        g = (unsigned char)'-';
    } else if (in_range(c, 0x2018UL, 0x201BUL) || c == 0x2032UL) {
        g = (unsigned char)'\'';
    } else if (in_range(c, 0x201CUL, 0x201FUL) || c == 0x2033UL) {
        g = (unsigned char)'"';
    } else if (c == 0x2026UL) {
        g = (unsigned char)'.';
    } else if (c == 0x2022UL || c == 0x2219UL || c == 0x22C5UL || c == 0x25CFUL || c == 0x2027UL) {
        g = (unsigned char)0xB7;
    } else if (c == 0x2190UL || c == 0x25C0UL || c == 0x25C4UL || c == 0x2264UL || c == 0x276EUL) {
        g = (unsigned char)'<';
    } else if (c == 0x2192UL || c == 0x25B6UL || c == 0x25BAUL || c == 0x2265UL || c == 0x276FUL ||
        c == 0x279CUL || c == 0x27A4UL) {
        g = (unsigned char)'>';
    } else if (c == 0x2191UL || c == 0x25B2UL) {
        g = (unsigned char)'^';
    } else if (c == 0x2193UL || c == 0x25BCUL) {
        g = (unsigned char)'v';
    } else if (c == 0x20ACUL) {
        g = (unsigned char)'E';
    } else if (c == 0x2713UL || c == 0x2714UL || c == 0x2717UL || c == 0x2718UL || c == 0x2715UL) {
        g = (unsigned char)(c <= 0x2714UL ? '*' : 'x');
    } else if (c == 0x2122UL) {
        g = (unsigned char)'T';
    } else if (c == 0x2260UL) {
        g = (unsigned char)'#';
    } else if (in_range(c, 0x1100UL, 0x115FUL) || in_range(c, 0x2E80UL, 0x303EUL) ||
        in_range(c, 0x3041UL, 0x33FFUL) || in_range(c, 0x3400UL, 0x4DBFUL) ||
        in_range(c, 0x4E00UL, 0x9FFFUL) || in_range(c, 0xA000UL, 0xA4CFUL) ||
        in_range(c, 0xAC00UL, 0xD7A3UL) || in_range(c, 0xF900UL, 0xFAFFUL) ||
        in_range(c, 0xFE30UL, 0xFE4FUL) || in_range(c, 0xFF00UL, 0xFF60UL) ||
        in_range(c, 0xFFE0UL, 0xFFE6UL) || in_range(c, 0x1F300UL, 0x1F64FUL) ||
        in_range(c, 0x1F680UL, 0x1F6FFUL) || in_range(c, 0x1F900UL, 0x1F9FFUL) ||
        in_range(c, 0x1FA70UL, 0x1FAFFUL) || in_range(c, 0x20000UL, 0x3FFFDUL)) {
        w = 2U;
        g = (unsigned char)'?';
    } else {
        g = (unsigned char)'?';
    }
    if (width != NULL) *width = w;
    return g;
}

static void put_cell(oc_term_screen *t, unsigned char ch, unsigned int width, unsigned char attr,
    unsigned char fg, unsigned char bg)
{
    oc_term_cell *cells;
    if (width == 0U) return;
    if (width > t->cols) width = 1U;
    if (t->wrap_pending && t->autowrap) {
        /* The row goes on in the next one (a copy joins them, B-W15). */
        cells = row_cells(t, t->cy);
        cells[t->cols - 1U].attr |= (unsigned char)OC_TERM_ATTR_WRAPPED;
        t->cx = 0U;
        index_down(t);
    }
    t->wrap_pending = 0;
    if (width == 2U && t->cx + 1U >= t->cols) {
        /* No room for both halves: wrap first (like xterm). */
        if (t->autowrap) {
            cells = row_cells(t, t->cy);
            blank_cell(t, &cells[t->cx]);
            /* The blank left behind is padding, not text: a copy skips
             * it like a wide character's right half. */
            cells[t->cx].attr |= (unsigned char)OC_TERM_ATTR_WIDE_TAIL;
            cells[t->cols - 1U].attr |= (unsigned char)OC_TERM_ATTR_WRAPPED;
            mark_row(t, t->cy);
            t->cx = 0U;
            index_down(t);
        } else {
            width = 1U;
        }
    }
    cells = row_cells(t, t->cy);
    if (t->insert_mode) {
        unsigned int x;
        for (x = t->cols - 1U; x >= t->cx + width; x--) cells[x] = cells[x - width];
    }
    cells[t->cx].ch = ch;
    cells[t->cx].attr = attr;
    cells[t->cx].fg = fg;
    cells[t->cx].bg = bg;
    if (width == 2U) {
        cells[t->cx + 1U].ch = (unsigned char)' ';
        cells[t->cx + 1U].attr = (unsigned char)(attr | OC_TERM_ATTR_WIDE_TAIL);
        cells[t->cx + 1U].fg = fg;
        cells[t->cx + 1U].bg = bg;
    }
    mark_row(t, t->cy);
    if (t->cx + width >= t->cols) {
        t->cx = t->cols - 1U;
        t->wrap_pending = t->autowrap;
    } else {
        t->cx += width;
    }
}

/*
 * REP (B-W15, M3): count copies of one single-width cell, written like
 * count put_cell calls (autowrap, insert mode, a wrap pending at the
 * start) but as one run per row: the caller caps count at one row, so a
 * sequence touches at most two rows, and the cost of any input stays a
 * small multiple of its length; nothing is dropped.
 */
static void put_run(oc_term_screen *t, unsigned char ch, unsigned long count)
{
    while (count > 0UL) {
        oc_term_cell *cells;
        unsigned int n;
        unsigned int x;
        if (t->wrap_pending && t->autowrap) {
            cells = row_cells(t, t->cy);
            cells[t->cols - 1U].attr |= (unsigned char)OC_TERM_ATTR_WRAPPED;
            t->cx = 0U;
            index_down(t);
        }
        t->wrap_pending = 0;
        n = t->cols - t->cx;
        if ((unsigned long)n > count) n = (unsigned int)count;
        cells = row_cells(t, t->cy);
        /* Insert mode: what follows moves right by the whole run at once. */
        if (t->insert_mode && t->cx + n < t->cols)
            memmove(&cells[t->cx + n], &cells[t->cx], (size_t)(t->cols - t->cx - n) * sizeof(oc_term_cell));
        for (x = t->cx; x < t->cx + n; x++) {
            cells[x].ch = ch;
            cells[x].attr = t->attr;
            cells[x].fg = t->fg;
            cells[x].bg = t->bg;
        }
        mark_row(t, t->cy);
        count -= (unsigned long)n;
        if (t->cx + n >= t->cols) {
            t->cx = t->cols - 1U;
            t->wrap_pending = t->autowrap;
            /* Without autowrap the rest would only rewrite the last cell
             * with the same cell. */
            if (!t->autowrap) count = 0UL;
        } else {
            t->cx += n;
        }
    }
}

static void print_code_point(oc_term_screen *t, unsigned long c)
{
    unsigned int width;
    unsigned char g;
    if (c < 0x80UL && t->g[t->gl] == CHARSET_DEC) {
        g = dec_graphic((unsigned char)c);
        width = 1U;
    } else {
        g = oc_term_glyph(c, &width);
    }
    if (width == 0U) return;
    t->last_char = g;
    put_cell(t, g, width, t->attr, t->fg, t->bg);
}

/* --- Cursor helpers ---------------------------------------------------- */

static void clamp_cursor(oc_term_screen *t)
{
    if (t->cx >= t->cols) t->cx = t->cols - 1U;
    if (t->cy >= t->rows) t->cy = t->rows - 1U;
}

static void save_cursor(oc_term_screen *t, oc_term_cursor_state *s)
{
    s->x = t->cx;
    s->y = t->cy;
    s->attr = t->attr;
    s->fg = t->fg;
    s->bg = t->bg;
    s->origin_mode = t->origin_mode;
    s->wrap_pending = t->wrap_pending;
    s->g[0] = t->g[0];
    s->g[1] = t->g[1];
    s->gl = t->gl;
}

static void restore_cursor(oc_term_screen *t, const oc_term_cursor_state *s)
{
    t->cx = s->x;
    t->cy = s->y;
    t->attr = s->attr;
    t->fg = s->fg;
    t->bg = s->bg;
    t->origin_mode = s->origin_mode;
    t->wrap_pending = s->wrap_pending;
    t->g[0] = s->g[0];
    t->g[1] = s->g[1];
    t->gl = s->gl > 1U ? 0U : s->gl;
    clamp_cursor(t);
}

static void next_tab(oc_term_screen *t, unsigned int n)
{
    while (n > 0U && t->cx + 1U < t->cols) {
        t->cx++;
        if (t->tabs[t->cx / 8U] & (1U << (t->cx % 8U))) n--;
    }
}

static void previous_tab(oc_term_screen *t, unsigned int n)
{
    while (n > 0U && t->cx > 0U) {
        t->cx--;
        if (t->tabs[t->cx / 8U] & (1U << (t->cx % 8U))) n--;
    }
}

static void control(oc_term_screen *t, unsigned char b)
{
    switch (b) {
    case 0x07:
        t->bells++;
        break;
    case 0x08:
        /* Like xterm: a pending wrap is dropped and the cursor still
         * moves left (readline relies on it at the right margin). */
        t->wrap_pending = 0;
        if (t->cx > 0U) t->cx--;
        break;
    case 0x09:
        t->wrap_pending = 0;
        next_tab(t, 1U);
        break;
    case 0x0A:
    case 0x0B:
    case 0x0C:
        t->wrap_pending = 0;
        index_down(t);
        break;
    case 0x0D:
        t->wrap_pending = 0;
        t->cx = 0U;
        break;
    case 0x0E:
        t->gl = 1U;
        break;
    case 0x0F:
        t->gl = 0U;
        break;
    default:
        break;
    }
}

/* --- Erase ------------------------------------------------------------- */

static void erase_in_line(oc_term_screen *t, unsigned int y, unsigned int from, unsigned int to)
{
    if (to > t->cols) to = t->cols;
    if (from >= to) return;
    clear_cells(t, row_cells(t, y), from, to);
    mark_row(t, y);
}

static void erase_display(oc_term_screen *t, unsigned int mode)
{
    unsigned int y;
    t->wrap_pending = 0;
    if (mode == 0U) {
        erase_in_line(t, t->cy, t->cx, t->cols);
        for (y = t->cy + 1U; y < t->rows; y++) erase_in_line(t, y, 0U, t->cols);
    } else if (mode == 1U) {
        for (y = 0U; y < t->cy; y++) erase_in_line(t, y, 0U, t->cols);
        erase_in_line(t, t->cy, 0U, t->cx + 1U);
    } else if (mode == 2U) {
        for (y = 0U; y < t->rows; y++) erase_in_line(t, y, 0U, t->cols);
    } else if (mode == 3U) {
        oc_term_screen_clear_scrollback(t);
    }
}

void oc_term_screen_clear_scrollback(oc_term_screen *t)
{
    if (t == NULL) return;
    history_release_all(t);
    t->all_dirty = 1;
}

/* --- Replies ----------------------------------------------------------- */

static void reply_text(oc_term_screen *t, const char *text)
{
    size_t length = strlen(text);
    if (t->reply_length + length > OC_TERM_REPLY_CAPACITY) return;
    memcpy(t->reply + t->reply_length, text, length);
    t->reply_length += (unsigned int)length;
}

static void append_number(char *output, unsigned int value)
{
    char digits[8];
    unsigned int count = 0U;
    size_t length = strlen(output);
    do {
        digits[count++] = (char)('0' + value % 10U);
        value /= 10U;
    } while (value != 0U && count < sizeof(digits));
    while (count > 0U) output[length++] = digits[--count];
    output[length] = '\0';
}

size_t oc_term_screen_take_reply(oc_term_screen *t, char *output, size_t capacity)
{
    size_t length;
    if (t == NULL || output == NULL) return 0U;
    length = t->reply_length;
    if (length > capacity) length = capacity;
    memcpy(output, t->reply, length);
    memmove(t->reply, t->reply + length, t->reply_length - length);
    t->reply_length -= (unsigned int)length;
    return length;
}

/* --- SGR --------------------------------------------------------------- */

static const unsigned char ansi_rgb[16][3] = {
    { 0, 0, 0 }, { 205, 0, 0 }, { 0, 205, 0 }, { 205, 205, 0 },
    { 0, 0, 238 }, { 205, 0, 205 }, { 0, 205, 205 }, { 229, 229, 229 },
    { 127, 127, 127 }, { 255, 0, 0 }, { 0, 255, 0 }, { 255, 255, 0 },
    { 92, 92, 255 }, { 255, 0, 255 }, { 0, 255, 255 }, { 255, 255, 255 }
};

static unsigned char nearest_ansi(unsigned int r, unsigned int g, unsigned int b)
{
    unsigned long best = 0xFFFFFFFFUL;
    unsigned int i;
    unsigned char chosen = 0U;
    for (i = 0U; i < 16U; i++) {
        long dr = (long)r - (long)ansi_rgb[i][0];
        long dg = (long)g - (long)ansi_rgb[i][1];
        long db = (long)b - (long)ansi_rgb[i][2];
        unsigned long d = (unsigned long)(dr * dr * 3L + dg * dg * 4L + db * db * 2L);
        if (d < best) {
            best = d;
            chosen = (unsigned char)i;
        }
    }
    return chosen;
}

static unsigned char colour_256(unsigned int n)
{
    if (n < 16U) return (unsigned char)n;
    if (n < 232U) {
        unsigned int i = n - 16U;
        unsigned int r = i / 36U, g = (i / 6U) % 6U, b = i % 6U;
        return nearest_ansi(r ? 55U + 40U * r : 0U, g ? 55U + 40U * g : 0U, b ? 55U + 40U * b : 0U);
    }
    if (n < 256U) {
        unsigned int v = 8U + 10U * (n - 232U);
        return nearest_ansi(v, v, v);
    }
    return (unsigned char)OC_TERM_COLOUR_DEFAULT;
}

/* Extended colour at params[*i] (38 or 48 already read); advances *i. */
static unsigned char extended_colour(oc_term_screen *t, unsigned int *i, int *ok)
{
    unsigned int j = *i + 1U;
    unsigned int sub[6];
    unsigned int count = 0U;
    *ok = 0;
    if (j < t->param_count && t->param_colon[j]) {
        while (j < t->param_count && t->param_colon[j] && count < 6U) sub[count++] = t->params[j++];
        while (j < t->param_count && t->param_colon[j]) j++;
        *i = j - 1U;
        if (count >= 2U && sub[0] == 5U) {
            *ok = 1;
            return colour_256(sub[1]);
        }
        if (count >= 4U && sub[0] == 2U) {
            unsigned int base = count >= 5U ? 2U : 1U;
            *ok = 1;
            return nearest_ansi(sub[base] & 255U, sub[base + 1U] & 255U, sub[base + 2U] & 255U);
        }
        return (unsigned char)OC_TERM_COLOUR_DEFAULT;
    }
    if (j < t->param_count && t->params[j] == 5U && j + 1U < t->param_count) {
        *i = j + 1U;
        *ok = 1;
        return colour_256(t->params[j + 1U]);
    }
    if (j < t->param_count && t->params[j] == 2U && j + 3U < t->param_count) {
        *i = j + 3U;
        *ok = 1;
        return nearest_ansi(t->params[j + 1U] & 255U, t->params[j + 2U] & 255U, t->params[j + 3U] & 255U);
    }
    *i = t->param_count;
    return (unsigned char)OC_TERM_COLOUR_DEFAULT;
}

static void select_graphic(oc_term_screen *t)
{
    unsigned int i;
    if (t->param_count == 0U) {
        t->attr = 0U;
        t->fg = t->bg = (unsigned char)OC_TERM_COLOUR_DEFAULT;
        return;
    }
    for (i = 0U; i < t->param_count; i++) {
        unsigned int p = t->params[i];
        int ok;
        unsigned char colour;
        if (p == 0U) {
            t->attr = 0U;
            t->fg = t->bg = (unsigned char)OC_TERM_COLOUR_DEFAULT;
        } else if (p == 1U) {
            t->attr |= OC_TERM_ATTR_BOLD;
        } else if (p == 4U) {
            t->attr |= OC_TERM_ATTR_UNDERLINE;
        } else if (p == 7U) {
            t->attr |= OC_TERM_ATTR_REVERSE;
        } else if (p == 8U) {
            t->attr |= OC_TERM_ATTR_CONCEAL;
        } else if (p == 21U || p == 22U) {
            t->attr &= (unsigned char)~OC_TERM_ATTR_BOLD;
        } else if (p == 24U) {
            t->attr &= (unsigned char)~OC_TERM_ATTR_UNDERLINE;
        } else if (p == 27U) {
            t->attr &= (unsigned char)~OC_TERM_ATTR_REVERSE;
        } else if (p == 28U) {
            t->attr &= (unsigned char)~OC_TERM_ATTR_CONCEAL;
        } else if (p >= 30U && p <= 37U) {
            t->fg = (unsigned char)(p - 30U);
        } else if (p == 38U) {
            colour = extended_colour(t, &i, &ok);
            if (ok) t->fg = colour;
        } else if (p == 39U) {
            t->fg = (unsigned char)OC_TERM_COLOUR_DEFAULT;
        } else if (p >= 40U && p <= 47U) {
            t->bg = (unsigned char)(p - 40U);
        } else if (p == 48U) {
            colour = extended_colour(t, &i, &ok);
            if (ok) t->bg = colour;
        } else if (p == 49U) {
            t->bg = (unsigned char)OC_TERM_COLOUR_DEFAULT;
        } else if (p >= 90U && p <= 97U) {
            t->fg = (unsigned char)(p - 90U + 8U);
        } else if (p >= 100U && p <= 107U) {
            t->bg = (unsigned char)(p - 100U + 8U);
        } else if (p == 58U) {
            /* Underline colour: skip its arguments. */
            (void)extended_colour(t, &i, &ok);
        }
        /* 2 faint, 3 italic, 5/6 blink, 9 strike and the rest: ignored. */
    }
}

/* --- Modes ------------------------------------------------------------- */

static void enter_alt(oc_term_screen *t, int clear)
{
    unsigned int y;
    if (!t->alt_active) {
        t->alt_active = 1;
        t->view_offset = 0U;
    }
    if (clear)
        for (y = 0U; y < t->rows; y++) clear_cells(t, row_cells(t, y), 0U, t->stride);
    t->all_dirty = 1;
}

static void leave_alt(oc_term_screen *t)
{
    if (!t->alt_active) return;
    t->alt_active = 0;
    t->all_dirty = 1;
}

static void cursor_home(oc_term_screen *t)
{
    t->cx = 0U;
    t->cy = t->origin_mode ? t->scroll_top : 0U;
    t->wrap_pending = 0;
}

static void dec_mode(oc_term_screen *t, unsigned int mode, int set)
{
    switch (mode) {
    case 1U: t->app_cursor = set; break;
    case 5U:
        if (t->reverse_screen != set) t->all_dirty = 1;
        t->reverse_screen = set;
        break;
    case 6U:
        t->origin_mode = set;
        cursor_home(t);
        break;
    case 7U:
        t->autowrap = set;
        if (!set) t->wrap_pending = 0;
        break;
    case 25U:
        t->cursor_visible = set;
        break;
    case 47U:
    case 1047U:
        if (set) enter_alt(t, mode == 1047U);
        else {
            if (mode == 1047U && t->alt_active) {
                unsigned int y;
                for (y = 0U; y < t->rows; y++) clear_cells(t, row_cells(t, y), 0U, t->stride);
            }
            leave_alt(t);
        }
        break;
    case 1048U:
        if (set) save_cursor(t, &t->saved);
        else restore_cursor(t, &t->saved);
        break;
    case 1049U:
        if (set) {
            save_cursor(t, &t->saved_alt);
            enter_alt(t, 1);
        } else {
            leave_alt(t);
            restore_cursor(t, &t->saved_alt);
        }
        break;
    case 2004U:
        t->bracketed_paste = set;
        break;
    default:
        break;
    }
}

/* --- CSI dispatch ------------------------------------------------------ */

static unsigned int param(const oc_term_screen *t, unsigned int index, unsigned int fallback)
{
    if (index >= t->param_count || t->params[index] == 0U) return fallback;
    return t->params[index];
}

static void cursor_to(oc_term_screen *t, unsigned int row, unsigned int col)
{
    unsigned int top = t->origin_mode ? t->scroll_top : 0U;
    unsigned int bottom = t->origin_mode ? t->scroll_bottom : t->rows - 1U;
    unsigned long y = (unsigned long)top + row;
    if (y > bottom) y = bottom;
    t->cy = (unsigned int)y;
    t->cx = col >= t->cols ? t->cols - 1U : col;
    t->wrap_pending = 0;
}

static void insert_chars(oc_term_screen *t, unsigned int n)
{
    oc_term_cell *cells = row_cells(t, t->cy);
    unsigned int x;
    if (n > t->cols - t->cx) n = t->cols - t->cx;
    for (x = t->cols - 1U; x >= t->cx + n; x--) cells[x] = cells[x - n];
    clear_cells(t, cells, t->cx, t->cx + n);
    mark_row(t, t->cy);
}

static void delete_chars(oc_term_screen *t, unsigned int n)
{
    oc_term_cell *cells = row_cells(t, t->cy);
    unsigned int x;
    if (n > t->cols - t->cx) n = t->cols - t->cx;
    for (x = t->cx; x + n < t->cols; x++) cells[x] = cells[x + n];
    clear_cells(t, cells, t->cols - n, t->cols);
    mark_row(t, t->cy);
}

static void csi_dispatch(oc_term_screen *t, unsigned char f)
{
    unsigned int n;
    unsigned int i;
    char buffer[32];
    if (t->intermediate != 0) {
        if (t->intermediate == '!' && f == 'p') {
            /* DECSTR soft reset. */
            t->attr = 0U;
            t->fg = t->bg = (unsigned char)OC_TERM_COLOUR_DEFAULT;
            t->scroll_top = 0U;
            t->scroll_bottom = t->rows - 1U;
            t->origin_mode = 0;
            t->autowrap = 1;
            t->insert_mode = 0;
            t->cursor_visible = 1;
            t->app_cursor = 0;
            t->app_keypad = 0;
            t->g[0] = t->g[1] = (unsigned char)CHARSET_ASCII;
            t->gl = 0U;
        }
        return;
    }
    if (t->private_marker == '?') {
        if (f == 'h' || f == 'l') {
            for (i = 0U; i < t->param_count; i++) dec_mode(t, t->params[i], f == 'h');
        } else if (f == 'J') {
            erase_display(t, param(t, 0U, 0U) > 2U ? 0U : param(t, 0U, 0U));
        } else if (f == 'K') {
            n = param(t, 0U, 0U);
            if (n == 0U) erase_in_line(t, t->cy, t->cx, t->cols);
            else if (n == 1U) erase_in_line(t, t->cy, 0U, t->cx + 1U);
            else if (n == 2U) erase_in_line(t, t->cy, 0U, t->cols);
        } else if (f == 'n' && param(t, 0U, 0U) == 6U) {
            strcpy(buffer, "\033[?");
            append_number(buffer, t->cy + 1U - (t->origin_mode ? t->scroll_top : 0U));
            strcat(buffer, ";");
            append_number(buffer, t->cx + 1U);
            strcat(buffer, "R");
            reply_text(t, buffer);
        }
        return;
    }
    if (t->private_marker == '>') {
        if (f == 'c' && param(t, 0U, 0U) == 0U) reply_text(t, "\033[>0;10;0c");
        return;
    }
    if (t->private_marker != 0) return;
    switch (f) {
    case '@':
        insert_chars(t, param(t, 0U, 1U));
        t->wrap_pending = 0;
        break;
    case 'A': {
        unsigned int limit = t->cy >= t->scroll_top ? t->scroll_top : 0U;
        n = param(t, 0U, 1U);
        t->cy = t->cy - limit > n ? t->cy - n : limit;
        t->wrap_pending = 0;
        break;
    }
    case 'B':
    case 'e': {
        unsigned int limit = t->cy <= t->scroll_bottom ? t->scroll_bottom : t->rows - 1U;
        n = param(t, 0U, 1U);
        t->cy = limit - t->cy > n ? t->cy + n : limit;
        t->wrap_pending = 0;
        break;
    }
    case 'C':
    case 'a':
        n = param(t, 0U, 1U);
        t->cx = t->cols - 1U - t->cx > n ? t->cx + n : t->cols - 1U;
        t->wrap_pending = 0;
        break;
    case 'D':
        n = param(t, 0U, 1U);
        t->cx = t->cx > n ? t->cx - n : 0U;
        t->wrap_pending = 0;
        break;
    case 'E':
    case 'F': {
        n = param(t, 0U, 1U);
        if (f == 'E') {
            unsigned int limit = t->cy <= t->scroll_bottom ? t->scroll_bottom : t->rows - 1U;
            t->cy = limit - t->cy > n ? t->cy + n : limit;
        } else {
            unsigned int limit = t->cy >= t->scroll_top ? t->scroll_top : 0U;
            t->cy = t->cy - limit > n ? t->cy - n : limit;
        }
        t->cx = 0U;
        t->wrap_pending = 0;
        break;
    }
    case 'G':
    case '`':
        n = param(t, 0U, 1U) - 1U;
        t->cx = n >= t->cols ? t->cols - 1U : n;
        t->wrap_pending = 0;
        break;
    case 'H':
    case 'f':
        cursor_to(t, param(t, 0U, 1U) - 1U, param(t, 1U, 1U) - 1U);
        break;
    case 'I':
        t->wrap_pending = 0;
        next_tab(t, param(t, 0U, 1U));
        break;
    case 'Z':
        t->wrap_pending = 0;
        previous_tab(t, param(t, 0U, 1U));
        break;
    case 'J':
        erase_display(t, param(t, 0U, 0U));
        break;
    case 'K':
        n = param(t, 0U, 0U);
        t->wrap_pending = 0;
        if (n == 0U) erase_in_line(t, t->cy, t->cx, t->cols);
        else if (n == 1U) erase_in_line(t, t->cy, 0U, t->cx + 1U);
        else if (n == 2U) erase_in_line(t, t->cy, 0U, t->cols);
        break;
    case 'L':
        if (t->cy >= t->scroll_top && t->cy <= t->scroll_bottom) {
            scroll_down(t, t->cy, t->scroll_bottom, param(t, 0U, 1U));
            t->cx = 0U;
        }
        t->wrap_pending = 0;
        break;
    case 'M':
        if (t->cy >= t->scroll_top && t->cy <= t->scroll_bottom) {
            int full = !t->alt_active && t->cy == 0U && t->scroll_bottom == t->rows - 1U;
            if (full) {
                /* Deleting from the top line is not scrolling into the
                 * scrollback: move lines inside the screen instead. */
                unsigned int y;
                n = param(t, 0U, 1U);
                if (n > t->rows) n = t->rows;
                for (y = 0U; y + n < t->rows; y++) copy_row(t, y, y + n);
                for (y = t->rows - n; y < t->rows; y++) clear_cells(t, row_cells(t, y), 0U, t->stride);
                mark_rows(t, 0U, t->rows - 1U);
            } else {
                scroll_up(t, t->cy, t->scroll_bottom, param(t, 0U, 1U));
            }
            t->cx = 0U;
        }
        t->wrap_pending = 0;
        break;
    case 'P':
        delete_chars(t, param(t, 0U, 1U));
        t->wrap_pending = 0;
        break;
    case 'S':
        scroll_up(t, t->scroll_top, t->scroll_bottom, param(t, 0U, 1U));
        break;
    case 'T':
        if (t->param_count <= 1U) scroll_down(t, t->scroll_top, t->scroll_bottom, param(t, 0U, 1U));
        break;
    case 'X': {
        n = param(t, 0U, 1U);
        erase_in_line(t, t->cy, t->cx, t->cols - t->cx > n ? t->cx + n : t->cols);
        t->wrap_pending = 0;
        break;
    }
    case 'b': {
        /* REP (B-W15): at most one row per sequence (programs repeat a
         * character within a line), written as one run (M3): a dense
         * redraw is never cut short, and a stream of REPs (binary output)
         * costs at most one row of cell stores per sequence. */
        unsigned long count = param(t, 0U, 1U);
        if (count > (unsigned long)t->cols) count = (unsigned long)t->cols;
        put_run(t, t->last_char ? t->last_char : (unsigned char)' ', count);
        break;
    }
    case 'c':
        if (param(t, 0U, 0U) == 0U) reply_text(t, "\033[?1;2c");
        break;
    case 'd':
        cursor_to(t, param(t, 0U, 1U) - 1U, t->cx);
        break;
    case 'g':
        n = param(t, 0U, 0U);
        if (n == 0U) t->tabs[t->cx / 8U] &= (unsigned char)~(1U << (t->cx % 8U));
        else if (n == 3U) memset(t->tabs, 0, sizeof(t->tabs));
        break;
    case 'h':
    case 'l':
        for (i = 0U; i < t->param_count; i++)
            if (t->params[i] == 4U) t->insert_mode = f == 'h';
        break;
    case 'm':
        select_graphic(t);
        break;
    case 'n':
        n = param(t, 0U, 0U);
        if (n == 5U) {
            reply_text(t, "\033[0n");
        } else if (n == 6U) {
            strcpy(buffer, "\033[");
            append_number(buffer, t->cy + 1U - (t->origin_mode ? t->scroll_top : 0U));
            strcat(buffer, ";");
            append_number(buffer, t->cx + 1U);
            strcat(buffer, "R");
            reply_text(t, buffer);
        }
        break;
    case 'r': {
        unsigned int top = param(t, 0U, 1U) - 1U;
        unsigned int bottom = param(t, 1U, t->rows) - 1U;
        if (bottom >= t->rows) bottom = t->rows - 1U;
        if (top < bottom) {
            t->scroll_top = top;
            t->scroll_bottom = bottom;
            cursor_home(t);
        }
        break;
    }
    case 's':
        if (t->param_count == 0U) save_cursor(t, &t->saved);
        break;
    case 'u':
        if (t->param_count == 0U) restore_cursor(t, &t->saved);
        break;
    default:
        /* 't' (window manipulation and reports) and the rest: ignored. */
        break;
    }
}

/* --- OSC --------------------------------------------------------------- */

static void finish_osc(oc_term_screen *t)
{
    unsigned int i;
    unsigned int number;
    unsigned int out;
    unsigned long code;
    unsigned int need;
    if (t->osc_overflow) {
        t->dropped_strings++;
        return;
    }
    number = 0U;
    for (i = 0U; i < t->osc_length && t->osc[i] >= '0' && t->osc[i] <= '9'; i++) {
        number = number * 10U + (unsigned int)(t->osc[i] - '0');
        if (number > 9999U) break;
    }
    if (i >= t->osc_length || t->osc[i] != ';' || (number != 0U && number != 2U) || i == 0U) {
        t->dropped_strings++;
        return;
    }
    i++;
    out = 0U;
    code = 0UL;
    need = 0U;
    for (; i < t->osc_length && out + 1U < OC_TERM_TITLE_CAPACITY; i++) {
        unsigned char b = (unsigned char)t->osc[i];
        unsigned int width;
        unsigned char g;
        if (need > 0U) {
            if ((b & 0xC0U) == 0x80U) {
                code = (code << 6) | (unsigned long)(b & 0x3FU);
                if (--need > 0U) continue;
            } else {
                need = 0U;
                code = 0xFFFDUL;
                i--;
            }
        } else if (b < 0x80U) {
            code = b;
        } else if (b >= 0xC2U && b <= 0xDFU) {
            code = b & 0x1FU;
            need = 1U;
            continue;
        } else if (b >= 0xE0U && b <= 0xEFU) {
            code = b & 0x0FU;
            need = 2U;
            continue;
        } else if (b >= 0xF0U && b <= 0xF4U) {
            code = b & 0x07U;
            need = 3U;
            continue;
        } else {
            code = 0xFFFDUL;
        }
        g = oc_term_glyph(code, &width);
        if (width == 0U) continue;
        t->title[out++] = (char)g;
    }
    t->title[out] = '\0';
    t->title_changed = 1;
}

/* --- Feed -------------------------------------------------------------- */

static void csi_start(oc_term_screen *t)
{
    t->state = ST_CSI;
    t->param_count = 0U;
    t->param_open = 0;
    t->param_overflow = 0;
    t->private_marker = 0;
    t->intermediate = 0;
    memset(t->params, 0, sizeof(t->params));
    memset(t->param_colon, 0, sizeof(t->param_colon));
}

static void esc_dispatch(oc_term_screen *t, unsigned char b)
{
    t->state = ST_GROUND;
    switch (b) {
    case '[': csi_start(t); break;
    case ']':
        t->state = ST_OSC;
        t->osc_length = 0U;
        t->osc_overflow = 0;
        break;
    case 'P': case 'X': case '^': case '_':
        t->state = ST_STRING;
        t->dropped_strings++;
        break;
    case '(': t->charset_slot = 0U; t->state = ST_CHARSET; break;
    case ')': t->charset_slot = 1U; t->state = ST_CHARSET; break;
    case '*': case '+': case '-': case '.': case '/':
        t->charset_slot = 2U;
        t->state = ST_CHARSET;
        break;
    case '#': t->state = ST_ESC_HASH; break;
    case '%': t->state = ST_ESC_PERCENT; break;
    case '7': save_cursor(t, &t->saved); break;
    case '8': restore_cursor(t, &t->saved); break;
    case 'D': t->wrap_pending = 0; index_down(t); break;
    case 'E': t->wrap_pending = 0; t->cx = 0U; index_down(t); break;
    case 'M': t->wrap_pending = 0; reverse_index(t); break;
    case 'H': t->tabs[t->cx / 8U] |= (unsigned char)(1U << (t->cx % 8U)); break;
    case 'c': oc_term_screen_reset(t); break;
    case '=': t->app_keypad = 1; break;
    case '>': t->app_keypad = 0; break;
    default: break;
    }
}

static void feed_byte(oc_term_screen *t, unsigned char b)
{
    /* Controls that act in every state. */
    if (b == 0x18U || b == 0x1AU) {
        if (t->state == ST_GROUND && t->utf8_need > 0U) {
            t->utf8_need = 0U;
            print_code_point(t, 0xFFFDUL);
        }
        t->state = ST_GROUND;
        return;
    }
    switch (t->state) {
    case ST_GROUND:
        if (t->utf8_need > 0U) {
            if ((b & 0xC0U) == 0x80U) {
                t->utf8_code = (t->utf8_code << 6) | (unsigned long)(b & 0x3FU);
                if (--t->utf8_need == 0U) {
                    unsigned long c = t->utf8_code;
                    if (c < t->utf8_min || (c >= 0xD800UL && c <= 0xDFFFUL) || c > 0x10FFFFUL)
                        c = 0xFFFDUL;
                    print_code_point(t, c);
                }
                return;
            }
            t->utf8_need = 0U;
            print_code_point(t, 0xFFFDUL);
        }
        if (b == 0x1BU) t->state = ST_ESC;
        else if (b < 0x20U) control(t, b);
        else if (b < 0x7FU) print_code_point(t, b);
        else if (b == 0x7FU) { /* DEL: ignored */ }
        else if (b >= 0xC2U && b <= 0xDFU) { t->utf8_need = 1U; t->utf8_code = b & 0x1FU; t->utf8_min = 0x80UL; }
        else if (b >= 0xE0U && b <= 0xEFU) { t->utf8_need = 2U; t->utf8_code = b & 0x0FU; t->utf8_min = 0x800UL; }
        else if (b >= 0xF0U && b <= 0xF4U) { t->utf8_need = 3U; t->utf8_code = b & 0x07U; t->utf8_min = 0x10000UL; }
        else print_code_point(t, 0xFFFDUL);
        break;
    case ST_ESC:
        if (b == 0x1BU) break;
        if (b < 0x20U) { control(t, b); break; }
        esc_dispatch(t, b);
        break;
    case ST_CSI:
        if (b == 0x1BU) { t->state = ST_ESC; break; }
        if (b < 0x20U) { control(t, b); break; }
        if (b >= '0' && b <= '9') {
            unsigned int idx;
            /* Past the last parameter kept: ignored, the sequence still
             * runs (B-W15). */
            if (t->param_overflow) break;
            if (!t->param_open) {
                if (t->param_count >= OC_TERM_CSI_PARAMS) { t->param_overflow = 1; break; }
                t->param_count++;
                t->param_open = 1;
            }
            idx = t->param_count - 1U;
            t->params[idx] = t->params[idx] * 10U + (unsigned int)(b - '0');
            if (t->params[idx] > PARAM_MAX) t->params[idx] = PARAM_MAX;
        } else if (b == ';' || b == ':') {
            if (t->param_overflow) break;
            if (!t->param_open) {
                if (t->param_count >= OC_TERM_CSI_PARAMS) { t->param_overflow = 1; break; }
                t->param_count++;
            }
            t->param_open = 0;
            if (t->param_count >= OC_TERM_CSI_PARAMS) { t->param_overflow = 1; break; }
            /* The next parameter starts now; a colon makes it a sub-parameter. */
            t->param_count++;
            t->params[t->param_count - 1U] = 0U;
            t->param_colon[t->param_count - 1U] = (unsigned char)(b == ':');
            t->param_open = 1;
        } else if (b >= 0x3CU && b <= 0x3FU) {
            if (t->param_count == 0U && t->private_marker == 0 && t->intermediate == 0)
                t->private_marker = (char)b;
            else
                t->state = ST_CSI_IGNORE;
        } else if (b >= 0x20U && b <= 0x2FU) {
            t->intermediate = (char)b;
        } else if (b >= 0x40U && b <= 0x7EU) {
            t->state = ST_GROUND;
            csi_dispatch(t, b);
        } else {
            t->state = ST_GROUND;
        }
        break;
    case ST_CSI_IGNORE:
        if (b == 0x1BU) t->state = ST_ESC;
        else if (b >= 0x40U && b <= 0x7EU) t->state = ST_GROUND;
        break;
    case ST_OSC:
        if (b == 0x07U) { finish_osc(t); t->state = ST_GROUND; break; }
        if (b == 0x1BU) { t->state = ST_OSC_ESC; break; }
        if (b < 0x20U) break;
        if (t->osc_length < OC_TERM_OSC_CAPACITY) t->osc[t->osc_length++] = (char)b;
        else t->osc_overflow = 1;
        break;
    case ST_OSC_ESC:
        finish_osc(t);
        t->state = ST_GROUND;
        if (b != '\\') {
            t->state = ST_ESC;
            feed_byte(t, b);
        }
        break;
    case ST_STRING:
        if (b == 0x1BU) t->state = ST_STRING_ESC;
        else if (b == 0x07U) t->state = ST_GROUND;
        break;
    case ST_STRING_ESC:
        if (b == '\\') t->state = ST_GROUND;
        else if (b == 0x1BU) t->state = ST_STRING_ESC;
        else t->state = ST_STRING;
        break;
    case ST_CHARSET:
        if (t->charset_slot < 2U)
            t->g[t->charset_slot] = (unsigned char)(b == '0' ? CHARSET_DEC : CHARSET_ASCII);
        t->state = ST_GROUND;
        break;
    case ST_ESC_HASH:
        if (b == '8') {
            unsigned int y;
            unsigned int x;
            for (y = 0U; y < t->rows; y++) {
                oc_term_cell *cells = row_cells(t, y);
                for (x = 0U; x < t->cols; x++) {
                    cells[x].ch = (unsigned char)'E';
                    cells[x].attr = 0U;
                    cells[x].fg = cells[x].bg = (unsigned char)OC_TERM_COLOUR_DEFAULT;
                }
            }
            t->scroll_top = 0U;
            t->scroll_bottom = t->rows - 1U;
            cursor_home(t);
            t->all_dirty = 1;
        }
        t->state = ST_GROUND;
        break;
    default:
        t->state = ST_GROUND;
        break;
    }
}

void oc_term_screen_feed(oc_term_screen *t, const unsigned char *data, size_t length)
{
    size_t i;
    if (t == NULL || data == NULL) return;
    for (i = 0U; i < length; i++) feed_byte(t, data[i]);
}

void oc_term_screen_local(oc_term_screen *t, const char *text)
{
    unsigned char attr, fg, bg;
    unsigned int gl;
    if (t == NULL || text == NULL) return;
    attr = t->attr;
    fg = t->fg;
    bg = t->bg;
    gl = t->gl;
    t->attr = 0U;
    t->fg = t->bg = (unsigned char)OC_TERM_COLOUR_DEFAULT;
    t->gl = 0U;
    for (; *text != '\0'; text++) {
        unsigned char c = (unsigned char)*text;
        if (c == '\n') {
            t->wrap_pending = 0;
            t->cx = 0U;
            index_down(t);
        } else if (c >= 0x20U && c != 0x7FU && (c < 0x80U || c >= 0xA0U)) {
            put_cell(t, c, 1U, 0U, (unsigned char)OC_TERM_COLOUR_DEFAULT,
                (unsigned char)OC_TERM_COLOUR_DEFAULT);
        }
    }
    t->attr = attr;
    t->fg = fg;
    t->bg = bg;
    t->gl = gl;
}

void oc_term_screen_reset(oc_term_screen *t)
{
    unsigned int y;
    if (t == NULL) return;
    t->alt_active = 0;
    reset_modes(t);
    for (y = 0U; y < t->rows; y++) clear_cells(t, row_cells(t, y), 0U, t->stride);
    t->cx = 0U;
    t->cy = 0U;
    t->view_offset = 0U;
    t->title[0] = '\0';
    t->title_changed = 1;
    t->all_dirty = 1;
}

/* --- Resize ------------------------------------------------------------ */

int oc_term_screen_resize(oc_term_screen *t, unsigned int cols, unsigned int rows)
{
    unsigned int old_cols;
    unsigned int old_rows;
    unsigned int i;
    if (t == NULL) return 0;
    if (cols < OC_TERM_COLS_MIN) cols = OC_TERM_COLS_MIN;
    if (cols > t->stride) cols = t->stride;
    if (rows < OC_TERM_ROWS_MIN) rows = OC_TERM_ROWS_MIN;
    if (rows > t->rows_max) rows = t->rows_max;
    if (cols == t->cols && rows == t->rows) return 0;
    old_cols = t->cols;
    old_rows = t->rows;
    if (cols != old_cols) {
        /* Rows are not reflowed: wrap marks of the old width would join
         * the wrong rows (and reappear after a resize back). */
        unsigned int x;
        for (i = 0U; i < t->ring_lines; i++) {
            oc_term_cell *line = ring_line(t, i);
            for (x = 0U; x < t->stride; x++) line[x].attr &= (unsigned char)~OC_TERM_ATTR_WRAPPED;
        }
        for (i = 0U; i < t->rows_max; i++) {
            oc_term_cell *line = t->alt + (size_t)i * t->stride;
            for (x = 0U; x < t->stride; x++) line[x].attr &= (unsigned char)~OC_TERM_ATTR_WRAPPED;
        }
    }
    if (cols > old_cols) {
        for (i = 0U; i < t->ring_lines; i++) clear_cells_default(ring_line(t, i), old_cols, cols);
        for (i = 0U; i < t->rows_max; i++) clear_cells_default(t->alt + (size_t)i * t->stride, old_cols, cols);
    }
    t->cols = cols;
    if (rows < old_rows) {
        /* Keep the cursor line: the lines above it go into the scrollback
         * of the normal screen. */
        unsigned int cursor_y = t->alt_active ? t->saved_alt.y : t->cy;
        unsigned int shift = cursor_y >= rows ? cursor_y - rows + 1U : 0U;
        t->rows = rows;
        if (shift > 0U) {
            for (i = 0U; i < shift; i++) history_push(t, ring_line(t, t->top + i));
            t->top = (t->top + shift) % t->ring_lines;
            t->scrolled++;
            if (t->alt_active) t->saved_alt.y -= shift;
            else t->cy -= shift;
        }
    } else if (rows > old_rows) {
        unsigned int pull = t->scrollback < rows - old_rows ? t->scrollback : rows - old_rows;
        unsigned int y;
        if (t->alt_active) pull = 0U;
        t->top = (t->top + t->ring_lines - pull) % t->ring_lines;
        /* The newest history line becomes the row just above the old top. */
        for (i = pull; i > 0U; i--) history_pop_newest(t, ring_line(t, t->top + i - 1U));
        if (pull > 0U) t->scrolled++;
        t->cy += pull;
        t->saved.y += pull;
        t->rows = rows;
        for (y = old_rows + pull; y < rows; y++)
            clear_cells_default(ring_line(t, t->top + y), 0U, t->stride);
        for (y = old_rows; y < rows; y++) clear_cells_default(t->alt + (size_t)y * t->stride, 0U, t->stride);
    }
    if (cols > old_cols) default_tabs(t, old_cols);
    t->scroll_top = 0U;
    t->scroll_bottom = t->rows - 1U;
    t->wrap_pending = 0;
    clamp_cursor(t);
    if (t->saved.x >= t->cols) t->saved.x = t->cols - 1U;
    if (t->saved.y >= t->rows) t->saved.y = t->rows - 1U;
    if (t->saved_alt.x >= t->cols) t->saved_alt.x = t->cols - 1U;
    if (t->saved_alt.y >= t->rows) t->saved_alt.y = t->rows - 1U;
    if (t->view_offset > t->scrollback) t->view_offset = t->scrollback;
    t->all_dirty = 1;
    return 1;
}

/* --- View -------------------------------------------------------------- */

unsigned int oc_term_screen_view_max(const oc_term_screen *t)
{
    if (t == NULL || t->alt_active) return 0U;
    return t->scrollback;
}

int oc_term_screen_view_set(oc_term_screen *t, unsigned int offset)
{
    unsigned int limit;
    if (t == NULL) return 0;
    limit = oc_term_screen_view_max(t);
    if (offset > limit) offset = limit;
    if (offset == t->view_offset) return 0;
    t->view_offset = offset;
    t->all_dirty = 1;
    return 1;
}

int oc_term_screen_view_scroll(oc_term_screen *t, long lines)
{
    long target;
    if (t == NULL) return 0;
    target = (long)t->view_offset + lines;
    if (target < 0L) target = 0L;
    return oc_term_screen_view_set(t, (unsigned int)(target > 65535L ? 65535L : target));
}

const oc_term_cell *oc_term_screen_row(const oc_term_screen *t, unsigned int y)
{
    if (t == NULL || y >= t->rows) return NULL;
    if (t->alt_active) return t->alt + (size_t)y * t->stride;
    if (y >= t->view_offset)
        return t->ring + (size_t)((t->top + y - t->view_offset) % t->ring_lines) * t->stride;
    history_expand(t, t->scrollback - t->view_offset + y, t->scratch);
    return t->scratch;
}

size_t oc_term_screen_text(const oc_term_screen *t, unsigned int x0, unsigned int y0,
    unsigned int x1, unsigned int y1, char *output, size_t capacity)
{
    size_t length;
    unsigned int y;
    int joined;
    if (output == NULL || capacity == 0U) return 0U;
    output[0] = '\0';
    if (t == NULL || y0 >= t->rows) return 0U;
    if (y1 >= t->rows) {
        y1 = t->rows - 1U;
        x1 = t->cols - 1U;
    }
    if (y1 < y0 || (y1 == y0 && x1 < x0)) return 0U;
    length = 0U;
    joined = 0;
    for (y = y0; y <= y1; y++) {
        const oc_term_cell *cells = oc_term_screen_row(t, y);
        unsigned int from = y == y0 ? x0 : 0U;
        unsigned int to = y == y1 ? x1 + 1U : t->cols;
        size_t row_start;
        unsigned int x;
        int wrapped;
        if (to > t->cols) to = t->cols;
        /* A row the text only wrapped out of goes on without a break and
         * keeps its trailing blanks (B-W15). */
        wrapped = to == t->cols && (cells[t->cols - 1U].attr & OC_TERM_ATTR_WRAPPED) != 0;
        if (y > y0 && !joined) {
            if (length + 1U >= capacity) break;
            output[length++] = '\n';
        }
        row_start = length;
        for (x = from; x < to; x++) {
            if (cells[x].attr & OC_TERM_ATTR_WIDE_TAIL) continue;
            if (length + 1U >= capacity) break;
            output[length++] = (char)cells[x].ch;
        }
        if (!wrapped)
            while (length > row_start && output[length - 1U] == ' ') length--;
        joined = wrapped;
        if (length + 1U >= capacity) break;
    }
    output[length] = '\0';
    return length;
}
