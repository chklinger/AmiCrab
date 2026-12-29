#ifndef OPENCLAW_OC_TERM_KEYS_H
#define OPENCLAW_OC_TERM_KEYS_H

#include <stddef.h>

/*
 * Keyboard and paste input of a terminal window (1.0.17), as the bytes
 * sent with terminal.input. Plain C, host-tested (tests/test_term_keys.c).
 *
 * The window maps a key press with the keymap (MapRawKey) first: what
 * the keymap gives (Latin-1 text, Ctrl+letter control codes, Return,
 * Tab, Backspace, Esc) is converted to UTF-8 and sent. Keys without
 * text (cursor keys, F1..F12, Help, Del, Insert, Home, End, Page Up and
 * Down) are named with oc_term_key and sent as xterm sequences: cursor
 * keys as CSI or SS3 (application cursor mode), Shift/Ctrl/Alt
 * modifiers as xterm's ";2".. ";8" parameter. Shift+Tab is CSI Z;
 * Ctrl+Space and Ctrl+@ send NUL, Backspace sends DEL (Ctrl+Backspace
 * BS). Alt keeps the Amiga keymap's characters (it is not sent as Meta).
 *
 * Some keys stay with the window: Shift+Up/Down page through the
 * scrollback (OC_TERM_KEY_RESULT_PAGE_UP/DOWN), the menu shortcuts are
 * Intuition's.
 */

typedef enum oc_term_key {
    OC_TERM_KEY_NONE = 0,
    OC_TERM_KEY_UP,
    OC_TERM_KEY_DOWN,
    OC_TERM_KEY_RIGHT,
    OC_TERM_KEY_LEFT,
    OC_TERM_KEY_F1,
    OC_TERM_KEY_F2,
    OC_TERM_KEY_F3,
    OC_TERM_KEY_F4,
    OC_TERM_KEY_F5,
    OC_TERM_KEY_F6,
    OC_TERM_KEY_F7,
    OC_TERM_KEY_F8,
    OC_TERM_KEY_F9,
    OC_TERM_KEY_F10,
    OC_TERM_KEY_F11,
    OC_TERM_KEY_F12,
    OC_TERM_KEY_HELP,
    OC_TERM_KEY_DELETE,
    OC_TERM_KEY_INSERT,
    OC_TERM_KEY_HOME,
    OC_TERM_KEY_END,
    OC_TERM_KEY_PAGE_UP,
    OC_TERM_KEY_PAGE_DOWN,
    OC_TERM_KEY_TAB,
    OC_TERM_KEY_BACKSPACE,
    OC_TERM_KEY_RETURN,
    OC_TERM_KEY_ESCAPE
} oc_term_key;

#define OC_TERM_MOD_SHIFT 0x01U
#define OC_TERM_MOD_ALT 0x02U
#define OC_TERM_MOD_CTRL 0x04U

/* The longest sequence one key can produce. */
#define OC_TERM_KEY_SEQUENCE_MAX 16U

/* Negative results: the key belongs to the window, nothing is sent. */
#define OC_TERM_KEY_RESULT_PAGE_UP (-1)
#define OC_TERM_KEY_RESULT_PAGE_DOWN (-2)

/* Amiga raw key code (without the up flag) to a named key; NONE for
 * keys that the keymap handles. */
oc_term_key oc_term_key_from_raw(unsigned int raw_code);

/*
 * The bytes for a named key with modifiers. app_cursor is the screen's
 * application cursor mode. Returns the length written (at most
 * OC_TERM_KEY_SEQUENCE_MAX), 0 when the key sends nothing, or a
 * negative OC_TERM_KEY_RESULT_* for a window action.
 */
int oc_term_key_sequence(oc_term_key key, unsigned int mods, int app_cursor,
    char *output, size_t capacity);

/*
 * The keymap's Latin-1 output of one key press as UTF-8 (Ctrl+Space
 * gives NUL). Returns the length written or 0 when it does not fit.
 */
size_t oc_term_key_text(const unsigned char *latin1, size_t length, unsigned int mods,
    char *output, size_t capacity);

/*
 * Clipboard text (Latin-1) prepared for the shell: UTF-8, line ends
 * (LF, CR LF, CR) as CR, every other control character but TAB dropped
 * (so a pasted text can never carry an escape sequence), and, when
 * bracketed is set, wrapped in ESC [200~ ... ESC [201~. Reads input from
 * *offset and advances it; stops when output is full (the rest is
 * sent later). *start_pending and *end_pending say whether the opening and closing brackets
 * must still be written; both are handled here. Returns the bytes written.
 */
size_t oc_term_paste_chunk(const unsigned char *latin1, size_t length, size_t *offset,
    int bracketed, int *start_pending, int *end_pending, char *output, size_t capacity);

#endif
