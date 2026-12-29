#ifndef OPENCLAW_OC_CHAT_WINDOW_H
#define OPENCLAW_OC_CHAT_WINDOW_H

/*
 * The chat window's gadgets, its box on a screen and which controls are
 * locked, as src/openclaw_app.c decided them inline up to 0.9.18
 * (create_window, set_busy). Platform-free and host-tested
 * (tests/test_chat_window.c); the ReAction build is oc_chat_window_amiga.
 *
 * The window follows the macOS Companion chat window (shared
 * OpenClawChatUI ChatWindowShell): a persistent session sidebar beside the
 * conversation. Its NavigationSplitView sidebar becomes a hierarchical
 * listbrowser.gadget with the sidebar search field above it; the detail
 * column keeps the session title, transcript, status, composer, and
 * Send/Abort.
 */
enum {
    OC_GID_ROOT = 0,
    OC_GID_SEARCH,
    OC_GID_TREE,
    /* The bar below the tree: Archiv/Aktiv left, + and - right. */
    OC_GID_VIEW,
    OC_GID_ADD,
    OC_GID_REMOVE,
    OC_GID_TITLE,
    OC_GID_RENAME,
    OC_GID_TRANSCRIPT,
    OC_GID_TRANSCRIPT_SCROLL,
    OC_GID_STATUS,
    OC_GID_INPUT,
    OC_GID_SEND,
    OC_GID_ABORT,
    OC_GID_CLEAR,
    OC_GID_NODE_LED,
    /* The screenshot row below the composer (0.9.27): what the open chat's
     * unsent message carries, Screenshot, and Remove. */
    OC_GID_ATTACH,
    OC_GID_SHOT,
    OC_GID_ATTACH_REMOVE,
    /* File... (0.9.35): the file requester; files also come by drag & drop. */
    OC_GID_FILE,
    /* The Gateway terminal (1.0.17): opens one more terminal window. */
    OC_GID_TERMINAL,
    OC_GID_LAST
};

/* Most characters (plus the NUL) of the sidebar search field. */
#define OC_CHAT_WINDOW_SEARCH_CAPACITY 64U

/* What the box depends on. */
typedef struct oc_chat_window_screen {
    long width;
    long height;
    /* The screen font's height (0 when the screen has none). */
    unsigned int font_height;
    long bar_height;
    /* The window opens on the app's own screen (full screen, fixed). */
    int own_screen;
} oc_chat_window_screen;

/* The remembered Workbench box (Companion.prefs). */
typedef struct oc_chat_window_saved {
    int remember;
    long left;
    long top;
    unsigned long width;
    unsigned long height;
} oc_chat_window_saved;

typedef struct oc_chat_window_layout {
    long left;
    long top;
    unsigned long width;
    unsigned long height;
    /* The remembered box is used (the window is not centred). */
    int restore;
    /* Centre on the screen (neither remembered nor own screen). */
    int center;
    /* The composer: the established editor height plus one font line. */
    unsigned long composer_height;
    /* Least size of the transcript group. */
    unsigned long transcript_min_width;
    unsigned long transcript_min_height;
} oc_chat_window_layout;

/* 0 when the own screen leaves no usable room (no window then). */
int oc_chat_window_layout_for(const oc_chat_window_screen *screen,
    const oc_chat_window_saved *saved, oc_chat_window_layout *layout);

/*
 * The composer's first shown line as texteditor.gadget reports it
 * (GA_TEXTEDITOR_Prop_First, Prop_Entries, Prop_Visible, all in lines).
 * After Return and Backspace on a scrolled composer the gadget can keep a
 * first line outside 0 .. entries - visible (seen: 0xffffffff with 4 of 4
 * lines, 4 with 6 of 4) while the text is drawn from the clamped line; its
 * cursor is then drawn that many lines off, a full line below the text.
 * Returns 1 and the line to set when first is out of range, else 0.
 */
int oc_chat_composer_first_fix(unsigned long first, unsigned long entries,
    unsigned long visible, unsigned long *fixed);

/*
 * Between two looks at the composer (prev_first and prev_entries, then
 * first and entries): 1 when lines were removed and the gadget's first
 * line moved up with them. texteditor.gadget then can keep painting the
 * old lines one line further down than its first line and cursor (0.9.31
 * native proof: Return three times, Backspace four times, 7 lines from
 * line 2 became 4 lines from line 0 painted from line 1), so the cursor
 * stands a line below the place where typing goes on. Out-of-range first
 * lines are oc_chat_composer_first_fix's.
 */
int oc_chat_composer_shrunk(unsigned long prev_first, unsigned long prev_entries,
    unsigned long first, unsigned long entries);

/*
 * Every view of the composer that was seen, in order: the gadget's own
 * notifications (ICA_TARGET ICTARGET_IDCMP; one per change, carrying only
 * the attributes that changed) and the window's own looks. A single look
 * per wakeup misses the step in between when keys come faster than the
 * wakeups (0.9.32, PiStorm: Return, Return, Backspace at the end of long
 * prose went 6 lines from line 1, 8 from line 3, 7 from line 1; looked at
 * only before and after, nothing seemed removed). A shrink between any two
 * views (oc_chat_composer_shrunk, from the last view before values began
 * to fall: also when lines and first line are notified apart) stays
 * pending until taken, and so do lines removed in a view whose first line
 * moved down (texteditor.gadget 47.69 at a quick Return, Return,
 * Backspace: 9 lines from line 4, then 8 lines from line 5).
 */
typedef struct oc_chat_composer_track {
    int valid;
    unsigned long first;
    unsigned long entries;
    unsigned long base_first;
    unsigned long base_entries;
    int pending;
} oc_chat_composer_track;

void oc_chat_composer_track_reset(oc_chat_composer_track *track);
/* has_first / has_entries: whether the view carries that attribute; a
 * missing one keeps its last value. Nothing is judged before both are known. */
void oc_chat_composer_track_note(oc_chat_composer_track *track, int has_first,
    unsigned long first, int has_entries, unsigned long entries);
/* 1 once per shrink seen since the last take. */
int oc_chat_composer_track_take(oc_chat_composer_track *track);

/* What the locked controls depend on. */
typedef struct oc_chat_controls_input {
    /* A command, one-shot worker or closing session runs, or the history
     * refresh after a reply is pending. */
    int busy;
    /* No identity yet: nothing can authenticate. */
    int need_identity;
    /* The restored chat is not confirmed yet. */
    int check_restored_chat;
    /* The read-only archive is shown. */
    int archive_view;
    /* The open chat has a message on the Gateway's side (Abbrechen acts
     * on it; a held one does not count since #122). */
    int own_message_active;
    /* A screenshot is under way (Abbrechen stops it). */
    int shot_active;
    /* The open chat's unsent message carries a picture (Remove acts on it). */
    int draft_picture;
    /* The file requester is open (0.9.35): no second one. */
    int file_picking;
} oc_chat_controls_input;

/* The controls that follow the state, in the order they are applied. */
#define OC_CHAT_CONTROLS 12U
extern const unsigned int oc_chat_controls[OC_CHAT_CONTROLS];

/* disabled[i] for oc_chat_controls[i]: 1 locked, 0 usable. */
void oc_chat_window_controls(const oc_chat_controls_input *input,
    int disabled[OC_CHAT_CONTROLS]);


/* --- Window input ---------------------------------------------------------
 *
 * What the window's input means (the window side of the IDCMP hook and the
 * Edit menu), as idcmp_hook, update_rmb_trap, copy_marked_text and
 * paste_into_composer in src/openclaw_app.c decided inline up to 0.9.18:
 *
 *  - one IDCMP message: the right-button trap over the session tree
 *    (WFLG_RMBTRAP only there, so the menu bar keeps working elsewhere), a
 *    right press that opens the tree's context menu, the transcript's mouse
 *    selection, ReAction's deferred refresh and layout notifications,
 *    explicit scroll keys, and the entropy collector's input;
 *  - Copy (Right-Amiga+C): the transcript's marked text first, else the
 *    composer's marked text, else nothing; Paste (Right-Amiga+V) always goes
 *    into the composer; and the status texts for both.
 *
 * oc_chat_window_amiga reads the IntuiMessage, changes the window flag and
 * owns the clipboard; the window carries a plan out on its own state.
 * tests/test_chat_input.c pins these rules.
 */

typedef enum oc_chat_input_class {
    OC_CHAT_INPUT_OTHER = 0,
    OC_CHAT_INPUT_MOUSEMOVE = 1,
    OC_CHAT_INPUT_MOUSEBUTTONS = 2,
    OC_CHAT_INPUT_RAWKEY = 3,
    /* IDCMP_IDCMPUPDATE (ReAction's deferred notifications). */
    OC_CHAT_INPUT_UPDATE = 4
} oc_chat_input_class;

typedef struct oc_chat_input_event {
    oc_chat_input_class kind;
    /* RAWKEY: the key code (with the up prefix). */
    unsigned int code;
    /* MOUSEBUTTONS: the right button went down. */
    int menu_down;
    /* The pointer, window coordinates. */
    int x;
    int y;
    /* UPDATE: LAYOUT_RequestRefresh / LAYOUT_RequestLayout is present. */
    int refresh_request;
    int layout_request;
} oc_chat_input_event;

/* A gadget's box in window coordinates (present = 0: no gadget). */
typedef struct oc_chat_input_box {
    int present;
    int left;
    int top;
    int width;
    int height;
} oc_chat_input_box;

typedef struct oc_chat_input_state {
    int window_open;
    /* WFLG_RMBTRAP is set now. */
    int rmb_trapped;
    int need_identity;
    int entropy_open;
    oc_chat_input_box tree;
} oc_chat_input_state;

typedef enum oc_chat_input_trap {
    OC_CHAT_INPUT_TRAP_KEEP = 0,
    OC_CHAT_INPUT_TRAP_SET = 1,
    OC_CHAT_INPUT_TRAP_CLEAR = 2
} oc_chat_input_trap;

typedef enum oc_chat_input_update {
    OC_CHAT_INPUT_UPDATE_NONE = 0,
    /* RefreshGList of the root layout (counted as a refresh). */
    OC_CHAT_INPUT_UPDATE_REFRESH = 1,
    /* RethinkLayout after the transcript was invalidated (a layout). */
    OC_CHAT_INPUT_UPDATE_LAYOUT = 2,
    /* An update without either notification: nothing. */
    OC_CHAT_INPUT_UPDATE_OTHER = 3
} oc_chat_input_update;

typedef enum oc_chat_input_entropy {
    OC_CHAT_INPUT_ENTROPY_NONE = 0,
    OC_CHAT_INPUT_ENTROPY_KEY = 1,
    OC_CHAT_INPUT_ENTROPY_MOVE = 2
} oc_chat_input_entropy;

/*
 * In this order: trap (the pointer entered or left the tree); context
 * (a right press over the tree: remember the position, open the menu once
 * the window's input is handled; nothing else); transcript (the message
 * goes to the transcript's selection); update (a deferred notification;
 * nothing after it); scroll_key (explicit scroll input); entropy.
 */
typedef struct oc_chat_input_plan {
    oc_chat_input_trap trap;
    int context;
    int transcript;
    oc_chat_input_update update;
    int scroll_key;
    oc_chat_input_entropy entropy;
} oc_chat_input_plan;

void oc_chat_input_plan_message(const oc_chat_input_event *event, const oc_chat_input_state *state,
    oc_chat_input_plan *plan);
/* The pointer is over the tree (and the tree takes input: an identity exists). */
int oc_chat_input_over_tree(const oc_chat_input_state *state, int x, int y);
/* A raw key that scrolls the transcript: the NewMouse wheel codes
 * (0x7A..0x7D), cursor keys (0x4C..0x4F) and Page Up/Down (0x48, 0x49);
 * pressed or released. */
int oc_chat_input_scroll_key(unsigned int code);

/* --- Copy and Paste ------------------------------------------------------ */

typedef enum oc_chat_copy_source {
    /* No window: nothing happens, no text. */
    OC_CHAT_COPY_NONE = 0,
    OC_CHAT_COPY_TRANSCRIPT = 1,
    OC_CHAT_COPY_COMPOSER = 2,
    /* MSG_NOTHING_SELECTED. */
    OC_CHAT_COPY_NOTHING = 3
} oc_chat_copy_source;

/* composer_marked is only asked when the transcript has no marked text. */
oc_chat_copy_source oc_chat_copy_from(int window_open, int transcript_marked, int composer_marked);
/* The status after a copy from source (ok: the write succeeded); 0 for none. */
unsigned long oc_chat_copy_text(oc_chat_copy_source source, int ok);

typedef enum oc_chat_paste {
    OC_CHAT_PASTE_NONE = 0,
    /* No identity yet: MSG_PASTE_LATER, the composer is locked. */
    OC_CHAT_PASTE_LATER = 1,
    /* Activate the composer and paste. */
    OC_CHAT_PASTE_NOW = 2
} oc_chat_paste;

oc_chat_paste oc_chat_paste_plan(int window_open, int need_identity);
unsigned long oc_chat_paste_text(int ok);

#endif
