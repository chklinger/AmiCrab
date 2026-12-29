#ifndef OPENCLAW_OC_CHAT_HINT_H
#define OPENCLAW_OC_CHAT_HINT_H

/*
 * Hover hints of the attachment row (0.9.40). The three buttons show
 * icons, not words; while the pointer rests on one, the status line says
 * what it does (localized). The hint never replaces the status: the
 * status text stays where it is kept, the hint is only drawn over it, and
 * when the pointer leaves the button the status line shows that text
 * again, including a status that arrived meanwhile.
 *
 * A real status that arrives while a hint is drawn wins at once (it is
 * news); the hint then stays away until the pointer has moved onto another
 * button, so the news is not hidden again by the same hint.
 *
 * Plain C (host tests); the window feeds pointer positions and draws.
 */

typedef enum oc_chat_hint_target {
    OC_CHAT_HINT_NONE = 0,
    OC_CHAT_HINT_SHOT = 1,
    OC_CHAT_HINT_FILE = 2,
    OC_CHAT_HINT_REMOVE = 3,
    /* 1.0.17: the Gateway terminal. */
    OC_CHAT_HINT_TERMINAL = 4,
    OC_CHAT_HINT_TARGETS = 5
} oc_chat_hint_target;

typedef enum oc_chat_hint_action {
    /* Nothing to draw. */
    OC_CHAT_HINT_KEEP = 0,
    /* Draw the target's hint in the status line. */
    OC_CHAT_HINT_SHOW = 1,
    /* Draw the kept status text again. */
    OC_CHAT_HINT_RESTORE = 2
} oc_chat_hint_action;

typedef struct oc_chat_hint {
    oc_chat_hint_target hovering;
    /* The hint is what the status line shows now. */
    int shown;
} oc_chat_hint;

/* A box in window coordinates; absent boxes never match. */
typedef struct oc_chat_hint_box {
    int present;
    long left;
    long top;
    long width;
    long height;
} oc_chat_hint_box;

void oc_chat_hint_init(oc_chat_hint *hint);

/* Which button the point is on (boxes indexed by target, 0 unused). */
oc_chat_hint_target oc_chat_hint_target_at(const oc_chat_hint_box boxes[OC_CHAT_HINT_TARGETS],
    long x, long y);

/* The pointer is over `target` now (NONE: over none of them). */
oc_chat_hint_action oc_chat_hint_pointer(oc_chat_hint *hint, oc_chat_hint_target target);

/* A real status was drawn: the hint is no longer shown. */
void oc_chat_hint_status_drawn(oc_chat_hint *hint);

/* The window lost the pointer (inactive, closed, hidden): RESTORE when a
 * hint was shown. */
oc_chat_hint_action oc_chat_hint_leave(oc_chat_hint *hint);

/*
 * The hint text (a text id) of a target: the trash says when there is
 * nothing to remove (remove_enabled 0); the file button mentions
 * drag & drop where the window accepts icons (drop 1).
 */
unsigned long oc_chat_hint_text(oc_chat_hint_target target, int remove_enabled, int drop);

#endif
