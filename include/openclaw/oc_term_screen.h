#ifndef OPENCLAW_OC_TERM_SCREEN_H
#define OPENCLAW_OC_TERM_SCREEN_H

#include <stddef.h>

/*
 * The screen of one Gateway terminal window (1.0.17): a VT100/xterm
 * subset fed with the UTF-8 bytes of the Gateway's terminal.data events.
 *
 * Plain C89 (host tests: tests/test_term_screen.c). The caller provides
 * the cell storage of the screens (oc_term_screen_cells): a ring of lines
 * for the normal screen, a block for the alternate screen (full-screen
 * programs) and one scratch line. Every line has `stride` cells, the most
 * columns this screen can ever show; rows_max is the most rows.
 *
 * Scrollback (1.0.19). Lines that leave the top of the normal screen go
 * into a history of at most `scrollback` lines (0..OC_TERM_SCROLLBACK_MAX)
 * that is allocated as it fills, through the caller's oc_term_store: each
 * line on its own, without its blank end (a short line costs a few
 * bytes), and a table of line pointers that doubles as needed. Nothing of
 * it is taken up front. When the store refuses memory, the oldest lines
 * are reused instead (history_limited is set): the scrollback stays
 * shorter, the terminal keeps working; with no history at all a line is
 * lost (history_lost counts them). Once full, the oldest line goes for
 * each new one, its memory reused when it is large enough.
 *
 * Characters. The Amiga draws ISO-8859-1. UTF-8 is decoded incrementally
 * (a sequence split across two events is kept), and every code point is
 * shown as one Latin-1 byte: Latin-1 as it is, box drawing as - | +,
 * typographic quotes and dashes as their ASCII forms, anything else as ?.
 * Wide (East Asian, emoji) characters take two cells like on the Gateway
 * side, so the shell's idea of the cursor column stays right; combining
 * and zero-width characters take none. Invalid UTF-8 shows as ?.
 *
 * Control functions. C0 controls, ESC and CSI sequences of a VT100 with
 * the common xterm additions: cursor movement and addressing, erase in
 * display and line (ED 3 clears the scrollback), insert/delete of lines
 * and characters, scroll regions, scroll up/down, tab stops, SGR with
 * 16, 256 and direct colours (mapped to the 16 ANSI colours), DEC special
 * graphics, origin mode, autowrap, insert mode, application cursor keys
 * and keypad, bracketed paste, cursor visibility, the alternate screen
 * (47, 1047, 1049) and save/restore of the cursor.
 *
 * What the remote side can never do here: OSC 52 (clipboard), any other
 * OSC but the window title (0 and 2, kept printable and bounded), DCS,
 * APC and PM strings (all consumed and dropped), mouse reporting, window
 * manipulation and reports (CSI t), bells (counted only). The only
 * answers queued for the Gateway (oc_term_screen_take_reply) are the
 * standard ones a shell or editor waits for: primary and secondary device
 * attributes and the device status and cursor position reports.
 */

#define OC_TERM_COLS_MIN 2U
#define OC_TERM_ROWS_MIN 1U
#define OC_TERM_COLS_MAX 255U
#define OC_TERM_ROWS_MAX 160U

/* Colours 0..15 are the ANSI colours (8..15 bright); 16 is the default
 * foreground or background of the window. */
#define OC_TERM_COLOUR_DEFAULT 16U

#define OC_TERM_ATTR_BOLD 0x01U
#define OC_TERM_ATTR_UNDERLINE 0x02U
#define OC_TERM_ATTR_REVERSE 0x04U
#define OC_TERM_ATTR_CONCEAL 0x08U
/* The right half of a wide character, or the blank a wide character
 * left at a row's end when it wrapped (shown blank, never copied). */
#define OC_TERM_ATTR_WIDE_TAIL 0x10U
/* On the last cell of a row: the text went on in the next row by
 * autowrap (B-W15), so a copy joins the two rows without a line break.
 * Not drawn. */
#define OC_TERM_ATTR_WRAPPED 0x20U

/* Most lines of scrollback a screen can be given. */
#define OC_TERM_SCROLLBACK_MAX 65535U

/* Parameters kept per CSI sequence; more are ignored, the sequence still
 * acts on the kept ones (B-W15). */
#define OC_TERM_CSI_PARAMS 32U
#define OC_TERM_TITLE_CAPACITY 81U
#define OC_TERM_REPLY_CAPACITY 128U
#define OC_TERM_OSC_CAPACITY 96U

typedef struct oc_term_cell {
    unsigned char ch;
    unsigned char attr;
    unsigned char fg;
    unsigned char bg;
} oc_term_cell;

typedef struct oc_term_cursor_state {
    unsigned int x;
    unsigned int y;
    unsigned char attr;
    unsigned char fg;
    unsigned char bg;
    int origin_mode;
    int wrap_pending;
    unsigned char g[2];
    unsigned int gl;
} oc_term_cursor_state;

/*
 * Memory for the scrollback. alloc returns bytes of memory (NULL when it
 * has none, or when it keeps the rest for others: the Amiga's store
 * refuses below a reserve of free memory); release gives a block back
 * with its size.
 */
typedef struct oc_term_store {
    void *(*alloc)(void *user, size_t bytes);
    void (*release)(void *user, void *block, size_t bytes);
    void *user;
} oc_term_store;

/* One line of the history (oc_term_screen.c). */
struct oc_term_hline;

typedef struct oc_term_screen {
    /* Storage. */
    oc_term_cell *ring;
    unsigned int ring_lines;
    oc_term_cell *alt;
    oc_term_cell *scratch;
    unsigned int stride;
    unsigned int rows_max;
    oc_term_store store;
    /* Geometry and buffers. */
    unsigned int cols;
    unsigned int rows;
    /* Ring line of normal screen row 0. */
    unsigned int top;
    /* Scrollback: lines held, the most it may hold, the pointer table
     * (history_slots entries, oldest at history_head). */
    unsigned int scrollback;
    unsigned int scrollback_capacity;
    struct oc_term_hline **history;
    unsigned int history_slots;
    unsigned int history_head;
    unsigned long history_bytes;
    unsigned long history_lost;
    int history_limited;
    /* Counts every move of the whole normal screen (output, resize): text
     * under a selection moved when it changed. */
    unsigned long scrolled;
    int alt_active;
    /* Cursor and pen. */
    unsigned int cx;
    unsigned int cy;
    int wrap_pending;
    unsigned char attr;
    unsigned char fg;
    unsigned char bg;
    oc_term_cursor_state saved;
    oc_term_cursor_state saved_alt;
    unsigned int scroll_top;
    unsigned int scroll_bottom;
    int origin_mode;
    int autowrap;
    int insert_mode;
    int cursor_visible;
    int app_cursor;
    int app_keypad;
    int bracketed_paste;
    int reverse_screen;
    unsigned char tabs[(OC_TERM_COLS_MAX + 8U) / 8U];
    unsigned char g[2];
    unsigned int gl;
    unsigned char last_char;
    /* Parser. */
    int state;
    unsigned int params[OC_TERM_CSI_PARAMS];
    unsigned char param_colon[OC_TERM_CSI_PARAMS];
    unsigned int param_count;
    int param_open;
    /* 1 once a sequence had more than OC_TERM_CSI_PARAMS parameters. */
    int param_overflow;
    char private_marker;
    char intermediate;
    char osc[OC_TERM_OSC_CAPACITY];
    unsigned int osc_length;
    int osc_overflow;
    unsigned char charset_slot;
    unsigned long utf8_code;
    unsigned int utf8_need;
    unsigned long utf8_min;
    /* View: lines scrolled back from the live screen (0 = live). */
    unsigned int view_offset;
    /* Damage since the last oc_term_screen_take_damage. */
    unsigned char dirty[(OC_TERM_ROWS_MAX + 7U) / 8U];
    int all_dirty;
    unsigned int pending_scroll;
    int title_changed;
    char title[OC_TERM_TITLE_CAPACITY];
    char reply[OC_TERM_REPLY_CAPACITY];
    unsigned int reply_length;
    unsigned long bells;
    unsigned long dropped_strings;
} oc_term_screen;

/* Cells of storage for that stride and rows_max (0 on overflow). */
size_t oc_term_screen_cells(unsigned int stride, unsigned int rows_max);

/*
 * Sets the screen up on cells[0..cell_count) for cols x rows (clamped to
 * OC_TERM_*_MIN..stride/rows_max) with at most `scrollback` lines of
 * history from store (NULL: none). 0 for bad arguments or too few cells.
 * Nothing is allocated yet. oc_term_screen_free gives the history back.
 */
int oc_term_screen_init(oc_term_screen *screen, oc_term_cell *cells, size_t cell_count,
    unsigned int stride, unsigned int rows_max, unsigned int scrollback,
    const oc_term_store *store, unsigned int cols, unsigned int rows);

/* Releases the history (the screen stays usable, its scrollback empty). */
void oc_term_screen_free(oc_term_screen *screen);

/*
 * A new most lines of scrollback (clamped to OC_TERM_SCROLLBACK_MAX):
 * fewer drops the oldest lines at once, more lets it grow from now on.
 * The view stays on its lines when they remain.
 */
void oc_term_screen_set_scrollback(oc_term_screen *screen, unsigned int lines);

/* Feeds UTF-8 bytes from the remote side. */
void oc_term_screen_feed(oc_term_screen *screen, const unsigned char *data, size_t length);

/*
 * Writes local text (the window's own notices: Latin-1, '\n' starts a
 * new line) with the default colours, as if printed at the cursor; the
 * pen and the parser state of the remote output are kept.
 */
void oc_term_screen_local(oc_term_screen *screen, const char *latin1);

/* New size; content is clipped or padded (no reflow). Lines above the
 * cursor move into the scrollback when rows shrink, and come back from
 * it when rows grow. Returns 1 when the size changed. */
int oc_term_screen_resize(oc_term_screen *screen, unsigned int cols, unsigned int rows);

/* Full reset (RIS); the scrollback stays. */
void oc_term_screen_reset(oc_term_screen *screen);

/* Removes the scrollback lines and gives their memory back. */
void oc_term_screen_clear_scrollback(oc_term_screen *screen);

/* The cells of visible row y (0..rows-1) at the current view offset. A
 * row of the history is laid out in the screen's scratch line: valid
 * until the next call. */
const oc_term_cell *oc_term_screen_row(const oc_term_screen *screen, unsigned int y);

/* Scrolls the view: positive values go back into the scrollback. Returns
 * 1 when the view moved. */
int oc_term_screen_view_scroll(oc_term_screen *screen, long lines);
int oc_term_screen_view_set(oc_term_screen *screen, unsigned int offset);
/* Lines the view can go back (scrollback of the normal screen, 0 while
 * the alternate screen is shown). */
unsigned int oc_term_screen_view_max(const oc_term_screen *screen);

/*
 * Takes the damage: *scroll is the number of whole-screen scrolls up
 * since the last call that the renderer may blit (0 when it must redraw
 * instead); rows[y] is set for every visible row to draw again (rows
 * must hold `rows` bytes). Returns 0 when nothing changed. Clears it.
 */
int oc_term_screen_take_damage(oc_term_screen *screen, unsigned int *scroll, unsigned char *rows);
void oc_term_screen_touch_all(oc_term_screen *screen);

/* The queued answers for the Gateway (DA, DSR); copies at most capacity
 * bytes and returns the length. */
size_t oc_term_screen_take_reply(oc_term_screen *screen, char *output, size_t capacity);

/*
 * The display byte of a code point and its width in cells (0: not shown,
 * 1, or 2 for a wide character).
 */
unsigned char oc_term_glyph(unsigned long code_point, unsigned int *width);

/*
 * Text of the visible cells from (x0, y0) to (x1, y1) inclusive in
 * reading order, rows joined with '\n' and trailing blanks of each row
 * dropped; Latin-1, NUL terminated. Returns the length (cut at capacity).
 */
size_t oc_term_screen_text(const oc_term_screen *screen, unsigned int x0, unsigned int y0,
    unsigned int x1, unsigned int y1, char *output, size_t capacity);

#endif
