#ifndef OPENCLAW_OC_SCREEN_MODE_H
#define OPENCLAW_OC_SCREEN_MODE_H

#include <stddef.h>

/*
 * Portable rules for the chat window's startup screen: the Workbench (the
 * default) or a private full-screen Intuition screen in a display mode the
 * user picked with the ASL ScreenMode requester. No mode ID is ever
 * compiled in; the Amiga side only feeds the installed mode's real limits
 * into oc_screen_mode_check, so every decision and every user-visible
 * fallback text is host-testable.
 *
 * Companion.prefs keys (older versions ignore them as unknown keys):
 *   SCREEN=WORKBENCH | CUSTOM
 *   SCREENMODE=0x00029004,800,600,8   (display ID, width, height, depth)
 */

#define OC_SCREEN_INVALID_ID 0xFFFFFFFFUL
#define OC_SCREEN_MIN_WIDTH 320UL
#define OC_SCREEN_MIN_HEIGHT 200UL
#define OC_SCREEN_MAX_SIZE 16384UL
/* Two bitplanes are the least a ReAction window with pens can use; RTG
 * truecolor modes report up to 32. */
#define OC_SCREEN_MIN_DEPTH 2U
#define OC_SCREEN_MAX_DEPTH 32U
/* "0x12345678,16384,16384,32" plus NUL. */
#define OC_SCREEN_MODE_TEXT_CAPACITY 32U
#define OC_SCREEN_MESSAGE_CAPACITY 160U

typedef struct oc_screen_mode {
    int set;
    unsigned long display_id;
    unsigned long width;
    unsigned long height;
    unsigned int depth;
} oc_screen_mode;

/* The installed mode as graphics.library reports it (DTAG_DIMS). */
typedef struct oc_screen_caps {
    /* FindDisplayInfo found it and ModeNotAvailable() returned 0. */
    int available;
    unsigned long min_width;
    unsigned long min_height;
    unsigned long max_width;
    unsigned long max_height;
    unsigned int max_depth;
} oc_screen_caps;

typedef enum oc_screen_result {
    OC_SCREEN_OK = 0,
    /* Own screen chosen, but no mode was ever picked. */
    OC_SCREEN_NOT_SET = 1,
    /* Stored values outside every plausible range. */
    OC_SCREEN_INVALID = 2,
    /* Mode ID unknown or not available on this machine now. */
    OC_SCREEN_UNAVAILABLE = 3,
    OC_SCREEN_TOO_DEEP = 4,
    OC_SCREEN_BAD_SIZE = 5,
    /* OpenScreen() refused the mode. */
    OC_SCREEN_OPEN_FAILED = 6,
    /* The screen opened but the chat window did not fit or open on it. */
    OC_SCREEN_WINDOW_FAILED = 7
} oc_screen_result;

void oc_screen_mode_clear(oc_screen_mode *mode);

/* Range plausibility of stored values (not whether the mode exists). */
int oc_screen_mode_plausible(const oc_screen_mode *mode);

/* "0x00029004,800,600,8"; returns 0 and clears *mode when malformed. */
int oc_screen_mode_parse(const char *text, oc_screen_mode *mode);
int oc_screen_mode_format(const oc_screen_mode *mode, char *output, size_t capacity);

/* "WORKBENCH" / "CUSTOM"; returns 0 for anything else. */
int oc_screen_kind_parse(const char *text, int *custom);
const char *oc_screen_kind_text(int custom);

/* Whether a stored mode can be opened with the installed mode's limits. */
oc_screen_result oc_screen_mode_check(const oc_screen_mode *mode,
    const oc_screen_caps *caps);

/*
 * The discoverable German text shown after a fallback to the Workbench.
 * open_error is OpenScreen's SA_ErrorCode (0 when unknown). Always writes a
 * NUL-terminated text.
 */
void oc_screen_fallback_text(oc_screen_result result, long open_error,
    char *output, size_t capacity);

/* Short summary for the settings window: "800 x 600, 8 Bit (name)". */
void oc_screen_mode_describe(const oc_screen_mode *mode, const char *name,
    char *output, size_t capacity);

/*
 * The chat window on its own screen: the full width and every line below
 * the screen title bar, so the screen's depth gadget and title bar stay
 * reachable. Returns 0 when the screen leaves no usable room.
 */
int oc_screen_window_box(unsigned long screen_width, unsigned long screen_height,
    unsigned long bar_height, long *left, long *top,
    unsigned long *width, unsigned long *height);

/*
 * The settings window's tab row (1.0.20, #63). clicktab.gadget leaves out
 * tabs that do not fit, so the row asks for the width of all its titles:
 * each title's pixel width plus OC_SCREEN_TAB_FRAME, plus OC_SCREEN_TAB_ENDS,
 * at most the screen width less OC_SCREEN_TAB_MARGIN. When the row does not
 * fit in the screen font and does in the fallback font (topaz 8, the titles'
 * widths in fallback_widths; NULL: none), 1 is returned: the row uses the
 * fallback font. *min_width is the width to ask for.
 */
#define OC_SCREEN_TAB_FRAME 22UL
#define OC_SCREEN_TAB_ENDS 16UL
#define OC_SCREEN_TAB_MARGIN 24UL
int oc_screen_tab_row(const unsigned long *screen_widths, const unsigned long *fallback_widths,
    unsigned int count, unsigned long screen_width, unsigned long *min_width);

/*
 * The settings window's font (#63). The window's whole minimum size (its
 * layout's LayoutLimits plus the borders, both directions) in the screen
 * font is need_*; in the compact fallback font (topaz 8) fallback_* (both 0:
 * not measured). 1: open the window in the fallback font, only when the
 * screen font does not fit the screen and the fallback fits, or at least
 * overflows less (the layout itself stays native; only its font changes).
 */
int oc_screen_prefs_font(unsigned long screen_width, unsigned long screen_height,
    unsigned long need_width, unsigned long need_height,
    unsigned long fallback_width, unsigned long fallback_height);

/*
 * The settings window's layout (1.0.22 #63), from the least to the most
 * compact: OC_SCREEN_PREFS_SCREEN (screen font), OC_SCREEN_PREFS_TOPAZ
 * (whole window in topaz 8) and OC_SCREEN_PREFS_COMPACT (topaz 8, the
 * status line beside Save/Use/Cancel instead of above them, one row less).
 * widths/heights hold each one's whole minimum size with borders (both 0:
 * not measured). Returns the first that fits the screen; when none does,
 * the one passing it by the fewest pixels (the earlier on a tie); a
 * variant not measured is never chosen; 0 when nothing was measured.
 *
 * #124: OC_SCREEN_PREFS_SHORT, the last resort for a low screen (NTSC
 * 640 x 200, where compact still needs 239 lines): compact, and the
 * screenshot hotkeys (switch, three keys, hint) on the Appearance page
 * instead of the Chat page, so the tallest page is 4 rows lower. It is
 * only tried when compact does not fit, so PAL 640 x 256 and larger
 * screens keep the layout they had.
 */
#define OC_SCREEN_PREFS_SCREEN 0U
#define OC_SCREEN_PREFS_TOPAZ 1U
#define OC_SCREEN_PREFS_COMPACT 2U
#define OC_SCREEN_PREFS_SHORT 3U
#define OC_SCREEN_PREFS_LAYOUTS 4U
unsigned int oc_screen_prefs_layout(unsigned long screen_width, unsigned long screen_height,
    const unsigned long *widths, const unsigned long *heights, unsigned int count);

/* #124: 1 when the variant puts the status line beside Save/Use/Cancel
 * (compact and short), 1 from oc_screen_prefs_hotkeys_apart when it moves
 * the screenshot hotkeys to the Appearance page (short only); 0 for any
 * other value. */
int oc_screen_prefs_status_beside(unsigned int variant);
int oc_screen_prefs_hotkeys_apart(unsigned int variant);

#endif
