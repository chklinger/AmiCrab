/*
 * The terminal window's screen (1.0.17): printing and wrapping, the
 * scrollback ring and the view, UTF-8 to Latin-1 (split sequences, wide,
 * combining and invalid input), cursor addressing, erase, insert/delete,
 * scroll regions, SGR colours (16, 256, direct, colon forms), the
 * alternate screen, DEC graphics, tabs, the title and the strings that
 * are dropped (OSC 52, DCS), the only replies (DA, DSR), resize, damage
 * for blit scrolling, text for the clipboard, and a fuzz run with random
 * bytes and sizes that must keep every invariant.
 *
 * 1.0.19: the scrollback as a history allocated on demand (long wrapped
 * status-like output with its first line still retrievable beyond 256
 * lines, rollover, the reader's place, a new capacity while reading, the
 * resize round trip, the alternate screen, two screens, ED 2/ED 3/RIS,
 * low memory down to none, and every byte given back).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_term_screen.h"

static unsigned int failures;
static unsigned int checks;

#define CHECK(condition) check((condition) != 0, #condition, __LINE__)

static void check(int ok, const char *text, int line)
{
    checks++;
    if (ok) return;
    failures++;
    printf("FAIL line %d: %s\n", line, text);
}

#define STRIDE 100U
#define ROWS_MAX 40U
#define SCROLLBACK 50U
static oc_term_cell storage[(ROWS_MAX * 2U + 1U) * STRIDE];
static oc_term_screen screen;
static int screen_ready;

/* The store: malloc with a budget, counting what is out. */
typedef struct test_store {
    unsigned long budget;
    unsigned long outstanding;
    unsigned long peak;
    unsigned long allocs;
    unsigned long refused;
} test_store;

static test_store heap = { ~0UL, 0UL, 0UL, 0UL, 0UL };

static void *store_alloc(void *user, size_t bytes)
{
    test_store *store = (test_store *)user;
    void *block;
    if (bytes > store->budget || store->outstanding > store->budget - bytes) {
        store->refused++;
        return NULL;
    }
    block = malloc(bytes);
    if (block == NULL) return NULL;
    store->outstanding += (unsigned long)bytes;
    if (store->outstanding > store->peak) store->peak = store->outstanding;
    store->allocs++;
    return block;
}

static void store_release(void *user, void *block, size_t bytes)
{
    test_store *store = (test_store *)user;
    store->outstanding -= (unsigned long)bytes;
    free(block);
}

static oc_term_store make_store(test_store *store)
{
    oc_term_store s;
    s.alloc = store_alloc;
    s.release = store_release;
    s.user = store;
    return s;
}

static void setup_lines(unsigned int cols, unsigned int rows, unsigned int scrollback)
{
    oc_term_store store = make_store(&heap);
    if (screen_ready) oc_term_screen_free(&screen);
    CHECK(heap.outstanding == 0UL);
    heap.budget = ~0UL;
    heap.peak = 0UL;
    heap.allocs = 0UL;
    heap.refused = 0UL;
    CHECK(oc_term_screen_init(&screen, storage, sizeof(storage) / sizeof(storage[0]), STRIDE, ROWS_MAX,
        scrollback, &store, cols, rows));
    screen_ready = 1;
}

static void setup(unsigned int cols, unsigned int rows)
{
    setup_lines(cols, rows, SCROLLBACK);
}

static void feed(const char *text)
{
    oc_term_screen_feed(&screen, (const unsigned char *)text, strlen(text));
}

static const char *row(unsigned int y)
{
    static char text[STRIDE + 1U];
    const oc_term_cell *cells = oc_term_screen_row(&screen, y);
    unsigned int x;
    unsigned int n = 0U;
    if (cells == NULL) return "<none>";
    for (x = 0U; x < screen.cols; x++) text[n++] = (char)cells[x].ch;
    while (n > 0U && text[n - 1U] == ' ') n--;
    text[n] = '\0';
    return text;
}

/* prefix, the decimal number, suffix (no sprintf: deprecated on the host). */
static void numbered(char *output, const char *prefix, unsigned int n, const char *suffix)
{
    char digits[12];
    unsigned int count = 0U;
    size_t length;
    strcpy(output, prefix);
    length = strlen(output);
    do {
        digits[count++] = (char)('0' + n % 10U);
        n /= 10U;
    } while (n != 0U);
    while (count > 0U) output[length++] = digits[--count];
    output[length] = '\0';
    strcat(output, suffix);
}

static const oc_term_cell *cell(unsigned int x, unsigned int y)
{
    return &oc_term_screen_row(&screen, y)[x];
}

static void test_storage(void)
{
    oc_term_screen local;
    oc_term_store store = make_store(&heap);
    /* Only the two screens and the scratch line: no scrollback up front. */
    CHECK(oc_term_screen_cells(STRIDE, ROWS_MAX) == (ROWS_MAX * 2U + 1U) * STRIDE);
    CHECK(oc_term_screen_cells(0U, 10U) == 0U);
    CHECK(oc_term_screen_cells(STRIDE, OC_TERM_ROWS_MAX + 1U) == 0U);
    CHECK(!oc_term_screen_init(&local, storage, 10U, STRIDE, ROWS_MAX, SCROLLBACK, &store, 80U, 24U));
    CHECK(!oc_term_screen_init(&local, storage, sizeof(storage) / sizeof(storage[0]), 300U, ROWS_MAX, 0U,
        &store, 80U, 24U));
    /* Without a store there is no scrollback; a capacity is clamped. */
    CHECK(oc_term_screen_init(&local, storage, sizeof(storage) / sizeof(storage[0]), STRIDE, ROWS_MAX, 100U,
        NULL, 80U, 24U) && local.scrollback_capacity == 0U);
    CHECK(oc_term_screen_init(&local, storage, sizeof(storage) / sizeof(storage[0]), STRIDE, ROWS_MAX, 70000U,
        &store, 80U, 24U) && local.scrollback_capacity == OC_TERM_SCROLLBACK_MAX);
    CHECK(heap.outstanding == 0UL);
    setup(500U, 500U);
    CHECK(heap.allocs == 0UL);
    CHECK(screen.cols == STRIDE && screen.rows == ROWS_MAX);
    setup(0U, 0U);
    CHECK(screen.cols == OC_TERM_COLS_MIN && screen.rows == OC_TERM_ROWS_MIN);
}

static void test_print_and_wrap(void)
{
    setup(10U, 4U);
    feed("hello");
    CHECK(strcmp(row(0U), "hello") == 0);
    CHECK(screen.cx == 5U && screen.cy == 0U);
    feed("\r\nworld");
    CHECK(strcmp(row(1U), "world") == 0);
    feed("\r\n0123456789");
    /* The cursor waits at the margin until the next character. */
    CHECK(screen.cx == 9U && screen.cy == 2U && screen.wrap_pending);
    feed("X");
    CHECK(strcmp(row(2U), "0123456789") == 0 && strcmp(row(3U), "X") == 0);
    /* Backspace at the margin moves left like xterm. */
    setup(10U, 4U);
    feed("0123456789\b");
    CHECK(screen.cx == 8U && !screen.wrap_pending);
    /* No autowrap: the last column is overwritten. */
    setup(10U, 4U);
    feed("\033[?7l0123456789AB");
    CHECK(strcmp(row(0U), "012345678B") == 0 && screen.cy == 0U);
}

static void test_scrollback_and_view(void)
{
    unsigned int i;
    char line[16];
    setup(20U, 5U);
    for (i = 0U; i < 12U; i++) {
        numbered(line, "line ", i, "\r\n");
        feed(line);
    }
    /* 12 lines and an empty one: 8 went into the scrollback. */
    CHECK(screen.scrollback == 8U);
    CHECK(strcmp(row(0U), "line 8") == 0 && strcmp(row(3U), "line 11") == 0 && strcmp(row(4U), "") == 0);
    CHECK(oc_term_screen_view_max(&screen) == 8U);
    CHECK(oc_term_screen_view_scroll(&screen, 3L));
    CHECK(strcmp(row(0U), "line 5") == 0);
    /* New output keeps the view on the same lines. */
    feed("line 12\r\n");
    CHECK(screen.view_offset == 4U && strcmp(row(0U), "line 5") == 0);
    CHECK(oc_term_screen_view_scroll(&screen, 1000L));
    CHECK(screen.view_offset == 9U && strcmp(row(0U), "line 0") == 0);
    CHECK(!oc_term_screen_view_scroll(&screen, 1L));
    CHECK(oc_term_screen_view_set(&screen, 0U));
    CHECK(strcmp(row(0U), "line 9") == 0);
    /* The ring never holds more than its capacity. */
    for (i = 0U; i < 200U; i++) feed("x\r\n");
    CHECK(screen.scrollback == SCROLLBACK);
    feed("\033[3J");
    CHECK(screen.scrollback == 0U && oc_term_screen_view_max(&screen) == 0U);
}

static void test_utf8(void)
{
    static const unsigned char split_a[] = { 'a', 0xC3 };
    static const unsigned char split_b[] = { 0xA4, 'b', 0xE2, 0x82 };
    static const unsigned char split_c[] = { 0xAC, 'c' };
    static const unsigned char invalid[] = { 0xFF, 'x', 0xC3, 'y', 0xED, 0xA0, 0x80, 'z' };
    unsigned int width;
    setup(20U, 3U);
    oc_term_screen_feed(&screen, split_a, sizeof(split_a));
    oc_term_screen_feed(&screen, split_b, sizeof(split_b));
    oc_term_screen_feed(&screen, split_c, sizeof(split_c));
    CHECK(cell(0U, 0U)->ch == 'a' && cell(1U, 0U)->ch == 0xE4 && cell(2U, 0U)->ch == 'b' &&
        cell(3U, 0U)->ch == 'E' && cell(4U, 0U)->ch == 'c');
    setup(20U, 3U);
    oc_term_screen_feed(&screen, invalid, sizeof(invalid));
    CHECK(strcmp(row(0U), "?x?y?z") == 0 || strcmp(row(0U), "?x?y???z") == 0);
    /* Box drawing, quotes, dashes. */
    setup(20U, 3U);
    feed("\xE2\x94\x8C\xE2\x94\x80\xE2\x94\x90\xE2\x94\x82 \xE2\x80\x9Cq\xE2\x80\x9D \xE2\x80\x94");
    CHECK(strcmp(row(0U), "+-+| \"q\" -") == 0);
    /* A wide character takes two cells, a combining mark none. */
    setup(20U, 3U);
    feed("A\xE4\xB8\xAD" "B" "e\xCC\x81" "C");
    CHECK(cell(0U, 0U)->ch == 'A' && cell(1U, 0U)->ch == '?' &&
        (cell(2U, 0U)->attr & OC_TERM_ATTR_WIDE_TAIL) && cell(3U, 0U)->ch == 'B' &&
        cell(4U, 0U)->ch == 'e' && cell(5U, 0U)->ch == 'C' && screen.cx == 6U);
    /* At the last column a wide character wraps first. */
    setup(5U, 3U);
    feed("abcd\xF0\x9F\x98\x80");
    CHECK(strcmp(row(0U), "abcd") == 0 && cell(0U, 1U)->ch == '?' && screen.cy == 1U && screen.cx == 2U);
    CHECK(oc_term_glyph(0x263AUL, &width) == '?' && width == 1U);
    CHECK(oc_term_glyph(0x00E9UL, &width) == 0xE9 && width == 1U);
    CHECK(oc_term_glyph(0x200BUL, &width) == ' ' && width == 0U);
    CHECK(oc_term_glyph(0x1F600UL, &width) == '?' && width == 2U);
    CHECK(oc_term_glyph(0x0085UL, &width) == ' ' && width == 0U);
}

static void test_cursor_and_erase(void)
{
    setup(10U, 5U);
    feed("aaaaaaaaaa\r\nbbbbbbbbbb\r\ncccccccccc\r\ndddddddddd");
    feed("\033[2;3H");
    CHECK(screen.cy == 1U && screen.cx == 2U);
    feed("\033[K");
    CHECK(strcmp(row(1U), "bb") == 0);
    feed("\033[1K");
    CHECK(strcmp(row(1U), "") == 0);
    feed("\033[3;5H\033[1J");
    CHECK(strcmp(row(0U), "") == 0 && strcmp(row(2U), "     ccccc") == 0 && strcmp(row(3U), "dddddddddd") == 0);
    feed("\033[J");
    CHECK(strcmp(row(2U), "") == 0 && strcmp(row(3U), "") == 0);
    feed("\033[H\033[2J");
    CHECK(screen.cx == 0U && screen.cy == 0U);
    feed("\033[99;99H");
    CHECK(screen.cx == 9U && screen.cy == 4U);
    feed("\033[2A\033[3D");
    CHECK(screen.cy == 2U && screen.cx == 6U);
    feed("\033[10C\033[10B");
    CHECK(screen.cx == 9U && screen.cy == 4U);
    feed("\033[4G\033[2d");
    CHECK(screen.cx == 3U && screen.cy == 1U);
    feed("\033[E");
    CHECK(screen.cx == 0U && screen.cy == 2U);
    /* Save and restore. */
    feed("\033[3;4H\0337\033[H\0338");
    CHECK(screen.cy == 2U && screen.cx == 3U);
    feed("\033[s\033[1;1H\033[u");
    CHECK(screen.cy == 2U && screen.cx == 3U);
    /* Erase uses the current background (BCE). */
    feed("\033[44m\033[2K\033[0m");
    CHECK(cell(0U, 2U)->bg == 4U && cell(9U, 2U)->bg == 4U);
}

static void test_insert_delete(void)
{
    setup(10U, 5U);
    feed("abcdefghij");
    feed("\033[1;3H\033[2@");
    CHECK(strcmp(row(0U), "ab  cdefgh") == 0);
    feed("\033[3P");
    CHECK(strcmp(row(0U), "abdefgh") == 0);
    feed("\033[2X");
    CHECK(strcmp(row(0U), "ab  fgh") == 0);
    setup(10U, 5U);
    feed("1\r\n2\r\n3\r\n4\r\n5");
    feed("\033[2;1H\033[L");
    CHECK(strcmp(row(1U), "") == 0 && strcmp(row(2U), "2") == 0 && strcmp(row(4U), "4") == 0);
    feed("\033[2M");
    CHECK(strcmp(row(1U), "3") == 0 && strcmp(row(2U), "4") == 0 && strcmp(row(4U), "") == 0);
    /* Deleting the top line does not feed the scrollback. */
    feed("\033[H\033[M");
    CHECK(screen.scrollback == 0U && strcmp(row(0U), "3") == 0);
    /* Insert mode. */
    setup(10U, 2U);
    feed("abc\033[1;2H\033[4hXY\033[4l");
    CHECK(strcmp(row(0U), "aXYbc") == 0);
    /* REP repeats the last character. */
    setup(10U, 2U);
    feed("z\033[3b");
    CHECK(strcmp(row(0U), "zzzz") == 0);
}

static void test_scroll_region(void)
{
    setup(10U, 6U);
    feed("0\r\n1\r\n2\r\n3\r\n4\r\n5");
    feed("\033[2;4r");
    CHECK(screen.scroll_top == 1U && screen.scroll_bottom == 3U && screen.cx == 0U && screen.cy == 0U);
    feed("\033[4;1H\n");
    CHECK(strcmp(row(0U), "0") == 0 && strcmp(row(1U), "2") == 0 && strcmp(row(2U), "3") == 0 &&
        strcmp(row(3U), "") == 0 && strcmp(row(4U), "4") == 0 && strcmp(row(5U), "5") == 0);
    CHECK(screen.scrollback == 0U);
    feed("\033[2;1H\033M");
    CHECK(strcmp(row(1U), "") == 0 && strcmp(row(2U), "2") == 0 && strcmp(row(3U), "3") == 0);
    feed("\033[S");
    CHECK(strcmp(row(1U), "2") == 0);
    feed("\033[T");
    CHECK(strcmp(row(1U), "") == 0 && strcmp(row(2U), "2") == 0);
    /* Origin mode addresses inside the region. */
    feed("\033[?6h\033[1;1H");
    CHECK(screen.cy == 1U);
    feed("\033[9;1H");
    CHECK(screen.cy == 3U);
    feed("\033[?6l\033[r");
    CHECK(screen.scroll_top == 0U && screen.scroll_bottom == 5U);
}

static void test_sgr(void)
{
    setup(20U, 3U);
    feed("\033[31ma\033[1;34mb\033[0mc\033[7md\033[27;4me\033[24;8mf\033[28m");
    CHECK(cell(0U, 0U)->fg == 1U && cell(0U, 0U)->attr == 0U);
    CHECK(cell(1U, 0U)->fg == 4U && (cell(1U, 0U)->attr & OC_TERM_ATTR_BOLD));
    CHECK(cell(2U, 0U)->fg == OC_TERM_COLOUR_DEFAULT && cell(2U, 0U)->attr == 0U);
    CHECK(cell(3U, 0U)->attr == OC_TERM_ATTR_REVERSE);
    CHECK(cell(4U, 0U)->attr == OC_TERM_ATTR_UNDERLINE);
    CHECK(cell(5U, 0U)->attr == OC_TERM_ATTR_CONCEAL);
    feed("\033[0m\033[38;5;196mg\033[38;2;0;255;0mh\033[48;5;21mi\033[38:5:226mj\033[38:2::255:0:255mk");
    CHECK(cell(6U, 0U)->fg == 9U);
    CHECK(cell(7U, 0U)->fg == 10U);
    CHECK(cell(8U, 0U)->bg == 4U || cell(8U, 0U)->bg == 12U);
    CHECK(cell(9U, 0U)->fg == 11U);
    CHECK(cell(10U, 0U)->fg == 13U);
    feed("\033[92;103ml\033[39;49mm\033[mn");
    CHECK(cell(11U, 0U)->fg == 10U && cell(11U, 0U)->bg == 11U);
    CHECK(cell(12U, 0U)->fg == OC_TERM_COLOUR_DEFAULT && cell(12U, 0U)->bg == OC_TERM_COLOUR_DEFAULT);
    /* Grey ramp and unknown parameters. */
    feed("\033[38;5;232mo\033[38;5;255mp\033[3;5;9;53mq");
    CHECK(cell(14U, 0U)->fg == 0U && cell(15U, 0U)->fg == 7U && cell(16U, 0U)->ch == 'q');
    /* A truncated extended colour is ignored safely. */
    feed("\033[38;5mr\033[38;2;1mz");
    CHECK(cell(17U, 0U)->ch == 'r' && cell(18U, 0U)->ch == 'z');
}

static void test_alt_screen(void)
{
    setup(10U, 3U);
    feed("main\r\nline");
    feed("\033[?1049h");
    CHECK(screen.alt_active && strcmp(row(0U), "") == 0 && strcmp(row(1U), "") == 0);
    feed("\033[Hfull");
    CHECK(strcmp(row(0U), "full") == 0);
    CHECK(oc_term_screen_view_max(&screen) == 0U);
    feed("\033[?1049l");
    CHECK(!screen.alt_active && strcmp(row(0U), "main") == 0 && strcmp(row(1U), "line") == 0);
    CHECK(screen.cy == 1U && screen.cx == 4U);
    feed("\033[?47hX\033[?47l");
    CHECK(strcmp(row(0U), "main") == 0);
}

static void test_charsets_and_tabs(void)
{
    setup(20U, 3U);
    feed("\033(0lqqk\033(B x");
    CHECK(strcmp(row(0U), "+--+ x") == 0);
    feed("\r\n\033)0\016x\017x");
    CHECK(strcmp(row(1U), "|x") == 0);
    setup(30U, 2U);
    feed("a\tb\tc");
    CHECK(cell(8U, 0U)->ch == 'b' && cell(16U, 0U)->ch == 'c');
    feed("\033[3g\r\tz");
    CHECK(screen.cx == 29U || cell(29U, 0U)->ch == 'z');
    setup(30U, 2U);
    feed("\033[5G\033H\r\tq\033[Z");
    CHECK(cell(4U, 0U)->ch == 'q' && screen.cx == 4U);
    feed("\033#8");
    CHECK(strcmp(row(1U), "EEEEEEEEEEEEEEEEEEEEEEEEEEEEEE") == 0);
}

static void test_strings_title_replies(void)
{
    char reply[64];
    size_t n;
    setup(20U, 3U);
    feed("\033]0;T\xC3\xA4tel\007a");
    CHECK(screen.title_changed && strcmp(screen.title, "T\xE4tel") == 0 && cell(0U, 0U)->ch == 'a');
    screen.title_changed = 0;
    feed("\033]2;Second\033\\b");
    CHECK(strcmp(screen.title, "Second") == 0 && cell(1U, 0U)->ch == 'b');
    /* OSC 52 (clipboard) and others are dropped. */
    screen.title_changed = 0;
    feed("\033]52;c;aGVsbG8=\007c\033]8;;http://x\033\\d\033]11;?\007e");
    CHECK(!screen.title_changed && strcmp(row(0U), "abcde") == 0 && screen.dropped_strings >= 3U);
    feed("\033Pq#0;2;0;0;0\033\\f\033_apc\033\\g\033^pm\033\\h");
    CHECK(strcmp(row(0U), "abcdefgh") == 0);
    /* An over-long title is dropped, not cut into the text. */
    {
        char longer[200];
        unsigned int i;
        strcpy(longer, "\033]0;");
        for (i = 0U; i < 150U; i++) strcat(longer, "x");
        strcat(longer, "\007i");
        screen.title_changed = 0;
        feed(longer);
        CHECK(!screen.title_changed && cell(8U, 0U)->ch == 'i');
    }
    /* Only DA and DSR are answered; window reports are not. */
    feed("\033[c\033[>c\033[5n\033[2;3H\033[6n\033[14t\033[18t\033[21t");
    n = oc_term_screen_take_reply(&screen, reply, sizeof(reply) - 1U);
    reply[n] = '\0';
    CHECK(strcmp(reply, "\033[?1;2c\033[>0;10;0c\033[0n\033[2;3R") == 0);
    CHECK(oc_term_screen_take_reply(&screen, reply, sizeof(reply)) == 0U);
    /* BEL only counts. */
    feed("\007\007");
    CHECK(screen.bells == 2U);
    /* CAN aborts a sequence. */
    feed("\033[31\030j");
    CHECK(cell(2U, 1U)->ch == 'j' && cell(2U, 1U)->fg == OC_TERM_COLOUR_DEFAULT);
    /* Modes. */
    feed("\033[?1h\033[?2004h\033[?25l\033=");
    CHECK(screen.app_cursor && screen.bracketed_paste && !screen.cursor_visible && screen.app_keypad);
    feed("\033[?1l\033[?2004l\033[?25h\033>");
    CHECK(!screen.app_cursor && !screen.bracketed_paste && screen.cursor_visible && !screen.app_keypad);
}

static void test_resize(void)
{
    unsigned int i;
    char line[16];
    setup(20U, 6U);
    for (i = 0U; i < 6U; i++) {
        numbered(line, i ? "\r\n" : "", i, "");
        feed(line);
    }
    CHECK(screen.cy == 5U);
    CHECK(oc_term_screen_resize(&screen, 20U, 3U));
    /* The cursor line stays; lines above it go into the scrollback. */
    CHECK(screen.rows == 3U && screen.cy == 2U && strcmp(row(2U), "5") == 0 && screen.scrollback == 3U);
    CHECK(oc_term_screen_resize(&screen, 20U, 6U));
    /* They come back when the window grows again. */
    CHECK(screen.scrollback == 0U && strcmp(row(0U), "0") == 0 && strcmp(row(5U), "5") == 0 && screen.cy == 5U);
    CHECK(oc_term_screen_resize(&screen, 4U, 6U));
    CHECK(screen.cols == 4U);
    feed("\033[1;1Habcdefg");
    CHECK(strcmp(row(0U), "abcd") == 0 && strcmp(row(1U), "efg") == 0);
    CHECK(oc_term_screen_resize(&screen, 10U, 6U));
    /* Columns beyond the old width come back blank. */
    CHECK(strcmp(row(0U), "abcd") == 0);
    CHECK(!oc_term_screen_resize(&screen, 10U, 6U));
    CHECK(oc_term_screen_resize(&screen, 1000U, 1000U) && screen.cols == STRIDE && screen.rows == ROWS_MAX);
    feed("\033[2;5r");
    CHECK(oc_term_screen_resize(&screen, 30U, 10U) && screen.scroll_top == 0U && screen.scroll_bottom == 9U);
}

static void test_damage(void)
{
    unsigned char rows[ROWS_MAX];
    unsigned int scroll;
    unsigned int i;
    setup(10U, 4U);
    CHECK(oc_term_screen_take_damage(&screen, &scroll, rows) && scroll == 0U && rows[0] && rows[3]);
    CHECK(!oc_term_screen_take_damage(&screen, &scroll, rows));
    feed("a");
    CHECK(oc_term_screen_take_damage(&screen, &scroll, rows) && scroll == 0U && rows[0] && !rows[1]);
    feed("\033[4;1Hb\r\n");
    CHECK(oc_term_screen_take_damage(&screen, &scroll, rows) && scroll == 1U);
    /* Row 3 got b, then the screen moved up: b's row is now 2, and the
     * new bottom row is blank. */
    CHECK(!rows[0] && !rows[1] && rows[2] && rows[3]);
    for (i = 0U; i < 10U; i++) feed("\r\n");
    CHECK(oc_term_screen_take_damage(&screen, &scroll, rows) && scroll == 0U && rows[0] && rows[3]);
    /* A region scroll is redrawn, not blitted. */
    feed("\033[2;3r\033[3;1H\n");
    CHECK(oc_term_screen_take_damage(&screen, &scroll, rows) && scroll == 0U && rows[1] && rows[2] && !rows[3]);
}

static void test_text(void)
{
    char text[256];
    setup(10U, 3U);
    feed("hello   \r\n  world\r\nlast");
    CHECK(oc_term_screen_text(&screen, 0U, 0U, 9U, 2U, text, sizeof(text)) == strlen("hello\n  world\nlast"));
    CHECK(strcmp(text, "hello\n  world\nlast") == 0);
    CHECK(oc_term_screen_text(&screen, 2U, 1U, 4U, 1U, text, sizeof(text)) == 3U && strcmp(text, "wor") == 0);
    CHECK(oc_term_screen_text(&screen, 3U, 0U, 1U, 1U, text, sizeof(text)) == 3U && strcmp(text, "lo\n") == 0);
    CHECK(oc_term_screen_text(&screen, 5U, 1U, 1U, 1U, text, sizeof(text)) == 0U);
    CHECK(oc_term_screen_text(&screen, 0U, 0U, 9U, 2U, text, 4U) == 3U && strcmp(text, "hel") == 0);
    oc_term_screen_local(&screen, "\nHi \xE4 ok\n");
    CHECK(strcmp(row(1U), "Hi \xE4 ok") == 0 && strcmp(row(0U), "last") == 0);
}

static unsigned long seed = 12345UL;
static unsigned int next_random(void)
{
    seed = seed * 1103515245UL + 12345UL;
    return (unsigned int)((seed >> 16) & 0x7FFFU);
}

/* B-W15: many CSI parameters, REP bounded, copy joins wrapped rows. */
static void test_review_b_w15(void)
{
    char text[256];
    char sequence[256];
    unsigned int i;
    /* 20 parameters (more than the old 16): the sequence still acts. */
    setup(10U, 3U);
    strcpy(sequence, "\033[");
    for (i = 0U; i < 18U; i++) strcat(sequence, "0;");
    strcat(sequence, "1;31mX");
    feed(sequence);
    CHECK(strcmp(row(0U), "X") == 0 && (cell(0U, 0U)->attr & OC_TERM_ATTR_BOLD) && cell(0U, 0U)->fg == 1U);
    /* Beyond the kept parameters: the rest is ignored, nothing printed. */
    setup(10U, 3U);
    strcpy(sequence, "\033[1m\033[");
    for (i = 0U; i < 40U; i++) strcat(sequence, "0;");
    strcat(sequence, "31mY");
    feed(sequence);
    CHECK(strcmp(row(0U), "Y") == 0 && cell(0U, 0U)->attr == 0U && cell(0U, 0U)->fg == OC_TERM_COLOUR_DEFAULT);
    setup(10U, 3U);
    strcpy(sequence, "\033[2;3");
    for (i = 0U; i < 40U; i++) strcat(sequence, ";7");
    strcat(sequence, "HZ");
    feed(sequence);
    CHECK(strcmp(row(1U), "  Z") == 0);
    /* REP: one row per sequence at most. */
    setup(10U, 3U);
    feed("z\033[65535b");
    CHECK(strcmp(row(0U), "zzzzzzzzzz") == 0 && strcmp(row(1U), "z") == 0 && strcmp(row(2U), "") == 0);
    /* Never cut short within a feed call (M3): 1 + 13 rows + 3 cells. */
    setup(10U, 3U);
    strcpy(sequence, "z");
    for (i = 0U; i < 13U; i++) strcat(sequence, "\033[10b");
    strcat(sequence, "\033[3b");
    feed(sequence);
    CHECK(screen.cx == 4U && screen.cy == 2U && strcmp(row(2U), "zzzz") == 0 && strcmp(row(1U), "zzzzzzzzzz") == 0);
    /* Copy: a row the text wrapped out of goes on without a break, its
     * blanks kept; a real line end stays one. */
    setup(10U, 3U);
    feed("0123456789abc\r\nend");
    CHECK(oc_term_screen_text(&screen, 0U, 0U, 9U, 2U, text, sizeof(text)) == 17U &&
        strcmp(text, "0123456789abc\nend") == 0);
    setup(10U, 3U);
    feed("hello     world");
    CHECK(oc_term_screen_text(&screen, 0U, 0U, 9U, 1U, text, sizeof(text)) == 15U &&
        strcmp(text, "hello     world") == 0);
    /* A full row ended by CR LF is no wrap. */
    setup(10U, 3U);
    feed("0123456789\r\nxy");
    CHECK(oc_term_screen_text(&screen, 0U, 0U, 9U, 1U, text, sizeof(text)) == 13U &&
        strcmp(text, "0123456789\nxy") == 0);
    /* Erasing the end of a wrapped row ends the join. */
    setup(10U, 3U);
    feed("0123456789abc\033[1;10H\033[K");
    CHECK(oc_term_screen_text(&screen, 0U, 0U, 9U, 1U, text, sizeof(text)) == 13U &&
        strcmp(text, "012345678\nabc") == 0);
    /* The mark survives the history. */
    setup_lines(10U, 2U, 50U);
    feed("0123456789abcdef\r\nend\r\nmore");
    CHECK(oc_term_screen_view_set(&screen, oc_term_screen_view_max(&screen)));
    CHECK(oc_term_screen_text(&screen, 0U, 0U, 9U, 1U, text, sizeof(text)) == 16U &&
        strcmp(text, "0123456789abcdef") == 0);
    CHECK(oc_term_screen_view_set(&screen, 0U));
    /* Not drawn: the mark changes no colour or style bit. */
    CHECK((OC_TERM_ATTR_WRAPPED & (OC_TERM_ATTR_BOLD | OC_TERM_ATTR_UNDERLINE | OC_TERM_ATTR_REVERSE |
        OC_TERM_ATTR_CONCEAL | OC_TERM_ATTR_WIDE_TAIL)) == 0U);
}

/* The cells, cursor and wrap state of the screen, for comparisons. */
typedef struct screen_state {
    oc_term_cell cells[ROWS_MAX][STRIDE];
    unsigned int cx, cy;
    int wrap_pending;
    unsigned int scrollback;
} screen_state;

static void snapshot(screen_state *state)
{
    unsigned int y;
    memset(state, 0, sizeof(*state));
    for (y = 0U; y < screen.rows; y++)
        memcpy(state->cells[y], oc_term_screen_row(&screen, y), (size_t)screen.cols * sizeof(oc_term_cell));
    state->cx = screen.cx;
    state->cy = screen.cy;
    state->wrap_pending = screen.wrap_pending;
    state->scrollback = screen.scrollback;
}

/* REP must leave exactly what the same characters printed one by one
 * leave (it is written as one run per row now, M3). */
static int rep_matches(unsigned int cols, const char *before, const char *with_rep, const char *printed)
{
    static screen_state a, b;
    setup(cols, 3U);
    feed(before);
    feed(with_rep);
    snapshot(&a);
    setup(cols, 3U);
    feed(before);
    feed(printed);
    snapshot(&b);
    return memcmp(&a, &b, sizeof(a)) == 0;
}

static void test_review_m3(void)
{
    static char chunk[8192];
    char piece[32];
    size_t length;
    unsigned int frame;
    unsigned int frames;
    unsigned int y;
    int all;
    /* REP as a run is exactly the characters one by one. */
    CHECK(rep_matches(10U, "", "z\033[4b", "zzzzz"));
    CHECK(rep_matches(10U, "abcdefgh", "z\033[9b", "zzzzzzzzzz"));
    CHECK(rep_matches(10U, "0123456789", "z\033[5b", "zzzzzz"));
    CHECK(rep_matches(10U, "\033[3;8H", "z\033[10b", "zzzzzzzzzzz"));
    CHECK(rep_matches(10U, "\033[?7labcdefg", "z\033[9b", "zzzzzzzzzz"));
    CHECK(rep_matches(10U, "abcdefgh\r\033[4h", "X\033[3b", "XXXX"));
    CHECK(rep_matches(10U, "abcdefgh\r\033[2C\033[4h", "X\033[9b", "XXXXXXXXXX"));
    CHECK(rep_matches(10U, "\033[1;31;44m", "Q\033[12b", "QQQQQQQQQQQ"));
    CHECK(rep_matches(10U, "\033[2;3r\033[3;9H", "y\033[10b", "yyyyyyyyyyy"));
    /* A dense redraw (every row one character and REP, ESC [ H first)
     * many times in one 8 KiB call: the last frame is on the screen in
     * full (formerly only four screens' worth of REP was written). */
    setup(80U, 24U);
    length = 0U;
    frames = 0U;
    for (frame = 0U; length + 24U * 16U + 8U < sizeof(chunk); frame++) {
        memcpy(chunk + length, "\033[H", 3U);
        length += 3U;
        for (y = 0U; y < 24U; y++) {
            numbered(piece, "\033[", y + 1U, ";1H");
            memcpy(chunk + length, piece, strlen(piece));
            length += strlen(piece);
            chunk[length++] = (char)('A' + frame % 26U);
            memcpy(chunk + length, "\033[79b", 6U);
            length += 6U;
        }
        frames++;
    }
    CHECK(frames > 20U && length <= sizeof(chunk));
    oc_term_screen_feed(&screen, (const unsigned char *)chunk, length);
    all = 1;
    for (y = 0U; y < 24U; y++) {
        unsigned int x;
        const oc_term_cell *cells = oc_term_screen_row(&screen, y);
        for (x = 0U; x < 80U; x++)
            if (cells[x].ch != (unsigned char)('A' + (frames - 1U) % 26U)) all = 0;
    }
    CHECK(all);
    /* A wide character that wrapped leaves padding, never copied (the
     * text is one line). */
    {
        char text[64];
        setup(5U, 3U);
        feed("abcd\xF0\x9F\x98\x80" "e");
        CHECK((cell(4U, 0U)->attr & OC_TERM_ATTR_WIDE_TAIL) && (cell(4U, 0U)->attr & OC_TERM_ATTR_WRAPPED));
        CHECK(oc_term_screen_text(&screen, 0U, 0U, 4U, 1U, text, sizeof(text)) == 6U &&
            strcmp(text, "abcd?e") == 0);
        /* Without autowrap no padding: the character is narrowed. */
        setup(5U, 3U);
        feed("\033[?7labcd\xF0\x9F\x98\x80");
        CHECK(oc_term_screen_text(&screen, 0U, 0U, 4U, 0U, text, sizeof(text)) == 5U &&
            strcmp(text, "abcd?") == 0);
        /* A resize drops the old width's wrap marks (no reflow): no join
         * that was made at another width, also not after a resize back
         * with the row rewritten meanwhile. */
        setup(10U, 3U);
        feed("0123456789abc");
        CHECK(oc_term_screen_resize(&screen, 12U, 3U));
        CHECK((cell(9U, 0U)->attr & OC_TERM_ATTR_WRAPPED) == 0U);
        feed("\033[1;11HQR");
        CHECK(oc_term_screen_resize(&screen, 10U, 3U));
        CHECK(oc_term_screen_text(&screen, 0U, 0U, 9U, 1U, text, sizeof(text)) == 14U &&
            strcmp(text, "0123456789\nabc") == 0);
        /* History lines keep theirs and use it only at their own width. */
        setup_lines(10U, 2U, 50U);
        feed("0123456789abcdef\r\nend\r\nmore");
        CHECK(oc_term_screen_resize(&screen, 12U, 2U));
        CHECK(oc_term_screen_view_set(&screen, oc_term_screen_view_max(&screen)));
        CHECK(oc_term_screen_text(&screen, 0U, 0U, 11U, 1U, text, sizeof(text)) == 17U &&
            strcmp(text, "0123456789\nabcdef") == 0);
        CHECK(oc_term_screen_view_set(&screen, 0U));
        CHECK(oc_term_screen_resize(&screen, 10U, 2U));
        CHECK(oc_term_screen_view_set(&screen, oc_term_screen_view_max(&screen)));
        CHECK(oc_term_screen_text(&screen, 0U, 0U, 9U, 1U, text, sizeof(text)) == 16U &&
            strcmp(text, "0123456789abcdef") == 0);
        CHECK(oc_term_screen_view_set(&screen, 0U));
        /* A line pulled back from the history at another width brings no
         * mark onto the screen (it would join after a resize back). */
        setup_lines(10U, 2U, 50U);
        feed("0123456789abcdef\r\nend\r\nmore");
        CHECK(oc_term_screen_resize(&screen, 12U, 4U));
        CHECK(strcmp(row(0U), "0123456789") == 0 && (cell(9U, 0U)->attr & OC_TERM_ATTR_WRAPPED) == 0U);
        feed("\033[1;11HQR\033[2;1H\033[K");
        CHECK(oc_term_screen_resize(&screen, 10U, 4U));
        CHECK(oc_term_screen_text(&screen, 0U, 0U, 9U, 1U, text, sizeof(text)) == 11U &&
            strcmp(text, "0123456789\n") == 0);
    }
}

static void test_fuzz(void)
{
    static const char *const pieces[] = {
        "\033[", "\033]", "\033P", "\033(0", "\033)B", "\033#8", "\033[?1049h", "\033[?1049l", "\033[?47h",
        "\033[r", "\033[3;8r", "\033[L", "\033[M", "\033[5@", "\033[3P", "\033[2J", "\033[3J", "\033[K",
        "\033[999;999H", "\033[38;5;", "\033[48:2::1:2:3m", "\r\n", "\t", "\b", "\033D", "\033M", "\033c",
        "\033[?6h", "\033[?6l", "\033[?7l", "\033[?7h", "\033[4h", "\033[4l", "\033[200b", "\033[6n",
        "\xE4\xB8\xAD", "\xF0\x9F\x98\x80", "\xC3", "\xCC\x81", ";", ":", "?", "m", "H", "\007", "\030"
    };
    unsigned char bytes[64];
    unsigned char rows[ROWS_MAX];
    unsigned int scroll;
    char reply[OC_TERM_REPLY_CAPACITY];
    unsigned int round;
    int ok = 1;
    setup(80U, 24U);
    for (round = 0U; round < 20000U; round++) {
        unsigned int choice = next_random() % 4U;
        if (choice == 0U) {
            unsigned int n = next_random() % sizeof(bytes);
            unsigned int i;
            for (i = 0U; i < n; i++) bytes[i] = (unsigned char)next_random();
            oc_term_screen_feed(&screen, bytes, n);
        } else if (choice == 1U) {
            feed(pieces[next_random() % (sizeof(pieces) / sizeof(pieces[0]))]);
        } else if (choice == 2U && next_random() % 16U == 0U) {
            oc_term_screen_resize(&screen, next_random() % 120U, next_random() % 50U);
        } else if (choice == 2U) {
            oc_term_screen_view_scroll(&screen, (long)(next_random() % 21U) - 10L);
        } else {
            feed("text ");
        }
        if (screen.cx >= screen.cols || screen.cy >= screen.rows || screen.rows > ROWS_MAX ||
            screen.cols > STRIDE || screen.scrollback > SCROLLBACK ||
            screen.scrollback > screen.history_slots || screen.view_offset > screen.scrollback ||
            screen.history_bytes != heap.outstanding ||
            screen.scroll_bottom >= screen.rows || screen.scroll_top > screen.scroll_bottom ||
            screen.reply_length > OC_TERM_REPLY_CAPACITY || screen.title[OC_TERM_TITLE_CAPACITY - 1U] != '\0')
            ok = 0;
        (void)oc_term_screen_take_damage(&screen, &scroll, rows);
        (void)oc_term_screen_take_reply(&screen, reply, sizeof(reply));
    }
    CHECK(ok);
}

/* --- 1.0.19: the history ------------------------------------------------ */

/* Text of a history-or-screen line at view offset `offset`, row 0. */
static const char *line_at(unsigned int offset)
{
    CHECK(oc_term_screen_view_set(&screen, offset) || screen.view_offset == offset);
    return row(0U);
}

/*
 * Output like `openclaw status`: a coloured header, a table whose rows
 * are wider than the window (each wraps into two or three lines), cyan
 * labels, white values, box drawing in UTF-8 and blank separator lines.
 * Line k of the record starts with "R<k> " so its place can be checked.
 */
static unsigned int status_fixture(unsigned int records)
{
    char buffer[512];
    unsigned int k;
    unsigned int lines = 0U;
    feed("\033[1;36mOpenClaw status\033[0m\r\n");
    lines++;
    for (k = 0U; k < records; k++) {
        numbered(buffer, "R", k, " \342\224\202 \033[36mSession\033[0m \033[37magent:main:subagent:");
        strcat(buffer, "0123456789abcdef0123456789abcdef\033[0m \342\224\202 \033[1;37mrunning\033[0m ");
        strcat(buffer, "\342\224\202 model anthropic/claude-opus with a long description that wraps \342\224\202\r\n");
        feed(buffer);
        lines += 2U;
        if (k % 10U == 9U) {
            feed("\r\n");
            lines++;
        }
    }
    return lines;
}

static void test_history_status(void)
{
    unsigned int lines;
    unsigned long early;
    setup_lines(80U, 24U, 10000U);
    feed("first line of the status\r\n");
    for (lines = 0U; lines < 30U; lines++) feed("x\r\n");
    /* Lines in the history cost their text, not a row of cells each. */
    CHECK(screen.scrollback == 8U && heap.outstanding > 0UL && heap.outstanding < 1024UL);
    early = heap.outstanding;
    lines = status_fixture(400U);
    /* Far more than 256 lines went by: all of them are still there. */
    CHECK(lines > 800U);
    CHECK(screen.scrollback > 256U && screen.scrollback > lines - 24U);
    CHECK(!screen.history_limited && screen.history_lost == 0UL);
    CHECK(strcmp(line_at(oc_term_screen_view_max(&screen)), "first line of the status") == 0);
    CHECK(strcmp(line_at(oc_term_screen_view_max(&screen) - 1U), "x") == 0);
    CHECK(strncmp(line_at(oc_term_screen_view_max(&screen) - 31U), "OpenClaw status", 15U) == 0);
    CHECK(strncmp(line_at(oc_term_screen_view_max(&screen) - 32U), "R0 | Session agent:main", 23U) == 0);
    /* The colours of a history line come back with it. */
    CHECK(cell(5U, 0U)->fg == 6U && cell(0U, 0U)->fg == OC_TERM_COLOUR_DEFAULT);
    /* Memory grew with the lines, well below a full row per line. */
    CHECK(heap.outstanding > early);
    CHECK(heap.outstanding < (unsigned long)screen.scrollback * (8UL + 84UL * sizeof(oc_term_cell)) + 65536UL);
    CHECK(heap.outstanding < (unsigned long)screen.scrollback * STRIDE * sizeof(oc_term_cell));
    CHECK(screen.history_bytes == heap.outstanding);
    /* Selection text of a history row. */
    {
        char text[128];
        (void)oc_term_screen_view_set(&screen, oc_term_screen_view_max(&screen));
        CHECK(oc_term_screen_text(&screen, 0U, 0U, 79U, 0U, text, sizeof(text)) == 24U &&
            strcmp(text, "first line of the status") == 0);
    }
    CHECK(oc_term_screen_view_set(&screen, 0U));
    oc_term_screen_clear_scrollback(&screen);
    CHECK(screen.scrollback == 0U && heap.outstanding == 0UL);
}

static void test_history_rollover_and_reader(void)
{
    unsigned int i;
    char line[32];
    setup_lines(40U, 10U, 256U);
    for (i = 0U; i < 1000U; i++) {
        numbered(line, "n", i, "\r\n");
        feed(line);
    }
    /* 1000 lines and an empty one: 991 left the screen, 256 are kept. */
    CHECK(screen.scrollback == 256U);
    CHECK(strcmp(line_at(256U), "n735") == 0);
    CHECK(strcmp(line_at(1U), "n990") == 0);
    CHECK(strcmp(line_at(0U), "n991") == 0);
    /* The recycled lines were reused: the table is the only extra block. */
    {
        unsigned long before = heap.allocs;
        for (i = 0U; i < 100U; i++) feed("n\r\n");
        CHECK(heap.allocs == before);
    }
    /* A reader in the middle stays on its lines while output continues. */
    setup_lines(40U, 10U, 256U);
    for (i = 0U; i < 300U; i++) {
        numbered(line, "n", i, "\r\n");
        feed(line);
    }
    CHECK(strcmp(line_at(100U), "n191") == 0);
    for (i = 300U; i < 350U; i++) {
        numbered(line, "n", i, "\r\n");
        feed(line);
    }
    CHECK(screen.view_offset == 150U && strcmp(row(0U), "n191") == 0);
    /* At the very top the oldest lines leave, the view stays at the top. */
    CHECK(strcmp(line_at(256U), "n85") == 0);
    feed("x\r\n");
    CHECK(screen.view_offset == 256U && strcmp(row(0U), "n86") == 0);
}

static void test_history_capacity_change(void)
{
    unsigned int i;
    char line[32];
    unsigned long full;
    setup_lines(40U, 10U, 1000U);
    for (i = 0U; i < 600U; i++) {
        numbered(line, "c", i, "\r\n");
        feed(line);
    }
    CHECK(screen.scrollback == 591U);
    full = heap.outstanding;
    CHECK(strcmp(line_at(100U), "c491") == 0);
    /* Fewer lines: the oldest go at once, the reader keeps its line. */
    oc_term_screen_set_scrollback(&screen, 256U);
    CHECK(screen.scrollback == 256U && screen.scrollback_capacity == 256U && heap.outstanding < full);
    CHECK(screen.view_offset == 100U && strcmp(row(0U), "c491") == 0);
    CHECK(strcmp(line_at(256U), "c335") == 0);
    /* A reader above the new top lands on the oldest line kept. */
    oc_term_screen_set_scrollback(&screen, 50U);
    CHECK(screen.view_offset == 50U && strcmp(row(0U), "c541") == 0);
    /* More again: it grows from here on. */
    oc_term_screen_set_scrollback(&screen, 5000U);
    for (i = 600U; i < 700U; i++) {
        numbered(line, "c", i, "\r\n");
        feed(line);
    }
    CHECK(screen.scrollback == 150U && strcmp(line_at(150U), "c541") == 0);
    /* None at all frees everything. */
    oc_term_screen_set_scrollback(&screen, 0U);
    CHECK(screen.scrollback == 0U && heap.outstanding == 0UL && screen.view_offset == 0U);
    feed("y\r\n");
    CHECK(screen.scrollback == 0U && heap.outstanding == 0UL);
    oc_term_screen_set_scrollback(&screen, 70000U);
    CHECK(screen.scrollback_capacity == OC_TERM_SCROLLBACK_MAX);
}

static void test_history_resize_alt_clears(void)
{
    unsigned int i;
    char line[32];
    setup_lines(30U, 6U, 1000U);
    for (i = 0U; i < 20U; i++) {
        numbered(line, i ? "\r\n" : "", i, "");
        feed(line);
    }
    /* A coloured line with a coloured blank end (erase with a background). */
    feed("\r\n\033[41mred\033[K\033[0m");
    CHECK(screen.cy == 5U && screen.scrollback == 15U);
    CHECK(oc_term_screen_resize(&screen, 30U, 2U));
    CHECK(screen.scrollback == 19U && strcmp(row(1U), "red") == 0);
    CHECK(oc_term_screen_resize(&screen, 30U, 12U));
    /* All lines come back, with their colours and blank ends. */
    CHECK(screen.scrollback == 9U && strcmp(row(0U), "9") == 0 && strcmp(row(10U), "19") == 0);
    CHECK(strcmp(row(11U), "red") == 0 && cell(0U, 11U)->bg == 1U && cell(29U, 11U)->bg == 1U);
    CHECK(strcmp(line_at(9U), "0") == 0);
    CHECK(oc_term_screen_view_set(&screen, 0U));
    /* The alternate screen never adds to the history, and has no view. */
    feed("\033[?1049h");
    for (i = 0U; i < 50U; i++) feed("alt\r\n");
    CHECK(screen.scrollback == 9U && oc_term_screen_view_max(&screen) == 0U);
    CHECK(!oc_term_screen_view_scroll(&screen, 5L));
    feed("\033[?1049l");
    CHECK(oc_term_screen_view_max(&screen) == 9U && strcmp(line_at(9U), "0") == 0);
    CHECK(oc_term_screen_view_set(&screen, 0U));
    /* ED 2 (and RIS) leave the history; ED 3 clears it. */
    feed("\033[H\033[2J");
    CHECK(screen.scrollback == 9U);
    feed("\033c");
    CHECK(screen.scrollback == 9U);
    feed("\033[H\033[2J\033[3J");
    CHECK(screen.scrollback == 0U && heap.outstanding == 0UL);
    /* A selection's text moved when the screen moved. */
    {
        unsigned long moved = screen.scrolled;
        feed("\033[12;1H\r\n");
        CHECK(screen.scrolled == moved + 1UL);
    }
}

static void test_history_low_memory(void)
{
    unsigned int i;
    char line[32];
    unsigned long table;
    /* No memory at all: the terminal works, lines are only not kept. */
    setup_lines(40U, 5U, 1000U);
    heap.budget = 0UL;
    for (i = 0U; i < 30U; i++) {
        numbered(line, "z", i, "\r\n");
        feed(line);
    }
    CHECK(screen.scrollback == 0U && screen.history_limited && screen.history_lost == 26UL);
    CHECK(strcmp(row(3U), "z29") == 0 && heap.outstanding == 0UL);
    /* A little memory: the oldest lines make way, the newest stay right. */
    setup_lines(40U, 5U, 10000U);
    heap.budget = 4096UL;
    for (i = 0U; i < 500U; i++) {
        numbered(line, "m", i, "\r\n");
        feed(line);
    }
    CHECK(screen.history_limited && screen.scrollback > 20U && screen.scrollback < 500U);
    CHECK(heap.outstanding <= 4096UL && screen.history_lost == 0UL);
    CHECK(strcmp(line_at(1U), "m495") == 0);
    CHECK(strcmp(line_at(screen.scrollback), "m") != 0);
    {
        unsigned int top = screen.scrollback;
        char expect[32];
        numbered(expect, "m", 496U - top, "");
        CHECK(strcmp(line_at(top), expect) == 0);
    }
    /* Memory back: the history grows again. */
    table = screen.scrollback;
    heap.budget = ~0UL;
    for (i = 0U; i < 200U; i++) feed("more\r\n");
    CHECK(screen.scrollback > table + 150U);
    /* The pointer table cannot grow: lines are recycled under it. */
    setup_lines(40U, 5U, 10000U);
    for (i = 0U; i < 64U; i++) feed("t\r\n");
    heap.budget = heap.outstanding + 64UL * 16UL;
    for (i = 0U; i < 400U; i++) feed("t\r\n");
    CHECK(screen.history_slots == 64U || screen.history_slots == 128U);
    CHECK(screen.scrollback <= screen.history_slots && screen.history_limited);
    /* A new capacity clears the mark. */
    oc_term_screen_set_scrollback(&screen, 256U);
    CHECK(!screen.history_limited);
}

static void test_history_two_screens(void)
{
    static oc_term_cell other_cells[(ROWS_MAX * 2U + 1U) * STRIDE];
    test_store other_heap = { ~0UL, 0UL, 0UL, 0UL, 0UL };
    oc_term_store store = make_store(&other_heap);
    oc_term_screen other;
    unsigned int i;
    setup_lines(40U, 5U, 1000U);
    CHECK(oc_term_screen_init(&other, other_cells, sizeof(other_cells) / sizeof(other_cells[0]), STRIDE,
        ROWS_MAX, 256U, &store, 40U, 5U));
    for (i = 0U; i < 300U; i++) {
        feed("one\r\n");
        oc_term_screen_feed(&other, (const unsigned char *)"two\r\n", 5U);
    }
    CHECK(screen.scrollback == 296U && other.scrollback == 256U);
    CHECK(other_heap.outstanding > 0UL && heap.outstanding > other_heap.outstanding);
    CHECK(oc_term_screen_view_set(&other, 256U) && oc_term_screen_row(&other, 0U)[0].ch == 't');
    oc_term_screen_free(&other);
    CHECK(other_heap.outstanding == 0UL && screen.scrollback == 296U);
}

static void test_fuzz_low_memory(void)
{
    unsigned int round;
    int ok = 1;
    unsigned char rows[ROWS_MAX];
    unsigned int scroll;
    setup_lines(80U, 24U, 1000U);
    for (round = 0U; round < 20000U; round++) {
        unsigned int choice = next_random() % 8U;
        if (choice == 0U) heap.budget = (unsigned long)(next_random() % 64U) * 256UL;
        else if (choice == 1U) heap.budget = ~0UL;
        else if (choice == 2U && next_random() % 8U == 0U)
            oc_term_screen_resize(&screen, next_random() % 120U, next_random() % 50U);
        else if (choice == 3U && next_random() % 16U == 0U)
            oc_term_screen_set_scrollback(&screen, next_random() % 1200U);
        else if (choice == 4U) oc_term_screen_view_scroll(&screen, (long)(next_random() % 41U) - 20L);
        else if (choice == 5U && next_random() % 64U == 0U) feed(next_random() % 2U ? "\033[3J" : "\033[?1049h");
        else if (choice == 6U && next_random() % 8U == 0U) feed("\033[?1049l");
        else feed(next_random() % 3U ? "some output that is long enough to wrap the line\r\n" : "\033[41m\033[K\n");
        if (screen.scrollback > screen.scrollback_capacity || screen.view_offset > screen.scrollback ||
            (screen.scrollback > 0U && screen.scrollback > screen.history_slots) ||
            screen.history_bytes != heap.outstanding || screen.cy >= screen.rows)
            ok = 0;
        if (oc_term_screen_row(&screen, next_random() % screen.rows) == NULL) ok = 0;
        (void)oc_term_screen_take_damage(&screen, &scroll, rows);
    }
    CHECK(ok);
    oc_term_screen_free(&screen);
    CHECK(heap.outstanding == 0UL && screen.scrollback == 0U);
}

int main(void)
{
    test_storage();
    test_print_and_wrap();
    test_scrollback_and_view();
    test_utf8();
    test_cursor_and_erase();
    test_insert_delete();
    test_scroll_region();
    test_sgr();
    test_alt_screen();
    test_charsets_and_tabs();
    test_strings_title_replies();
    test_resize();
    test_damage();
    test_text();
    test_review_b_w15();
    test_review_m3();
    test_fuzz();
    test_history_status();
    test_history_rollover_and_reader();
    test_history_capacity_change();
    test_history_resize_alt_clears();
    test_history_low_memory();
    test_history_two_screens();
    test_fuzz_low_memory();
    if (screen_ready) oc_term_screen_free(&screen);
    CHECK(heap.outstanding == 0UL);
    if (failures != 0U) {
        printf("oc_term_screen: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("oc_term_screen tests passed (%u checks)\n", checks);
    return 0;
}
