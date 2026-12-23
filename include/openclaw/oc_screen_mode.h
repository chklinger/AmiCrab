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

#endif
