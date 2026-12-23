#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <devices/timer.h>
#include <dos/dostags.h>
#include <exec/memory.h>
#include <exec/ports.h>
#include <graphics/displayinfo.h>
#include <graphics/gfxbase.h>
#include <graphics/modeid.h>
#include <graphics/rastport.h>
#include <graphics/rpattr.h>
#include <graphics/layers.h>
#include <graphics/text.h>
#include <graphics/view.h>
#include <libraries/gadtools.h>
#include <intuition/gadgetclass.h>
#include <intuition/intuition.h>
#include <intuition/intuitionbase.h>
#include <reaction/reaction.h>
#include <reaction/reaction_macros.h>
#include <utility/hooks.h>
#include <workbench/startup.h>
#include <workbench/workbench.h>

#include <classes/window.h>
#include <gadgets/button.h>
#include <gadgets/layout.h>
#include <gadgets/listbrowser.h>
#include <gadgets/scroller.h>
#include <gadgets/space.h>
#include <gadgets/string.h>
#include <gadgets/texteditor.h>
#include <images/label.h>

#include <proto/button.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/icon.h>
#include <proto/intuition.h>
#include <proto/label.h>
#include <proto/layout.h>
#include <proto/listbrowser.h>
#include <proto/scroller.h>
#include <proto/space.h>
#include <proto/string.h>
#include <proto/texteditor.h>
#include <proto/utility.h>
#include <proto/window.h>
#include <clib/alib_protos.h>

#include "openclaw/oc_app_options.h"
#include "openclaw/oc_app_proof_amiga.h"
#include "openclaw/oc_app_settings_amiga.h"
#include "openclaw/oc_app_start.h"
#include "openclaw/oc_chat_timer_amiga.h"
#include "openclaw/oc_chat_transcript.h"
#include "openclaw/oc_chat_amiga.h"
#include "openclaw/oc_chat_events.h"
#include "openclaw/oc_chat_send.h"
#include "openclaw/oc_chat_screen_amiga.h"
#include "openclaw/oc_chat_window_amiga.h"
#include "openclaw/oc_charset.h"
#include "openclaw/oc_config.h"
#include "openclaw/oc_config_amiga.h"
#include "openclaw/oc_credstore.h"
#include "openclaw/oc_entropy_amiga.h"
#include "openclaw/oc_history.h"
#include "openclaw/oc_identity.h"
#include "openclaw/oc_keystore.h"
#include "openclaw/oc_live_reply.h"
#include "openclaw/oc_node_led_amiga.h"
#include "openclaw/oc_node_status.h"
#include "openclaw/oc_popup_amiga.h"
#include "openclaw/oc_prefs_amiga.h"
#include "openclaw/oc_session_archive.h"
#include "openclaw/oc_session_tree.h"
#include "openclaw/oc_sidebar_amiga.h"
#include "openclaw/oc_text.h"
#include "openclaw/oc_text_amiga.h"
#include "openclaw/oc_transcript_amiga.h"
#include "openclaw/oc_transcript_layout.h"
#include "openclaw/oc_transcript_view.h"
#include "openclaw/oc_version.h"
#include "openclaw/oc_worker.h"
#include "openclaw/oc_worker_amiga.h"

/* Sidebar views: the active roster, and the read-only archive. */
#define APP_VIEW_ACTIVE OC_SIDEBAR_ACTIVE
#define APP_VIEW_ARCHIVE OC_SIDEBAR_ARCHIVE
#define APP_LAST_CHAT "T:OpenClawLastChat"
#define APP_COMPOSER_DRAFT "T:OpenClawComposer.draft"
/* Shown while no Gateway address is configured: nothing connects until the
 * user enters one (there is no compiled-in address). */
#define APP_NO_GATEWAY_STATUS oc_text(MSG_NO_GATEWAY_STATUS)
#define APP_NO_GATEWAY_TEXT oc_text(MSG_NO_GATEWAY_TEXT)

struct IntuitionBase *IntuitionBase = NULL;
struct GfxBase *GfxBase = NULL;
struct Library *IconBase = NULL;
struct Library *UtilityBase = NULL;
const char openclaw_version_tag[] = "\0" OC_APP_VERSTAG;
/* vbcc startup: at least this much stack, whatever the start path (a Shell
 * with the default 4 KB stack, WBDock, a script, or Workbench without the
 * icon's stack). Equals the stack of AmiCrab.info. */
long __stack = 65536L;
/* AUTOPREFS=page is bounded by oc_app_options; both must count the same pages. */
typedef char app_prefs_pages_agree[OC_APP_PREFS_PAGES == OC_PREFS_PAGES ? 1 : -1];
/* The search gadget's text fits the sidebar's per-view search copy. */
typedef char app_search_agrees[OC_SA_SEARCH_CAPACITY == OC_CHAT_WINDOW_SEARCH_CAPACITY ? 1 : -1];

typedef struct app_state {
    /* Command-line start options and proof hook paths (oc_app_options.h);
     * the connection overrides went into turn.config. Never saved. */
    oc_app_options options;
    /* The proof hook files of those paths (oc_app_proof_amiga.h). */
    oc_app_proof_amiga proof;
    Object *window_object;
    struct Window *window;
    struct Gadget *gadgets[OC_GID_LAST];
    /* The Project and Edit menus the window object was built with. */
    oc_chat_window_menu menu;
    /* GA_Disabled last applied per gadget: 0 unknown, 1 enabled, 2 disabled. */
    unsigned char disabled_shown[OC_GID_LAST];
    struct MsgPort *worker_port;
    struct MsgPort *app_port;
    struct Hook idcmp_hook;
    oc_amiga_worker worker;
    oc_chat_amiga_turn turn;
    /* Input events feed this collector; it creates a missing identity and
     * contributes fresh bytes to every job once it is ready. */
    oc_entropy_amiga entropy;
    int entropy_open;
    int need_identity;
    int identity_failed;
    unsigned long reported_bits;
    /*
     * The session sidebar (oc_sidebar_amiga.h): the active and archive
     * rosters with their staleness, the listbrowser rows of the view they
     * were built for, disclosure choices, the render hook and the rows it
     * drew (for the right-click hit test and the SIDEBARLOG= proof).
     */
    oc_sidebar_amiga sidebar;
    /*
     * What the sidebar does between events (oc_sidebar_actions.h): the
     * view shown and the list a SESSIONS job reads (results join the list
     * the worker says it read, turn.sessions_view), the deferred first
     * page, "Weitere laden" and AUTOMORE pages, each view's search, the
     * ARCHIVE target, a chat chosen while a command ran, and the right
     * button over the tree (WFLG_RMBTRAP only there, so the menu bar keeps
     * working everywhere else).
     */
    oc_sa_nav nav;
    char title[2][OC_SESSION_TREE_TITLE_CAPACITY];
    int title_index;
    /*
     * What the transcript shows (oc_chat_transcript.h): the loaded history
     * (pages merged by the Gateway's message seq), its paging state, and
     * local entries that are not persisted yet (the sent text, the live
     * reply, notices). Both grow with free memory.
     */
    oc_chat_transcript contents;
    /* The painted transcript (oc_transcript_amiga.h): the contents last
     * shown, wrap cache, pens, selection and scroller. */
    oc_transcript_amiga transcript;
    /* "Verbindung testen" time limit in app_ticks() (oc_chat_timer.h). */
    oc_chat_test_limit test_limit;
    /* Startup without a connection: the automatic attempts' backoff in
     * app_ticks() (oc_chat_timer.h). */
    oc_chat_retry retry;
    /*
     * The view the window wants (oc_tv_follow): the newest lines while
     * following, else the reader's position as its distance from the end.
     * Only explicit scroll input (scroller, wheel, cursor/page keys, a
     * selection drag) changes it; every other move of the view (a resize or
     * relayout rewrapping the text, clamping) is returned to it. It also
     * gathers that input and relayouts until the next check.
     */
    oc_tv_follow scroll;
    /* Proof hook: the deferred layouts and refreshes the window serviced. */
    unsigned long layouts;
    unsigned long refreshes;
    unsigned long status_draws;
    /* The node's files in the program drawer (Start-OpenClawNode uses them):
     * a token typed in Einstellungen also pairs a node that has none yet. */
    char node_token_path[512];
    char node_credential_path[512];
    /* Two buffers, so the status button always receives a fresh string. */
    char status[2][160];
    int status_index;
    unsigned long live_merges;
    /* Transcript updates done in place, and by setting the whole document. */
    unsigned long edits;
    unsigned long replacements;
    /*
     * The persistent chat session as the window sees it (oc_chat_events.h,
     * oc_ce_life): session running, command posted, a failed session, the
     * link state, the history refresh after a reply, and the worker jobs
     * started (proof hook; 0 while no Gateway is configured).
     */
    oc_ce_life life;
    /* Node LED before "Senden" (oc_node_led_amiga.h): the node's own
     * published status, the start/stop control, its pens and timer. */
    oc_node_led_amiga node_led;
    /* Stable native-charset copy exported from texteditor.gadget before the
     * worker starts; the gadget owns its editable storage. */
    char composer[OC_CHAT_AMIGA_INPUT_CAPACITY];
    int restore_notice;
    int want_quit;
    int terminal_seen;
    /* The open chat's streamed reply (oc_live_reply.h): its newest text,
     * when it was last drawn, and the proof counters. */
    oc_live_reply live;
    /* The window's one timer (oc_chat_timer.h): live draws, outbox poll,
     * reconnect, connection test limit, activity and title checks. */
    oc_chat_timer_amiga timer;
    /*
     * 0.7.0 settings: the durable model behind the Einstellungen window.
     * Compiled defaults and icon ToolTypes stay the migration fallback; a
     * found ENV:/ENVARC: file wins, and proof CLI arguments win over both.
     */
    oc_app_config settings;
    int settings_found;
    /* The chat window's screen (oc_chat_screen_amiga.h): the locked
     * default public screen or the private own screen, and why the last
     * start fell back to the Workbench ("" when it did not; shown in the
     * status, the transcript, the title bar and the Einstellungen Chat
     * page). */
    oc_chat_screen_amiga display;
    unsigned long locale_strings;
    oc_prefs_window prefs;
    /* Credential/token bases (ToolTypes/arguments, PROGDIR resolved); the
     * active gateway's slot suffix is appended to these. */
    char base_credential_path[512];
    char base_token_path[512];
    /*
     * Senden and Abbrechen (oc_chat_send.h): the 0.9.3 outbox (every
     * message from Senden until its run ended, a FIFO per chat), the
     * running SEND's and ABORT's message, released runs to forget and the
     * pause after an unwritten message. send_utf8 holds a typed message
     * while it is queued (turn.message belongs to the worker during a
     * command).
     */
    oc_chat_send send;
    char send_utf8[OC_CHAT_OUTBOX_TEXT_CAPACITY];
    /*
     * The rows' marks (oc_sidebar.h): 0.9.8 unread replies (bold), the
     * activity symbol (foreign run facts; own runs from the outbox) and
     * unnamed chats waiting for the Gateway's automatic title, with the
     * quiet roster check they share. UNREADLOG= and ACTIVITYLOG= proof
     * hooks show them after every change.
     */
    oc_sidebar_marks marks;
} app_state;

/* Sidebar activity symbol (defined with the tree code below). */
static void write_activity_marker(app_state *app);
static void sidebar_log(app_state *app, const char *what, unsigned long value);
static void activity_sync(app_state *app);
static void activity_arm(app_state *app);

static void copy_text(char *output, size_t capacity, const char *input)
{
    size_t length;
    if (capacity == 0U) return;
    if (input == NULL) input = "";
    length = strlen(input);
    if (length >= capacity) length = capacity - 1U;
    memcpy(output, input, length);
    output[length] = '\0';
}

/*
 * A successful self-update ends this process with CTRL-C and starts the new
 * binary. T: is deliberately volatile: it bridges that restart without
 * turning an unfinished message into durable application state.
 */
/* T: survives the updater's graceful process restart, but not a reboot.
 * Keep chat selection separate from the configured default; the record's
 * format is oc_app_last_chat_*. Returns whether a saved draft belongs to
 * this chat (no record at all: a legacy draft, which does). */
static int restore_last_chat(app_state *app)
{
    FILE *file;
    char expected[OC_APP_LAST_CHAT_SCOPE_CAPACITY];
    char key[OC_CHAT_SESSION_CAPACITY];
    int found;
    file = fopen(APP_LAST_CHAT, "rb");
    if (file == NULL) return 1; /* Legacy draft without a location record. */
    if (app->options.explicit_session || app->options.auto_new_thread ||
            app->options.auto_message[0] != '\0') {
        fclose(file);
        return 0;
    }
    oc_app_last_chat_scope(expected, app->settings.active, &app->turn.config);
    found = oc_app_last_chat_read(file, expected, key, sizeof(key));
    fclose(file);
    if (!found) return 0;
    copy_text(app->turn.config.session_key, sizeof(app->turn.config.session_key), key);
    app->turn.check_restored_chat = !oc_session_key_is_main(key);
    return 1;
}

static void save_last_chat(app_state *app)
{
    FILE *file;
    char scope[OC_APP_LAST_CHAT_SCOPE_CAPACITY];
    int ok;
    oc_app_last_chat_scope(scope, app->settings.active, &app->turn.config);
    file = fopen(APP_LAST_CHAT, "wb");
    if (file == NULL) return;
    ok = oc_app_last_chat_write(file, scope, app->turn.config.session_key);
    if (fclose(file) != 0) ok = 0;
    if (!ok) (void)DeleteFile((CONST_STRPTR)APP_LAST_CHAT);
}

/* A draft is read once: the file is deleted whatever it held. */
static int load_composer_draft(char *output, size_t capacity)
{
    FILE *file;
    int ok;
    if (output == NULL || capacity < 2U) return 0;
    output[0] = '\0';
    file = fopen(APP_COMPOSER_DRAFT, "rb");
    if (file == NULL) return 0;
    ok = oc_app_draft_read(file, output, capacity);
    fclose(file);
    (void)DeleteFile((CONST_STRPTR)APP_COMPOSER_DRAFT);
    return ok;
}

static void save_composer_draft(app_state *app)
{
    STRPTR exported;
    FILE *file;
    size_t length;
    exported = (STRPTR)DoGadgetMethod(app->gadgets[OC_GID_INPUT], app->window, NULL,
        GM_TEXTEDITOR_ExportText, NULL);
    if (exported == NULL || exported[0] == '\0') {
        if (exported != NULL) FreeVec(exported);
        (void)DeleteFile((CONST_STRPTR)APP_COMPOSER_DRAFT);
        return;
    }
    length = strlen((const char *)exported);
    if (length >= OC_CHAT_AMIGA_INPUT_CAPACITY) length = OC_CHAT_AMIGA_INPUT_CAPACITY - 1U;
    file = fopen(APP_COMPOSER_DRAFT, "wb");
    if (file == NULL) {
        (void)DeleteFile((CONST_STRPTR)APP_COMPOSER_DRAFT);
        FreeVec(exported);
        return;
    }
    if (fwrite(exported, 1U, length, file) != length) {
        fclose(file);
        (void)DeleteFile((CONST_STRPTR)APP_COMPOSER_DRAFT);
        FreeVec(exported);
        return;
    }
    fclose(file);
    FreeVec(exported);
}

static void format_ulong(char *output, unsigned long value)
{
    char digits[12];
    unsigned int used;
    used = 0U;
    do {
        digits[used++] = (char)('0' + (int)(value % 10UL));
        value /= 10UL;
    } while (value != 0UL && used < sizeof(digits));
    while (used != 0U) *output++ = digits[--used];
    *output = '\0';
}

static int resolve_progdir_path(char *path, size_t capacity, BPTR program_dir)
{
    char directory[512];
    char resolved[512];
    const char *leaf;
    size_t directory_length;
    size_t leaf_length;
    int needs_separator;
    if (path == NULL || capacity == 0U || strncmp(path, "PROGDIR:", 8U) != 0)
        return 1;
    leaf = path + 8U;
    if (leaf[0] == '\0') return 0;
    if (program_dir == (BPTR)0 || !NameFromLock(program_dir, directory,
            (LONG)sizeof(directory))) return 0;
    directory_length = strlen(directory);
    leaf_length = strlen(leaf);
    needs_separator = directory_length != 0U &&
        directory[directory_length - 1U] != ':' &&
        directory[directory_length - 1U] != '/';
    if (directory_length + (needs_separator ? 1U : 0U) + leaf_length >=
            sizeof(resolved) ||
        directory_length + (needs_separator ? 1U : 0U) + leaf_length >= capacity)
        return 0;
    strcpy(resolved, directory);
    if (needs_separator) strcat(resolved, "/");
    strcat(resolved, leaf);
    copy_text(path, capacity, resolved);
    return 1;
}

static int resolve_worker_paths(oc_chat_amiga_config *config, BPTR program_dir)
{
    return resolve_progdir_path(config->identity_path, sizeof(config->identity_path), program_dir) &&
        resolve_progdir_path(config->credential_path, sizeof(config->credential_path), program_dir) &&
        resolve_progdir_path(config->token_path, sizeof(config->token_path), program_dir);
}

/* Icon ToolTypes (oc_app_tooltype_apply): only the known names are read. */
static void apply_tooltypes(oc_chat_amiga_config *config, struct DiskObject *icon)
{
    unsigned int i;
    if (icon == NULL || icon->do_ToolTypes == NULL) return;
    for (i = 0U; i < OC_APP_TOOLTYPE_COUNT; i++)
        oc_app_tooltype_apply(config, oc_app_tooltype_names[i],
            (const char *)FindToolType((CONST_STRPTR *)icon->do_ToolTypes,
                (CONST_STRPTR)oc_app_tooltype_names[i]));
}

static void set_status(app_state *app, const char *text);
static void set_busy(app_state *app, int busy);
static void stop_session(app_state *app);

/* Fresh installs have no Gateway address until the user enters one. */
static int gateway_missing(const app_state *app)
{
    return app->turn.config.host[0] == '\0';
}

static int start_job(app_state *app, oc_chat_amiga_job job);
static void load_more_sessions(app_state *app);
static int start_node(app_state *app);
static void rebuild_tree(app_state *app);
static int load_view(app_state *app);
static void show_transcript(app_state *app);
static void release_page(app_state *app);
static int app_busy(app_state *app);
static void node_led_update(app_state *app);
static void set_ready_status(app_state *app);
static void refresh_controls(app_state *app);
static void pump_work(app_state *app);
static void switch_session(app_state *app, const char *key);

/* The transcript's styles and colours from the settings; obtained pens
 * are dropped, the next paint is full. */
static void configure_transcript(app_state *app)
{
    oc_transcript_appearance appearance;
    appearance.styles[0].bold = app->settings.assistant_bold;
    appearance.styles[0].italic = app->settings.assistant_italic;
    appearance.styles[1].bold = app->settings.user_bold;
    appearance.styles[1].italic = app->settings.user_italic;
    appearance.styles[0].color_index = 0;
    appearance.styles[1].color_index = 0;
    appearance.user_system_color = app->settings.user_system_color;
    appearance.user_rgb = app->settings.user_rgb;
    appearance.assistant_system_color = app->settings.assistant_system_color;
    appearance.assistant_rgb = app->settings.assistant_rgb;
    oc_transcript_amiga_set_appearance(&app->transcript, &appearance);
}

/* Short pairing summary of the applied connection, for the window. */
static void pair_state_text(app_state *app, char *output, size_t capacity)
{
    oc_app_settings_amiga_pair_state(app->turn.config.gateway_id,
        app->turn.config.credential_path, output, capacity);
}

static void open_prefs(app_state *app, unsigned int page)
{
    char mode[OC_CONFIG_AMIGA_EXEC_CAPACITY];
    char pair[80];
    const char *exec_mode;
    exec_mode = oc_app_settings_amiga_exec_mode(mode, sizeof(mode));
    pair_state_text(app, pair, sizeof(pair));
    if (!oc_prefs_open(&app->prefs, app->display.screen, app->display.own != NULL,
            app->display.note, &app->settings, exec_mode, pair,
            page, app->options.paths.prefs[0] != '\0' ? app->options.paths.prefs : NULL))
        set_status(app, oc_text(MSG_PREFS_OPEN_FAILED));
}

/*
 * The transcript is painted by oc_transcript_amiga (text, wrap cache, pens,
 * selection, scroller); the window decides what it shows and where the
 * view goes (oc_tv_follow).
 */

/* Status line for the transcript painter (it may run in the render hook). */
static void transcript_report(void *user, unsigned long message_id)
{
    set_status((app_state *)user, oc_text(message_id));
}

/* Migration: a stored free RGB value becomes its nearest offered pen. */
static void snap_colors_to_palette(app_state *app)
{
    unsigned long palette[OC_PREFS_PALETTE_MAX];
    unsigned int count;
    count = oc_prefs_screen_palette(app->display.screen, palette, OC_PREFS_PALETTE_MAX);
    if (count == 0U) return;
    app->settings.user_rgb =
        palette[oc_palette_nearest(palette, count, app->settings.user_rgb)];
    app->settings.assistant_rgb =
        palette[oc_palette_nearest(palette, count, app->settings.assistant_rgb)];
}

/* Cursor column and line, top line, line count and visible lines. */
static void composer_view(app_state *app, ULONG view[5])
{
    view[0] = view[1] = view[2] = view[3] = view[4] = 0UL;
    GetAttr(GA_TEXTEDITOR_CursorX, (Object *)app->gadgets[OC_GID_INPUT], &view[0]);
    GetAttr(GA_TEXTEDITOR_CursorY, (Object *)app->gadgets[OC_GID_INPUT], &view[1]);
    GetAttr(GA_TEXTEDITOR_Prop_First, (Object *)app->gadgets[OC_GID_INPUT], &view[2]);
    GetAttr(GA_TEXTEDITOR_Prop_Entries, (Object *)app->gadgets[OC_GID_INPUT], &view[3]);
    GetAttr(GA_TEXTEDITOR_Prop_Visible, (Object *)app->gadgets[OC_GID_INPUT], &view[4]);
}

/* A gadget's screen box, as an input.device proof clicks it (layout
 * children are not on the window's gadget list). */
static oc_app_proof_box gadget_box(app_state *app, const char *name, unsigned int id)
{
    oc_app_proof_box box;
    const struct Gadget *gadget;
    gadget = app->gadgets[id];
    box.name = name;
    box.left = (long)(app->window->LeftEdge + gadget->LeftEdge);
    box.top = (long)(app->window->TopEdge + gadget->TopEdge);
    box.width = (long)gadget->Width;
    box.height = (long)gadget->Height;
    return box;
}

/*
 * Proof hook (SCROLLLOG=): one line per transcript view change, and in
 * "<log>.geo" the view, the screen boxes of the controls an input.device
 * proof clicks, and how many transcript updates were made in place or as
 * a whole document.
 */
static void log_view(app_state *app, const char *reason)
{
    oc_app_view_report report;
    ULONG first;
    ULONG total;
    ULONG visible;
    ULONG composer[5];
    struct IBox box;
    unsigned int i;
    if (!oc_app_proof_amiga_wants_view(&app->proof) || app->window == NULL) return;
    oc_transcript_amiga_view(&app->transcript, &first, &total, &visible);
    report.first = (unsigned long)first;
    report.total = (unsigned long)total;
    report.visible = (unsigned long)visible;
    report.older_loading = app->contents.older_loading;
    report.follow = app->scroll.follow;
    report.boxes[0] = gadget_box(app, "scroller", OC_GID_TRANSCRIPT_SCROLL);
    report.has_font = oc_transcript_amiga_box(&app->transcript, &box, &report.font_height);
    if (report.has_font) {
        report.boxes[1].name = "transcript";
        report.boxes[1].left = (long)(app->window->LeftEdge + box.Left);
        report.boxes[1].top = (long)(app->window->TopEdge + box.Top);
        report.boxes[1].width = (long)box.Width;
        report.boxes[1].height = (long)box.Height;
    } else {
        report.boxes[1] = gadget_box(app, "transcript", OC_GID_TRANSCRIPT);
    }
    report.boxes[2] = gadget_box(app, "input", OC_GID_INPUT);
    report.boxes[3] = gadget_box(app, "nodeled", OC_GID_NODE_LED);
    report.boxes[4] = gadget_box(app, "send", OC_GID_SEND);
    report.boxes[5] = gadget_box(app, "search", OC_GID_SEARCH);
    report.close_left = (long)app->window->LeftEdge;
    report.close_top = (long)app->window->TopEdge;
    report.border_top = (long)app->window->BorderTop;
    report.edits = app->edits;
    report.replacements = app->replacements;
    report.live_events = app->live.events;
    report.live_draws = app->live.draws;
    report.paints = oc_transcript_amiga_paints(&app->transcript);
    report.lines = oc_transcript_amiga_lines(&app->transcript);
    composer_view(app, composer);
    for (i = 0U; i < 5U; i++) report.composer[i] = (unsigned long)composer[i];
    report.layouts = app->layouts;
    report.refreshes = app->refreshes;
    report.status_draws = app->status_draws;
    report.status_text = app->status[app->status_index];
    report.jobs = oc_ce_life_jobs(&app->life);
    oc_app_proof_amiga_view(&app->proof, &report, reason);
}

/* Proof hook: one line whenever the composer's cursor or view changed. */
static void log_composer(app_state *app)
{
    ULONG view[5];
    unsigned long seen[5];
    unsigned int i;
    if (!oc_app_proof_amiga_wants_view(&app->proof) || app->window == NULL) return;
    composer_view(app, view);
    for (i = 0U; i < 5U; i++) seen[i] = (unsigned long)view[i];
    oc_app_proof_amiga_composer(&app->proof, seen, app->layouts, app->refreshes);
}

static void scroll_transcript_to(app_state *app, ULONG first)
{
    ULONG set;
    if (oc_transcript_amiga_scroll_to(&app->transcript, first, &set))
        oc_tv_follow_scrolled(&app->scroll, set);
}

/* Shows the wanted view (oc_tv_wanted_first) of the current contents. */
static void apply_view(app_state *app)
{
    ULONG first;
    ULONG total;
    ULONG visible;
    if (app->window == NULL) return;
    oc_transcript_amiga_view(&app->transcript, &first, &total, &visible);
    scroll_transcript_to(app, oc_tv_wanted_first(&app->scroll, total, visible));
    oc_tv_follow_applied(&app->scroll, total, visible);
}

static void set_status(app_state *app, const char *text);

/*
 * The idle session keeps the worker and its connection while the window is
 * idle; it never blocks input. Busy means a posted command has not finished,
 * or a one-shot worker (the Einstellungen test) or a closing session still
 * runs.
 */
static int app_busy(app_state *app)
{
    switch (oc_ce_life_busy(&app->life)) {
    case OC_CE_YES:
        return 1;
    case OC_CE_ASK_WORKER:
        return !oc_amiga_worker_finished(&app->worker);
    default:
        return 0;
    }
}

/*
 * Hands what the transcript shows (oc_ct_contents: marker, history, local
 * entries, the open chat's unsent messages) to the painter.
 * FOLLOW shows the newest line; ANCHOR keeps the lines in view where they
 * are while text is inserted above them (older pages, marker changes).
 * When memory is short the previous contents stay.
 */
enum { VIEW_FOLLOW, VIEW_ANCHOR };

static void show_transcript_as(app_state *app, int mode, const char *reason)
{
    char *contents;
    contents = oc_ct_contents(&app->contents, &app->send.outbox, app->turn.config.session_key);
    if (contents == NULL) {
        set_status(app, oc_text(MSG_NO_MEMORY_DISPLAY));
        return;
    }
    oc_transcript_amiga_set_text(&app->transcript, contents);
    app->replacements++;
    /* ANCHOR keeps the distance from the end, so text inserted above the
     * reader leaves the reader's lines in place; a following view always
     * ends at the newest line. */
    oc_tv_follow_contents(&app->scroll, mode == VIEW_FOLLOW);
    if (app->window == NULL) return;
    oc_transcript_amiga_measure(&app->transcript);
    apply_view(app);
    log_view(app, reason);
}

static void show_transcript(app_state *app)
{
    show_transcript_as(app, VIEW_FOLLOW, "output");
}

/* New output goes to the bottom and is scrolled into view. */
static size_t append_transcript(app_state *app, const char *speaker, const char *text)
{
    size_t entry_start;
    if (!oc_ct_append_entry(&app->contents, speaker, text, &entry_start))
        set_status(app, oc_text(MSG_NO_MEMORY_DISPLAY));
    show_transcript(app);
    return entry_start;
}

/* Converts Gateway UTF-8 for display; NULL when memory is short. */
static char *to_amiga(const char *text)
{
    char *converted;
    size_t capacity;
    if (text == NULL) text = "";
    capacity = strlen(text) + 1U;
    converted = (char *)AllocVec((ULONG)capacity, MEMF_PUBLIC);
    if (converted == NULL) return NULL;
    if (!oc_utf8_to_amiga(text, converted, capacity, NULL)) {
        FreeVec(converted);
        return NULL;
    }
    return converted;
}

static void append_transcript_utf8(app_state *app, const char *speaker, const char *text)
{
    char *converted;
    converted = to_amiga(text);
    if (converted == NULL) {
        append_transcript(app, speaker, oc_text(MSG_REPLY_UNDISPLAYABLE_DOT));
        return;
    }
    append_transcript(app, speaker, converted);
    FreeVec(converted);
}

static unsigned long app_ticks(void)
{
    struct DateStamp stamp;
    DateStamp(&stamp);
    return (unsigned long)stamp.ds_Days * 4320000UL + (unsigned long)stamp.ds_Minute * 3000UL +
        (unsigned long)stamp.ds_Tick;
}

/*
 * Draws the streamed reply as "Assistent (laufend):" and its lines, with no
 * blank line after it: completed lines then reach the gadget as an append
 * at the bottom, and only a still open last line is replaced.
 */
static void draw_live_response(app_state *app)
{
    char *converted;
    oc_ct_live_remove(&app->contents);
    oc_live_taken(&app->live);
    converted = to_amiga(oc_live_text(&app->live));
    if (converted == NULL) {
        set_status(app, oc_text(MSG_REPLY_UNDISPLAYABLE));
        return;
    }
    if (!oc_ct_live_add(&app->contents, converted))
        set_status(app, oc_text(MSG_NO_MEMORY_DISPLAY));
    FreeVec(converted);
    oc_live_drawn(&app->live, app_ticks());
    show_transcript(app);
    oc_app_proof_amiga_text_marker(app->options.paths.stream, "CHAT_STREAMING", oc_live_text(&app->live));
    log_view(app, "live");
}

/*
 * The worker is blocked waiting for this PROGRESS message's acknowledgement,
 * so response is stable while the window task copies it. Fast deltas are
 * coalesced; the terminal history refresh then restores every persisted
 * commentary message and the final answer.
 */
static void show_live_response(app_state *app)
{
    unsigned long delay;
    if (!oc_live_store(&app->live, app->turn.response)) {
        set_status(app, oc_text(MSG_NO_MEMORY_DISPLAY));
        return;
    }
    /* The first delta of a reply, a late one, or no timer: draw now. */
    if (oc_live_plan(&app->live, app->contents.live_visible, app_ticks(),
            oc_chat_timer_amiga_is_open(&app->timer), &delay) == OC_LIVE_DRAW_NOW) {
        oc_chat_timer_amiga_cancel(&app->timer);
        draw_live_response(app);
        if (oc_chat_outbox_used(&app->send.outbox) != 0U)
            oc_chat_timer_amiga_arm(&app->timer, OC_CHAT_TIMER_OUTBOX_POLL_TICKS);
    } else {
        /* A pending (longer) outbox poll gives way; it is re-armed when
         * this timer fires. */
        oc_chat_timer_amiga_cancel(&app->timer);
        oc_chat_timer_amiga_arm(&app->timer, delay);
    }
}

/*
 * The window timer fired (oc_chat_timer.h): draw what arrived since the
 * last live draw, then every other timed duty; each re-arms what it needs.
 */
static void window_timer_fired(app_state *app)
{
    oc_chat_timer_step step;
    unsigned long now;
    if (!oc_chat_timer_amiga_take(&app->timer)) return;
    if (oc_live_due(&app->live, app->contents.live_visible)) draw_live_response(app);
    /* Foreign facts without evidence for too long are dropped. */
    if (oc_sidebar_marks_tick(&app->marks, app_ticks() / 50UL)) write_activity_marker(app);
    if (oc_chat_outbox_used(&app->send.outbox) != 0U) {
        /* Runs silent beyond the reply timeout are reported, not failed. */
        if (oc_chat_outbox_tick(&app->send.outbox, app_ticks() / 50UL) != 0U) {
            set_ready_status(app);
            refresh_controls(app);
        }
        oc_chat_timer_amiga_arm(&app->timer, OC_CHAT_TIMER_OUTBOX_POLL_TICKS);
    }
    /* Busy is asked only once the attempt is due, as before:
     * oc_amiga_worker_finished may end a lost worker locally. */
    now = app_ticks();
    step = oc_chat_retry_tick(&app->retry, now, oc_chat_retry_due(&app->retry, now) &&
        (app_busy(app) || app->need_identity));
    if (step == OC_CHAT_TIMER_ACT) {
        if (!start_job(app, OC_CHAT_AMIGA_JOB_NAVIGATE)) {
            oc_chat_retry_not_started(&app->retry, app_ticks());
            oc_chat_timer_amiga_arm(&app->timer, OC_CHAT_TIMER_POLL_TICKS);
        }
    } else if (step == OC_CHAT_TIMER_WAIT) {
        oc_chat_timer_amiga_arm(&app->timer, OC_CHAT_TIMER_POLL_TICKS);
    }
    step = oc_chat_test_limit_tick(&app->test_limit, app_ticks(),
        oc_chat_test_limit_armed(&app->test_limit) &&
        app->turn.job == OC_CHAT_AMIGA_JOB_TEST && !oc_amiga_worker_finished(&app->worker));
    if (step == OC_CHAT_TIMER_ACT) {
        /* Whatever the worker waits for, the window gets an answer. */
        if (app->prefs.window != NULL)
            oc_prefs_status(&app->prefs, oc_text(MSG_TEST_GIVING_UP));
        (void)oc_amiga_worker_cancel(&app->worker);
    } else if (step == OC_CHAT_TIMER_WAIT) {
        oc_chat_timer_amiga_arm(&app->timer, OC_CHAT_TIMER_POLL_TICKS);
    }
    /* Last: the outbox tick above may have made an own run uncertain, and
     * a shorter poll armed above keeps its interval. */
    activity_sync(app);
    activity_arm(app);
}

static void clear_live_response(app_state *app)
{
    oc_chat_timer_amiga_cancel(&app->timer);
    if (oc_chat_outbox_used(&app->send.outbox) != 0U)
        oc_chat_timer_amiga_arm(&app->timer, OC_CHAT_TIMER_OUTBOX_POLL_TICKS);
    activity_arm(app);
    oc_live_clear(&app->live);
    oc_ct_live_remove(&app->contents);
}

static void release_page(app_state *app)
{
    /* A session's pages belong to its worker, which frees them after the
     * acknowledgement; only a finished one-shot worker leaves one behind. */
    if (oc_ce_life_session_running(&app->life) || !oc_amiga_worker_finished(&app->worker))
        return;
    if (app->turn.page_text != NULL) FreeVec(app->turn.page_text);
    app->turn.page_text = NULL;
}

/*
 * Worker and Gateway errors are UTF-8 (they mix Gateway text with catalog
 * text converted by the worker); the status line shows native text. Empty
 * or unconvertible errors read "Error".
 */
static const char *native_error(const char *utf8, char *output, size_t capacity)
{
    if (utf8 == NULL || utf8[0] == '\0' || !oc_utf8_to_amiga(utf8, output, capacity, NULL))
        return oc_text(MSG_ERROR);
    return output;
}

/* Status text "template" with the error as %s. */
static void set_status_error(app_state *app, unsigned long id, const char *utf8_error)
{
    char error[OC_CHAT_AMIGA_ERROR_CAPACITY];
    char text[OC_CHAT_AMIGA_ERROR_CAPACITY + 96];
    (void)oc_text_format(text, sizeof(text), id, native_error(utf8_error, error, sizeof(error)), NULL);
    set_status(app, text);
}

static void set_status(app_state *app, const char *text)
{
    /* Every streamed delta reports the same status; only a change redraws
     * the button while the user may be typing in the composer. */
    if (strcmp(app->status[app->status_index], text) == 0) return;
    app->status_index ^= 1;
    copy_text(app->status[app->status_index], sizeof(app->status[0]), text);
    app->status_draws++;
    if (app->window != NULL)
        SetGadgetAttrs(app->gadgets[OC_GID_STATUS], app->window, NULL,
            GA_Text, app->status[app->status_index], TAG_END);
}

/* Which controls are locked (oc_chat_window_controls); GA_Disabled is
 * sent only on a real change (oc_chat_window_amiga_controls). */
static void set_busy(app_state *app, int busy)
{
    oc_chat_controls_input input;
    input.busy = busy;
    input.need_identity = app->need_identity;
    input.check_restored_chat = app->turn.check_restored_chat;
    input.archive_view = app->nav.view != APP_VIEW_ACTIVE;
    input.own_message_active =
        oc_chat_outbox_active(&app->send.outbox, app->turn.config.session_key, NULL);
    oc_chat_window_amiga_controls(app->gadgets, app->window, app->disabled_shown, &input);
}

static void refresh_controls(app_state *app)
{
    set_busy(app, app_busy(app) || oc_ce_life_refresh_due(&app->life));
}

/* Display title of the current session: its roster row, else its key. */
static void current_title(app_state *app, char *output, size_t capacity)
{
    char utf8[OC_SESSION_TREE_TITLE_CAPACITY];
    oc_sidebar_title(&app->sidebar.lists.active, app->turn.config.session_key, utf8, sizeof(utf8));
    if (!oc_utf8_to_amiga(utf8, output, capacity, NULL))
        copy_text(output, capacity, app->turn.config.session_key);
}

static void update_title(app_state *app)
{
    app->title_index ^= 1;
    current_title(app, app->title[app->title_index], sizeof(app->title[0]));
    if (app->window != NULL)
        SetGadgetAttrs(app->gadgets[OC_GID_TITLE], app->window, NULL,
            STRINGA_TextVal, app->title[app->title_index], TAG_END);
}

/* Proof hook: the merged roster, one key per line after a summary. */
static void write_roster_marker(app_state *app)
{
    oc_app_proof_amiga_roster(&app->proof, &app->sidebar.lists.active);
}

/* Proof hook: the unread markers after every change. */
static void write_unread_marker(app_state *app)
{
    oc_app_proof_amiga_unread(&app->proof, &app->marks.unread, app->turn.unread_seq);
}

/*
 * A sessions.list page joins the roster of the list the worker read (view),
 * whichever view is shown when it arrives, so active and archived rows
 * never mix. later: a "Weitere laden" page.
 */
static void merge_sessions(app_state *app, int view, const oc_chat_session_entry *page,
    unsigned int count, int later)
{
    if (!oc_sidebar_merge(&app->sidebar.lists, view, page, count, &app->turn.sessions_page, later))
        return;
    /* Title watches and activity facts follow the active rows. */
    if (view == APP_VIEW_ACTIVE &&
        oc_sidebar_marks_page(&app->marks, page, count, app->turn.sessions_activity_seq,
            app_ticks() / 50UL))
        activity_arm(app);
    if (view == APP_VIEW_ARCHIVE) return;
    write_roster_marker(app);
    /* AUTOMORE=n presses "Weitere laden" once idle. */
    oc_sa_nav_page_merged(&app->nav, view, &app->options.auto_more,
        oc_session_roster_can_load_more(&app->sidebar.lists.active));
}

/* Rebuilds the shown view's rows (oc_sidebar_amiga_rebuild). */
static void rebuild_tree_rows(app_state *app)
{
    oc_sidebar_amiga_view shown;
    shown.view = app->nav.view;
    shown.current_key = app->turn.config.session_key;
    shown.query = oc_sa_nav_query(&app->nav, app->nav.view);
    shown.unread = &app->marks.unread;
    shown.activity = &app->marks.activity;
    shown.outbox = &app->send.outbox;
    oc_sidebar_amiga_rebuild(&app->sidebar, app->window, &shown);
}

static void rebuild_tree(app_state *app)
{
    rebuild_tree_rows(app);
    update_title(app);
}

/*
 * A marker changed: the rows are rebuilt (listbrowser nodes may not change
 * while attached) and the list keeps its scroll position.
 */
static void unread_changed(app_state *app)
{
    ULONG top;
    top = oc_sidebar_amiga_top(&app->sidebar);
    /* Only the rows: the title field may be under edit (Umbenennen). */
    rebuild_tree_rows(app);
    oc_sidebar_amiga_set_top(&app->sidebar, app->window, top);
    write_unread_marker(app);
}

/*
 * The render hook was given a taller font than its rows were made for
 * (tree_row_height could not see the gadget's font): rebuild the rows
 * once with that height, keeping the scroll position. The recorded height
 * only grows, so this cannot repeat for the same font.
 */
static void tree_height_check(app_state *app)
{
    ULONG top;
    if (!oc_sidebar_amiga_take_height_stale(&app->sidebar)) return;
    if (app->window == NULL || app->gadgets[OC_GID_TREE] == NULL) return;
    top = oc_sidebar_amiga_top(&app->sidebar);
    rebuild_tree_rows(app);
    oc_sidebar_amiga_set_top(&app->sidebar, app->window, top);
    sidebar_log(app, "ROWHEIGHT", (unsigned long)oc_sidebar_amiga_hook_height(&app->sidebar));
}

/*
 * STAGE_UNREAD: a visible reply arrived in some chat (idle or during any
 * command). The open chat is not marked while its history is shown and the
 * reply appears there anyway (own run's reply, or the live view).
 */
static void unread_event(app_state *app, const oc_worker_event *event)
{
    if (oc_sidebar_marks_reply(&app->marks, app->turn.unread_key, event->detail,
            app->turn.unread_tracked, app->turn.config.session_key, app->settings.live_updates))
        unread_changed(app);
    else
        write_unread_marker(app);
}

/* The open chat's newest page is shown: replies requested with it are read. */
static void unread_page_shown(app_state *app)
{
    if (oc_sidebar_marks_page_shown(&app->marks, app->turn.page_session_key,
            app->turn.config.session_key, app->turn.page_unread_seq))
        unread_changed(app);
}

/* Proof hook: activity facts, rows with the symbol, and redraw counters. */
static void write_activity_marker(app_state *app)
{
    oc_app_activity_report report;
    report.activity = &app->marks.activity;
    report.titles = &app->marks.titles;
    report.outbox = &app->send.outbox;
    report.symbol_rows = oc_sidebar_amiga_running_rows(&app->sidebar);
    report.reports = app->turn.activity_seq;
    report.redraws = app->marks.redraws;
    report.check_failed = app->marks.check_failed;
    report.title_updates = app->marks.title_updates;
    report.open_title = app->title[app->title_index];
    oc_app_proof_amiga_activity(&app->proof, &report, &app->sidebar);
}

/*
 * When facts changed or the outbox's WAITING set moved (oc_sidebar_marks):
 * update the render hook's flags, then redraw the existing gadget once.
 * Keep its nodes attached so selection, scrolling and folding stay intact.
 */
static void activity_sync(app_state *app)
{
    unsigned int changed;
    int redrawn;
    if (!oc_sidebar_marks_sync_due(&app->marks, &app->send.outbox)) return;
    changed = oc_sidebar_amiga_sync_running(&app->sidebar, app->window, &app->marks.activity,
        &app->send.outbox, &redrawn);
    if (oc_sidebar_marks_synced(&app->marks, changed, redrawn)) write_activity_marker(app);
}

/* Facts, a wanted check or a title watch need the clock. */
static void activity_arm(app_state *app)
{
    if (oc_sidebar_marks_wants_clock(&app->marks))
        oc_chat_timer_amiga_arm(&app->timer, OC_CHAT_TIMER_OUTBOX_POLL_TICKS);
}

/*
 * The Gateway's automatic title of a watched chat reached the roster
 * (counted by oc_sidebar_marks): the rows are rebuilt in place (same
 * order, same scroll position), and the title field follows unless the
 * user is editing it (Umbenennen).
 */
static void titles_changed(app_state *app)
{
    ULONG top;
    struct StringInfo *info;
    int editing;
    if (app->window == NULL || app->gadgets[OC_GID_TREE] == NULL) return;
    top = oc_sidebar_amiga_top(&app->sidebar);
    if (app->nav.view == APP_VIEW_ACTIVE) {
        rebuild_tree_rows(app);
        oc_sidebar_amiga_set_top(&app->sidebar, app->window, top);
    }
    info = app->gadgets[OC_GID_TITLE] != NULL
        ? (struct StringInfo *)app->gadgets[OC_GID_TITLE]->SpecialInfo : NULL;
    editing = info != NULL && info->Buffer != NULL &&
        strcmp((const char *)info->Buffer, app->title[app->title_index]) != 0;
    if (!editing) update_title(app);
}

/*
 * A fact went silent (a long tool call), or the link came back: the worker
 * reads the active roster's first page as idle work on its connection
 * (turn.activity_check_seq) and reports the rows; the Gateway's live run
 * state then confirms or ends the facts. No command is posted, so nothing
 * else changes: no status text, no busy state, Abbrechen, the title field,
 * the tree rows, and the focus stay as they are, and any command the user
 * starts interrupts the check (it runs again when the worker is idle).
 */
static void activity_check(app_state *app)
{
    unsigned long now;
    now = app_ticks() / 50UL;
    /* A watch whose last check passed unnamed is given up here. */
    if (oc_sidebar_marks_title_tick(&app->marks, now)) write_activity_marker(app);
    /* Activity facts and automatic titles share the quiet read. */
    if (!oc_sidebar_marks_check(&app->marks, now,
            oc_ce_life_link_up(&app->life) && !app->need_identity))
        return;
    oc_chat_amiga_check_activity(&app->turn);
    write_activity_marker(app);
}

/* STAGE_ACTIVITY roster result of the idle check. */
static void activity_check_done(app_state *app, int ok)
{
    /* Facts follow the rows; watched rows that now carry a saved name
     * change in place. A roster that could not be read changes nothing. */
    if (oc_sidebar_marks_check_done(&app->marks, ok, &app->sidebar.lists.active,
            app->turn.sessions, app->turn.session_count, app->turn.sessions_activity_seq,
            app_ticks() / 50UL))
        titles_changed(app);
    write_activity_marker(app);
    activity_arm(app);
}

/* STAGE_ACTIVITY: another client's run (or the connection closed). */
static void activity_event(app_state *app, const oc_worker_event *event)
{
    if (event->detail == OC_CHAT_AMIGA_ACTIVITY_ROSTER || event->detail == OC_CHAT_AMIGA_ACTIVITY_CHECK_FAILED) {
        activity_check_done(app, event->detail == OC_CHAT_AMIGA_ACTIVITY_ROSTER);
        return;
    }
    if (event->detail == 0UL)
        (void)oc_sidebar_marks_link_lost(&app->marks);
    else
        (void)oc_sidebar_marks_signal(&app->marks, app->turn.activity_key,
            app->turn.activity_run, (oc_chat_run_signal_kind)event->detail,
            app->turn.activity_seq, app_ticks() / 50UL);
    /* Proof hook: every report, also an ignored late one. */
    write_activity_marker(app);
    activity_arm(app);
}

/* Every foreign fact is unknown (connection gone, session ended). */
static void activity_link_lost(app_state *app)
{
    if (oc_sidebar_marks_link_lost(&app->marks)) write_activity_marker(app);
}

/* Proof hook: the whole conversation once its first message is loaded. */
static void write_paged_marker(app_state *app)
{
    if (oc_app_proof_amiga_paged(&app->proof, &app->contents,
            oc_transcript_amiga_text(&app->transcript)))
        app->contents.paged_written = 1;
}

/*
 * The newest page of the current session: on open or a session switch it
 * becomes the transcript; after a send it replaces only the tail it covers,
 * so older pages the user already loaded stay. Local entries are persisted
 * now and are dropped, unless the page could not be stored.
 */
static void show_history(app_state *app)
{
    if (oc_ct_set_tail(&app->contents, &app->turn.page, app->turn.page_text) ==
            OC_HISTORY_NO_MEMORY) {
        (void)append_transcript(app, "OpenClaw", oc_text(MSG_NO_MEMORY_HISTORY_DOT));
        return;
    }
    oc_ct_settle_local(&app->contents);
    show_transcript_as(app, VIEW_FOLLOW, "history");
    write_paged_marker(app);
    unread_page_shown(app);
}

/* An older page goes above the loaded history without moving the view. */
static void show_older(app_state *app)
{
    (void)oc_ct_prepend(&app->contents, &app->turn.page, app->turn.page_text);
    show_transcript_as(app, VIEW_ANCHOR, "older");
    write_paged_marker(app);
}

/* Proof hook: the transcript after every live tail merge. */
static void write_live_marker(app_state *app)
{
    oc_app_proof_amiga_live(&app->proof, app->live_merges, &app->contents, &app->turn,
        oc_transcript_amiga_text(&app->transcript));
}

/*
 * The live job's newest page, while that worker waits for this progress
 * acknowledgement: merged by seq like the refresh after a send, so messages
 * of other clients appear once, in order, below the loaded history. Only a
 * page that changed what is shown re-renders and returns to the bottom.
 */
static void show_tail(app_state *app)
{
    oc_history_result result;
    size_t count;
    size_t bytes;
    count = app->contents.history.count;
    bytes = oc_history_text_bytes(&app->contents.history);
    /* A page that did not connect resets the paging state at once. */
    result = oc_ct_set_tail(&app->contents, &app->turn.page, app->turn.page_text);
    if (result == OC_HISTORY_NO_MEMORY) {
        set_status(app, oc_text(MSG_NO_MEMORY_NEW));
        return;
    }
    app->turn.page_merged = 1;
    app->live_merges++;
    /* Merged into what is shown (also when nothing visible changed). */
    unread_page_shown(app);
    if (oc_ct_tail_unchanged(&app->contents, result, count, bytes)) {
        write_live_marker(app);
        return;
    }
    oc_ct_settle_local(&app->contents);
    show_transcript_as(app, VIEW_FOLLOW, "tail");
    write_live_marker(app);
}

static void write_result_marker(app_state *app, const oc_worker_event *event)
{
    oc_app_proof_amiga_result(&app->proof, event->outcome == OC_WORKER_OUTCOME_COMPLETED,
        &app->turn);
}

static void write_link_marker(app_state *app, const char *what, unsigned long value)
{
    oc_app_proof_amiga_link(&app->proof, what, value, &app->turn);
}

/* --- 0.9.3 send outbox --------------------------------------------------- */

static unsigned long outbox_now(void)
{
    return app_ticks() / 50UL;
}

static int is_open_chat(app_state *app, const char *session_key)
{
    return session_key != NULL && session_key[0] != '\0' &&
        oc_session_keys_equal(session_key, app->turn.config.session_key);
}

/* oc_text(MSG_READY), or the open chat's send state while it has one. */
static void set_ready_status(app_state *app)
{
    char text[160];
    if (oc_chat_send_status(&app->send, app->turn.config.session_key, text, sizeof(text)))
        set_status(app, text);
    else if (app->restore_notice)
        set_status(app, oc_text(MSG_RESTORE_FALLBACK));
    else set_status(app, oc_text(MSG_READY));
}

/* Lost connections since the last check: acknowledged runs may have lost
 * events, so they become uncertain (never resent). */
static void note_link_drops(app_state *app)
{
    (void)oc_chat_send_link_drops(&app->send, app->turn.link_drops, outbox_now());
}

static void write_reply_marker(app_state *app, int ok, const char *text)
{
    oc_app_proof_amiga_reply(&app->proof, ok, text);
}

static void maybe_auto_quit(app_state *app)
{
    if (app->options.auto_quit && oc_ce_life_settled(&app->life) &&
        oc_chat_outbox_used(&app->send.outbox) == 0U)
        app->want_quit = 1;
}

/* A plan's transcript entry (oc_ce_entry); error: the worker's UTF-8
 * error for it, hint: the release hint follows a refusal. */
static void append_entry(app_state *app, oc_ce_entry entry, const char *error, int hint)
{
    char text[OC_CHAT_AMIGA_ERROR_CAPACITY + 64];
    char note[128];
    switch (entry) {
    case OC_CE_ENTRY_NONE:
        break;
    case OC_CE_ENTRY_REPLY:
        append_transcript_utf8(app, oc_text(MSG_SPEAKER_ASSISTANT), app->turn.response);
        break;
    case OC_CE_ENTRY_EMPTY_REPLY:
        append_transcript_utf8(app, oc_text(MSG_SPEAKER_ASSISTANT), oc_text(MSG_EMPTY_REPLY));
        break;
    case OC_CE_ENTRY_CANCELLED:
        append_transcript(app, "OpenClaw", oc_text(MSG_CANCELLED_DOT));
        break;
    case OC_CE_ENTRY_ERROR:
        append_transcript_utf8(app, "OpenClaw", error);
        break;
    case OC_CE_ENTRY_GATEWAY_ERROR:
        append_transcript(app, "OpenClaw", oc_text(MSG_ERR_GATEWAY));
        break;
    case OC_CE_ENTRY_SEND_FAILED:
        append_transcript(app, "OpenClaw", oc_text(MSG_SEND_FAILED));
        break;
    case OC_CE_ENTRY_REJECTED:
        if (error[0] != '\0') copy_text(text, sizeof(text), error);
        else (void)oc_text_utf8(text, sizeof(text), MSG_GATEWAY_REJECTED);
        if (hint) {
            strncat(text, " ", sizeof(text) - strlen(text) - 1U);
            strncat(text, oc_text_utf8(note, sizeof(note), MSG_QUEUE_RELEASE_HINT),
                sizeof(text) - strlen(text) - 1U);
        }
        append_transcript_utf8(app, "OpenClaw", text);
        break;
    }
}

/*
 * A tracked run's event (worker STAGE_RUN), whichever chat is open and
 * whatever command runs (oc_ce_plan_run). Only the open chat's own run
 * draws its reply; a reply of another chat is announced and shown when
 * that chat opens.
 */
static void run_event_observer(app_state *app, const oc_worker_event *event)
{
    oc_ce_run_input input;
    oc_ce_run_plan plan;
    oc_chat_outbox_effect effect;
    unsigned int slot;
    input.kind = (oc_chat_run_event_kind)event->detail;
    slot = OC_CHAT_OUTBOX_CAPACITY;
    effect = oc_chat_outbox_run_event(&app->send.outbox, app->turn.run_event_key, app->turn.run_event_id,
        input.kind, outbox_now(), &slot);
    write_link_marker(app, "RUN", event->detail);
    input.ignored = effect == OC_CHAT_OUTBOX_IGNORED;
    input.visible = is_open_chat(app, app->turn.run_event_key);
    input.command_active = oc_ce_life_command_active(&app->life);
    input.live_is_run = oc_session_keys_equal(app->turn.live_session_key, app->turn.run_event_key);
    input.has_response = app->turn.response[0] != '\0';
    input.has_error = app->turn.run_event_error[0] != '\0';
    input.run_id_fits = slot < OC_CHAT_OUTBOX_CAPACITY && app->turn.run_id[0] != '\0' &&
        strlen(app->turn.run_id) < OC_CHAT_OUTBOX_RUN_CAPACITY;
    oc_ce_plan_run(&input, &plan);
    if (plan.own_end)
        oc_sidebar_marks_own_end(&app->marks, app->turn.run_event_key,
            app->turn.run_event_id, app->turn.activity_seq);
    if (plan.done) return;
    if (plan.title_sent) {
        if (oc_sidebar_marks_title_sent(&app->marks, &app->sidebar.lists.active,
                app->turn.run_event_key, app_ticks() / 50UL)) {
            write_activity_marker(app);
            activity_arm(app);
        }
    } else if (plan.title_end) {
        oc_sidebar_marks_title_run_end(&app->marks, app->turn.run_event_key, app_ticks() / 50UL);
    }
    if (plan.progress) {
        if (plan.adopt_run_id)
            copy_text(app->send.outbox.entries[slot].run_id, OC_CHAT_OUTBOX_RUN_CAPACITY, app->turn.run_id);
        if (plan.status == OC_CE_STATUS_READY) set_ready_status(app);
        refresh_controls(app);
        return;
    }
    if (plan.clear_live) clear_live_response(app);
    append_entry(app, plan.entry, app->turn.run_event_error, 0);
    if (plan.refresh_after_send) oc_ce_life_refresh_wanted(&app->life);
    if (plan.status == OC_CE_STATUS_READY) set_ready_status(app);
    else if (plan.status == OC_CE_STATUS_TEXT) set_status(app, oc_text(plan.status_id));
    if (plan.show_transcript) show_transcript(app);
    write_reply_marker(app, plan.reply_ok, plan.reply_ok ? app->turn.response : app->turn.run_event_error);
    refresh_controls(app);
    maybe_auto_quit(app);
}

/* The SEND command ended (at the ACK, a refusal, or uncertainly). */
static void send_done(app_state *app, const oc_worker_event *event)
{
    oc_ce_send_input input;
    oc_ce_send_plan plan;
    oc_chat_outbox_state state;
    char key[OC_CHAT_SESSION_CAPACITY];
    unsigned int slot;
    if (!oc_chat_send_take(&app->send, &slot)) return;
    /* The session ended under the command: the worker's result stands, but
     * a written message stays unknown. */
    input.result = oc_ce_send_result(event->kind, event->outcome,
        (oc_chat_send_result)app->turn.send_result);
    copy_text(key, sizeof(key), app->send.outbox.entries[slot].session_key);
    input.visible = is_open_chat(app, key);
    note_link_drops(app);
    /* An unwritten message also starts the retry pause. */
    state = oc_chat_send_finished(&app->send, slot, input.result, app->turn.run_id, outbox_now());
    input.held = state == OC_CHAT_OUTBOX_HELD;
    input.has_error = app->turn.error[0] != '\0';
    oc_ce_plan_send(&input, &plan);
    /* An unnamed chat gets the Gateway's automatic title now. */
    if (plan.title_sent &&
            oc_sidebar_marks_title_sent(&app->marks, &app->sidebar.lists.active, key,
                app_ticks() / 50UL))
        write_activity_marker(app);
    if (plan.arm_poll) oc_chat_timer_amiga_arm(&app->timer, OC_CHAT_TIMER_OUTBOX_POLL_TICKS);
    if (plan.clear_live) clear_live_response(app);
    append_entry(app, plan.entry, app->turn.error, plan.hint);
    if (plan.marker == OC_CE_SEND_MARKER_ERROR) write_reply_marker(app, 0, app->turn.error);
    else if (plan.marker == OC_CE_SEND_MARKER_CANCELLED)
        write_reply_marker(app, 0, oc_text(MSG_CANCELLED));
    if (plan.show_transcript) show_transcript(app);
}

/* The ABORT command ended. */
static void abort_done(app_state *app, const oc_worker_event *event)
{
    oc_chat_send_abort_finished(&app->send, event->outcome == OC_WORKER_OUTCOME_COMPLETED);
    if (event->outcome == OC_WORKER_OUTCOME_COMPLETED) {
        set_ready_status(app);
        return;
    }
    set_status_error(app, MSG_ABORT_NOT_SENT, app->turn.error);
}

/* A link change of the session (oc_ce_plan_link). */
static void link_changed(app_state *app, const oc_worker_event *event)
{
    oc_ce_link_plan link;
    oc_ce_life_link(&app->life, event->detail, &link);
    write_link_marker(app, "LINK", event->detail);
    note_link_drops(app);
    if (link.check_soon) {
        /* Back after a loss: runs of other clients that are still
         * active show again once the Gateway confirms them. */
        oc_sidebar_marks_check_soon(&app->marks);
        activity_arm(app);
    }
    if (link.link_lost) {
        (void)oc_chat_outbox_link_lost(&app->send.outbox, outbox_now());
        activity_link_lost(app);
    } else if (link.retry_held) {
        /* Never written: safe to try again now that the link is up. */
        (void)oc_chat_send_retry_held(&app->send, NULL);
    }
    refresh_controls(app);
    if (link.clear_live) clear_live_response(app);
    if (link.status == OC_CE_LINK_STATUS_READY) set_ready_status(app);
    else if (link.status == OC_CE_LINK_STATUS_RETRYING)
        set_status(app, oc_text(MSG_READY_RETRYING));
    else if (link.status == OC_CE_LINK_STATUS_ERROR)
        set_status_error(app, MSG_READY_LINK, app->turn.error);
}

/*
 * Idle events of the session (oc_ce_plan_idle): live output of other
 * clients' runs, tail pages, link changes and the pairing note. While a
 * command is posted it owns the transcript end (a tail page the window
 * does not take stays due in the worker).
 */
static void idle_observer(app_state *app, const oc_worker_event *event)
{
    switch (oc_ce_life_plan_idle(&app->life, event->kind, event->stage,
            is_open_chat(app, app->turn.live_session_key))) {
    case OC_CE_IDLE_ACTION_LIVE:
        show_live_response(app);
        set_status(app, oc_text(MSG_RECEIVING));
        break;
    case OC_CE_IDLE_ACTION_TAIL:
        show_tail(app);
        set_ready_status(app);
        break;
    case OC_CE_IDLE_ACTION_LINK:
        link_changed(app, event);
        break;
    case OC_CE_IDLE_ACTION_PAIRING:
        set_status(app, oc_text(MSG_WAIT_PAIRING));
        break;
    case OC_CE_IDLE_ACTION_NONE:
        break;
    }
}

/* The Einstellungen reachability test reports into the open window. */
static void test_observer(app_state *app, const oc_worker_event *event)
{
    int timed_out;
    if (event->kind != OC_WORKER_EVENT_TERMINAL) return;
    /* The limit ends with the test, whoever ended it. */
    timed_out = oc_chat_test_limit_end(&app->test_limit);
    if (app->prefs.window != NULL) {
        char text[OC_PREFS_STATUS_CAPACITY];
        char detail[OC_CHAT_AMIGA_ERROR_CAPACITY];
        oc_ce_test_detail which;
        unsigned long id;
        id = oc_ce_test_text(event->outcome, timed_out, &which);
        if (which == OC_CE_TEST_DETAIL_NONE)
            copy_text(text, sizeof(text), oc_text(id));
        else
            (void)oc_text_format(text, sizeof(text), id, native_error(which ==
                OC_CE_TEST_DETAIL_RESPONSE ? app->turn.response : app->turn.error, detail,
                sizeof(detail)), NULL);
        oc_prefs_status(&app->prefs, text);
    }
    release_page(app);
    set_busy(app, 0);
    set_ready_status(app);
}

/* Started, progress, and the result of one command, as for a one-shot job. */
/* Proof hook: one line per sidebar action and result (SIDEBARLOG=). */
static void sidebar_log_text(app_state *app, const char *what, const char *detail)
{
    oc_app_proof_amiga_sidebar(&app->proof, what, detail, app->nav.view == APP_VIEW_ARCHIVE,
        app->sidebar.lists.active.count,
        app->sidebar.lists.archive != NULL ? app->sidebar.lists.archive->count : 0U);
}

static void sidebar_log(app_state *app, const char *what, unsigned long value)
{
    char number[16];
    format_ulong(number, value);
    sidebar_log_text(app, what, number);
}

/*
 * Result of an ARCHIVE job (before its reloaded list is merged;
 * oc_sa_plan_patch_result). Only a Gateway confirmation removes the row;
 * a refusal, failure, or cancel leaves every list as it was and marks the
 * source list for a reload, since a request that may have reached the
 * Gateway has an unknown result.
 */
static void archive_done(app_state *app, const oc_worker_event *event)
{
    oc_sa_patch_result result;
    char text[160];
    char error[OC_CHAT_AMIGA_ERROR_CAPACITY];
    /* The lists, a deferred switch to the main chat when the open chat
     * left, and a reload of a shown list whose result is unknown. */
    oc_sa_nav_patch_done(&app->nav, &app->sidebar.lists, event->outcome,
        app->turn.sessions_loaded, app->turn.config.session_key, &result);
    switch (result.status) {
    case OC_SA_RESULT_LIST_MISSING:
        (void)oc_text_format(text, sizeof(text), MSG_LIST_MISSING, oc_text(result.status_text),
            native_error(app->turn.sessions_error, error, sizeof(error)));
        break;
    case OC_SA_RESULT_ERROR:
        (void)oc_text_format(text, sizeof(text), result.status_text,
            native_error(app->turn.error, error, sizeof(error)), NULL);
        break;
    case OC_SA_RESULT_TEXT:
        copy_text(text, sizeof(text), oc_text(result.status_text));
        break;
    }
    set_status(app, text);
    sidebar_log_text(app, result.log, oc_sa_nav_patch_target(&app->nav)->key);
}

/* A failed command's error in the transcript. */
static void append_error(app_state *app)
{
    if (app->turn.error[0] != '\0') append_transcript_utf8(app, "OpenClaw", app->turn.error);
    else append_transcript(app, "OpenClaw", oc_text(MSG_ERROR_UNKNOWN));
}

/* The status line a job plan asks for (delay: the reconnect delay). */
static void job_status(app_state *app, const oc_ce_job_plan *plan, unsigned long delay)
{
    switch (plan->status) {
    case OC_CE_STATUS_NONE:
        break;
    case OC_CE_STATUS_TEXT:
        set_status(app, oc_text(plan->status_id));
        break;
    case OC_CE_STATUS_READY:
        set_ready_status(app);
        break;
    case OC_CE_STATUS_ERROR:
        set_status_error(app, plan->status_id, app->turn.error);
        break;
    case OC_CE_STATUS_SESSIONS_ERROR:
        set_status_error(app, plan->status_id, app->turn.sessions_error);
        break;
    case OC_CE_STATUS_CANCELLED:
        {
            char text[OC_CHAT_AMIGA_ERROR_CAPACITY + 96];
            (void)oc_text_format(text, sizeof(text), plan->status_id, oc_text(MSG_CANCELLED_LOWER),
                NULL);
            set_status(app, text);
        }
        break;
    case OC_CE_STATUS_SECONDS:
        {
            char text[160];
            char seconds[12];
            (void)oc_text_format(text, sizeof(text), plan->status_id,
                oc_text_number(seconds, delay / 50UL), NULL);
            set_status(app, text);
        }
        break;
    case OC_CE_STATUS_LIST:
        set_status(app, oc_text(oc_ce_list_status(app->turn.sessions_view != 0,
            app->turn.sessions_view ? app->sidebar.lists.archive != NULL &&
                app->sidebar.lists.archive->count != 0U
            : app->sidebar.lists.active.count != 0U)));
        break;
    }
}

/* What the worker reported about the command that ended, as the plan's
 * input (oc_ce_plan_job). */
static void plan_job_end(app_state *app, const oc_worker_event *event, oc_ce_job_plan *plan)
{
    oc_ce_job_input input;
    input.job = (int)app->turn.job;
    input.outcome = event->outcome;
    input.check_restored_chat = app->turn.check_restored_chat != 0;
    input.restored_chat_missing = app->turn.restored_chat_missing != 0;
    input.created_key = app->turn.created_key[0] != '\0';
    input.sessions_loaded = app->turn.sessions_loaded != 0;
    input.sessions_view = app->turn.sessions_view != 0;
    input.sessions_archived = app->turn.sessions_archived != 0;
    input.sessions_more = oc_sa_nav_loading_more(&app->nav);
    input.refreshing_after_send = oc_ce_life_refreshing(&app->life);
    input.history_pages = app->contents.history.pages;
    input.connect_failed = app->turn.connect_failed != 0;
    input.auto_reconnect = oc_chat_retry_attempt(&app->retry);
    oc_ce_plan_job(&input, plan);
}

/* 0.9.3: a SEND ends at the ACK (its reply arrives as run events); an
 * ABORT ends with its delivery. */
static void send_or_abort_ended(app_state *app, const oc_worker_event *event,
    const oc_ce_job_plan *plan)
{
    if (plan->action == OC_CE_ACTION_SEND_DONE) send_done(app, event);
    else abort_done(app, event);
    oc_chat_retry_attempt_done(&app->retry);
    release_page(app);
    set_busy(app, oc_ce_life_refresh_due(&app->life));
    if (plan->action == OC_CE_ACTION_SEND_DONE) set_ready_status(app);
    maybe_auto_quit(app);
}

/* The restored chat is gone: the main chat opens instead (after this
 * command), with a notice. */
static void restore_fell_back(app_state *app, const oc_ce_job_plan *plan)
{
    app->restore_notice = 1;
    oc_sa_nav_open_main_later(&app->nav, &app->sidebar.lists.active);
    job_status(app, plan, 0UL);
    release_page(app);
    set_busy(app, 0);
}

/* The sidebar's part of the plan: a created chat becomes current before
 * the tree is rebuilt, an archive result, a refreshed roster joining the
 * list the worker read, the end of "Weitere laden", and the reconnect
 * state after a connection. */
static void job_lists(app_state *app, const oc_worker_event *event, const oc_ce_job_plan *plan)
{
    if (plan->adopt_created) {
        copy_text(app->turn.config.session_key, sizeof(app->turn.config.session_key),
            app->turn.created_key);
        app->turn.check_restored_chat = 0;
        app->restore_notice = 0;
        if (plan->adopt_rebuild) rebuild_tree(app);
    }
    if (plan->archive_result) archive_done(app, event);
    if (plan->merge) {
        merge_sessions(app, app->turn.sessions_view ? APP_VIEW_ARCHIVE : APP_VIEW_ACTIVE,
            app->turn.sessions, app->turn.session_count, plan->merge_later);
        rebuild_tree(app);
        sidebar_log(app, app->turn.sessions_view ? "LIST archive" : "LIST active",
            app->turn.session_count);
    } else if (plan->rebuild_only) {
        rebuild_tree(app);
    }
    if (plan->more_done) {
        oc_sa_nav_more_done(&app->nav);
        if (plan->more_reselect) oc_sidebar_amiga_reselect(&app->sidebar, app->window);
    }
    if (plan->reconnect_reset) oc_chat_retry_reset(&app->retry);
}

/* The plan's action on the transcript (and the few on the sidebar rows
 * and the title). Returns the reconnect delay for the status text. */
static unsigned long job_action(app_state *app, const oc_ce_job_plan *plan)
{
    unsigned long delay;
    delay = 0UL;
    switch (plan->action) {
    case OC_CE_ACTION_SHOW_OLDER:
        /* Paging never adds output at the bottom, so the view stays. */
        oc_ct_older_end(&app->contents, 1);
        show_older(app);
        break;
    case OC_CE_ACTION_OLDER_FAILED:
        oc_ct_older_end(&app->contents, 0);
        show_transcript_as(app, VIEW_ANCHOR, "older-failed");
        break;
    case OC_CE_ACTION_SHOW_HISTORY:
        show_history(app);
        break;
    case OC_CE_ACTION_NEW_CHAT:
        /* Like macOS, the new thread opens empty and ready for input. */
        oc_sidebar_marks_open_settled(&app->marks);
        oc_ct_reset_history(&app->contents);
        oc_ct_local_set(&app->contents, oc_text(MSG_NEW_CHAT));
        (void)oc_ct_local_append(&app->contents, "\n\n", 2U);
        show_transcript(app);
        break;
    case OC_CE_ACTION_RENAMED:
        if (plan->rename_local) {
            (void)oc_sidebar_rename_local(&app->sidebar.lists.active,
                app->turn.config.session_key, app->turn.rename_label);
            rebuild_tree(app);
        }
        break;
    case OC_CE_ACTION_ARCHIVE_UNAVAILABLE:
        oc_sidebar_archive_unavailable(&app->sidebar.lists);
        rebuild_tree(app);
        break;
    case OC_CE_ACTION_TITLE_BACK:
        update_title(app);
        break;
    case OC_CE_ACTION_CANCELLED:
        clear_live_response(app);
        append_transcript(app, "OpenClaw", oc_text(MSG_CANCELLED_DOT));
        break;
    case OC_CE_ACTION_RECONNECT:
        /* Nothing loaded yet: keep trying by itself. */
        if (plan->append_error) append_error(app);
        delay = oc_chat_retry_failed(&app->retry, app_ticks());
        oc_chat_timer_amiga_arm(&app->timer, OC_CHAT_TIMER_POLL_TICKS);
        break;
    case OC_CE_ACTION_FAILED:
        clear_live_response(app);
        append_error(app);
        break;
    default:
        break;
    }
    return delay;
}

/* Last: the status line, the refresh after a send, the proof markers, and
 * the controls; an AUTOQUIT run may end now. */
static void job_finish(app_state *app, const oc_worker_event *event, const oc_ce_job_plan *plan,
    unsigned long delay)
{
    job_status(app, plan, delay);
    oc_ce_life_job_finished(&app->life, plan);
    oc_chat_retry_attempt_done(&app->retry);
    if (plan->result_marker) write_result_marker(app, event);
    if (plan->refresh_done && plan->refresh_marker)
        oc_app_proof_amiga_text_marker(app->options.paths.refresh, "CHAT_REFRESHED",
            app->turn.page_text);
    release_page(app);
    set_busy(app, oc_ce_life_refresh_due(&app->life));
    maybe_auto_quit(app);
}

/*
 * The posted command ended (oc_ce_plan_job): the plan says which list
 * joins, what the transcript shows and which status text follows; the
 * steps above carry it out on the window's state in the plan's order.
 */
static void job_ended(app_state *app, const oc_worker_event *event)
{
    oc_ce_job_plan plan;
    plan_job_end(app, event, &plan);
    app->terminal_seen = 1;
    if (plan.action == OC_CE_ACTION_SEND_DONE || plan.action == OC_CE_ACTION_ABORT_DONE) {
        send_or_abort_ended(app, event, &plan);
        return;
    }
    if (plan.restore_checked) app->turn.check_restored_chat = 0;
    if (plan.action == OC_CE_ACTION_RESTORE_FALLBACK) {
        restore_fell_back(app, &plan);
        return;
    }
    job_lists(app, event, &plan);
    job_finish(app, event, &plan, job_action(app, &plan));
}

/* Progress of the posted command, and its end. */
static void job_observer(app_state *app, const oc_worker_event *event)
{
    unsigned long status;
    int live;
    if (event->kind == OC_WORKER_EVENT_TERMINAL) {
        job_ended(app, event);
        return;
    }
    status = oc_ce_command_progress(event->kind, event->stage, (int)app->turn.job, &live);
    if (live) {
        if (is_open_chat(app, app->turn.live_session_key)) {
            show_live_response(app);
            set_status(app, oc_text(MSG_RECEIVING));
        }
    } else if (status != 0UL) {
        set_status(app, oc_text(status));
    }
}

/* The session ended (identity, credentials, closing, or cancelled). */
static void session_ended(app_state *app, const oc_worker_event *event)
{
    oc_ce_session_end end;
    end = oc_ce_life_session_end(&app->life, event->outcome);
    activity_link_lost(app);
    /* The worker and its run table are gone: no acknowledged run can
     * be followed any more, and none is resent. */
    (void)oc_chat_outbox_link_lost(&app->send.outbox, outbox_now());
    if (end == OC_CE_SESSION_END_COMMAND) {
        /* The session ended before the command finished: that is the
         * command's result (no command is posted any more). */
        app->turn.done_seq = app->turn.command_seq;
        job_observer(app, event);
        return;
    }
    clear_live_response(app);
    /* A failed idle session is not restarted until the next user action. */
    if (end == OC_CE_SESSION_END_FAILED)
        set_status_error(app, MSG_READY_LINK_ENDED, app->turn.error);
}

/* STAGE_DONE: the posted command's result, as the terminal event the job
 * handling expects. */
static void command_done(app_state *app, const oc_worker_event *event)
{
    oc_worker_event terminal;
    oc_worker_event_terminal(&terminal, (oc_worker_outcome)event->detail, app->turn.command_code);
    oc_ce_life_command_done(&app->life);
    write_link_marker(app, "DONE", event->detail);
    job_observer(app, &terminal);
    note_link_drops(app);
}

/*
 * Every worker event reaches exactly one handler (oc_ce_route_event): the
 * Einstellungen test without a session; otherwise the session's start,
 * run events, unread replies and foreign activity of any chat, its end,
 * the posted command's progress and result, and idle events.
 */
static void worker_observer(void *user, const oc_worker_event *event, oc_worker_result result)
{
    app_state *app;
    if (result == OC_WORKER_INVALID_ARGUMENT) return;
    app = (app_state *)user;
    switch (oc_ce_life_route(&app->life, event->kind, event->stage, app->turn.progress_seq,
            app->turn.command_seq, (int)app->turn.job)) {
    case OC_CE_IGNORE:
        return;
    case OC_CE_TEST:
        test_observer(app, event);
        return;
    case OC_CE_SESSION_STARTED:
        if (oc_ce_life_command_active(&app->life)) set_status(app, oc_text(MSG_CONNECTING));
        break;
    case OC_CE_RUN:
        run_event_observer(app, event);
        break;
    case OC_CE_UNREAD:
        unread_event(app, event);
        break;
    case OC_CE_ACTIVITY:
        activity_event(app, event);
        break;
    case OC_CE_SESSION_END:
        session_ended(app, event);
        break;
    case OC_CE_COMMAND_DONE:
        command_done(app, event);
        break;
    case OC_CE_COMMAND:
        job_observer(app, event);
        break;
    case OC_CE_IDLE:
        idle_observer(app, event);
        break;
    }
    /* Any event may have changed an own run (outbox) or a foreign
     * fact; unchanged ones return at once. */
    activity_sync(app);
}

/*
 * Ends the session (closing the connection) and waits for its worker, e.g.
 * before new connection settings apply or the Einstellungen test needs the
 * network. The window keeps dispatching meanwhile, so a page or result the
 * worker is handing over is still taken.
 */
static void stop_session(app_state *app)
{
    oc_chat_amiga_stop(&app->worker, app->worker_port);
    oc_ce_life_stopped(&app->life);
}

/* Fresh input-event entropy for the next job, when the collector is ready. */
static void fill_entropy(app_state *app)
{
    app->turn.has_entropy = app->entropy_open &&
        oc_entropy_random_fill(&app->entropy.collector, app->turn.entropy,
            sizeof(app->turn.entropy)) == OC_ENTROPY_OK;
}

/*
 * Starts the persistent worker. idle_connect: connect without a command,
 * so the idle live view resumes (after the Einstellungen test or new
 * settings). Otherwise the command already posted is its first work.
 */
static int start_session(app_state *app, int idle_connect)
{
    if (oc_ce_life_session_running(&app->life)) return 1;
    if (!oc_amiga_worker_finished(&app->worker)) return 0;
    release_page(app);
    app->turn.session_mode = 1;
    app->turn.idle_connect = idle_connect;
    app->turn.live_updates = app->settings.live_updates;
    app->turn.known_newest_seq = oc_ct_known_newest(&app->contents);
    fill_entropy(app);
    oc_ce_life_session_starting(&app->life);
    if (!oc_chat_amiga_start(&app->worker, &app->turn)) return 0;
    oc_ce_life_session_started(&app->life);
    return 1;
}

/*
 * Keeps the open session current while nothing else runs: with live
 * updates on, an idle window always has its session worker listening.
 */
static void maybe_start_idle_session(app_state *app)
{
    oc_ce_idle_start_input input;
    input.need_identity = app->need_identity;
    input.gateway_missing = gateway_missing(app);
    input.want_quit = app->want_quit;
    input.retry_pending = oc_chat_retry_pending(&app->retry);
    input.live_updates = app->settings.live_updates;
    if (!oc_ce_life_idle_start(&app->life, &input) || !oc_amiga_worker_finished(&app->worker))
        return;
    app->turn.job = OC_CHAT_AMIGA_JOB_HISTORY;
    app->turn.message[0] = '\0';
    app->turn.done_seq = app->turn.command_seq;
    (void)start_session(app, 1);
}

/*
 * Posts one command to the session (starting it first when needed). The
 * inputs are written while no command is active; the worker copies them
 * when it sees the new command_seq.
 */
static int start_job(app_state *app, oc_chat_amiga_job job)
{
    switch (oc_ce_life_can_post(&app->life, app->need_identity)) {
    case OC_CE_NO:
        return 0;
    case OC_CE_ASK_WORKER:
        if (!oc_amiga_worker_finished(&app->worker)) return 0;
        break;
    default:
        break;
    }
    if (gateway_missing(app)) {
        set_status(app, APP_NO_GATEWAY_STATUS);
        return 0;
    }
    /* Streamed text gives way when the transcript is replaced; other
     * commands (another chat's SEND, an abort, a roster page) keep it. */
    if (app->contents.live_visible && (job == OC_CHAT_AMIGA_JOB_NAVIGATE || job == OC_CHAT_AMIGA_JOB_CREATE ||
            job == OC_CHAT_AMIGA_JOB_HISTORY))
        clear_live_response(app);
    oc_ce_life_user_action(&app->life);
    app->turn.job = job;
    /* Only a SESSIONS job reads a later page or the archive. */
    oc_sa_nav_job(&app->nav, job == OC_CHAT_AMIGA_JOB_SESSIONS, &app->turn.sessions_offset,
        &app->turn.sessions_archived);
    if (job != OC_CHAT_AMIGA_JOB_CREATE) app->turn.create_parent[0] = '\0';
    fill_entropy(app);
    if (job != OC_CHAT_AMIGA_JOB_SEND) app->turn.message[0] = '\0';
    app->turn.known_newest_seq = oc_ct_known_newest(&app->contents);
    app->turn.live_updates = app->settings.live_updates;
    app->terminal_seen = 0;
    if (!oc_ce_life_session_running(&app->life)) {
        /* No worker yet: the command is pending when it starts. */
        oc_chat_amiga_post_pending(&app->turn);
        if (!start_session(app, 0)) {
            oc_chat_amiga_post_undo(&app->turn);
            append_transcript(app, "OpenClaw", oc_text(MSG_WORKER_FAILED_DOT));
            return 0;
        }
    } else {
        oc_chat_amiga_post(&app->turn);
    }
    oc_ce_life_posted(&app->life);
    /* A new thread replaces the shown chat: a reply arriving there
     * meanwhile is no longer shown and must stay marked. */
    if (job == OC_CHAT_AMIGA_JOB_CREATE) oc_sidebar_marks_open_hidden(&app->marks);
    set_busy(app, 1);
    /* A background chat's send or an abort does not hide the open chat's
     * own state. */
    if (job == OC_CHAT_AMIGA_JOB_SEND && !is_open_chat(app, app->turn.send_session_key))
        set_ready_status(app);
    else if (job != OC_CHAT_AMIGA_JOB_ABORT)
        set_status(app, oc_text(MSG_STARTING));
    return 1;
}

/*
 * The Einstellungen reachability test: unlike start_job it runs without an
 * identity, because it only proves that an OpenClaw Gateway answers at the
 * edited address.
 */
static int start_test(app_state *app)
{
    /* The test opens its own socket; the session's connection ends first
     * (socket library bases belong to one task) and resumes afterwards. */
    stop_session(app);
    if (!oc_amiga_worker_finished(&app->worker)) return 0;
    release_page(app);
    oc_ce_life_user_action(&app->life);
    app->turn.session_mode = 0;
    app->turn.job = OC_CHAT_AMIGA_JOB_TEST;
    app->turn.message[0] = '\0';
    fill_entropy(app);
    app->terminal_seen = 0;
    if (!oc_chat_amiga_start(&app->worker, &app->turn)) return 0;
    oc_ce_life_test_started(&app->life);
    set_busy(app, 1);
    set_status(app, oc_text(MSG_TESTING));
    oc_chat_test_limit_start(&app->test_limit, app_ticks());
    oc_chat_timer_amiga_arm(&app->timer, OC_CHAT_TIMER_POLL_TICKS);
    return 1;
}

/*
 * Benutzen/Speichern, step 2: the edited copy becomes the model and the
 * connection the worker uses. The open conversation stays unless the
 * start session was edited or the Gateway changed (sessions belong to one
 * Gateway). New colours or styles drop the old pens; the next paint is
 * full.
 */
static void adopt_prefs(app_state *app, const oc_app_prefs_edit *edit)
{
    char old_session[sizeof(app->turn.config.session_key)];
    char old_gateway[sizeof(app->turn.config.gateway_id)];
    copy_text(old_session, sizeof(old_session), app->turn.config.session_key);
    copy_text(old_gateway, sizeof(old_gateway), app->turn.config.gateway_id);
    app->settings = app->prefs.edited;
    app->settings_found = 1;
    oc_app_connection_from_settings(&app->turn.config, &app->settings,
        app->base_credential_path, app->base_token_path);
    if (oc_app_prefs_keep_session(edit, old_gateway, app->turn.config.gateway_id)) {
        copy_text(app->turn.config.session_key, sizeof(app->turn.config.session_key),
            old_session);
    } else {
        app->turn.check_restored_chat = 0;
        app->restore_notice = 0;
    }
    configure_transcript(app);
}

/* Step 4: a token handed to the node starts it; a changed name reaches a
 * running 0.9.13+ node, which re-reads only that name (already in
 * OpenClawNode.prefs) and logs in again once idle. */
static void follow_node(app_state *app, oc_app_prefs_outcome *outcome)
{
    outcome->node_started = outcome->node_token && start_node(app);
    outcome->name_followed = outcome->name_changed && !outcome->node_started &&
        oc_node_notify_name();
}

/* Step 5: both status lines, the pairing summary, and the transcript in
 * its new colours. */
static void report_prefs(app_state *app, const oc_app_prefs_outcome *outcome)
{
    char status[OC_PREFS_STATUS_CAPACITY];
    char pair[80];
    oc_app_prefs_report(status, sizeof(status), outcome);
    oc_prefs_status(&app->prefs, status);
    pair_state_text(app, pair, sizeof(pair));
    oc_prefs_set_pair_state(&app->prefs, pair);
    set_status(app, status);
    if (app->window != NULL && oc_transcript_amiga_text(&app->transcript) != NULL) {
        apply_view(app);
        oc_transcript_amiga_refresh(&app->transcript);
    }
}

/* Step 6: another Gateway has other sessions (forget every loaded list,
 * marker, fact and title watch); another session or Gateway loads its
 * conversation. */
static void follow_connection(app_state *app, const oc_app_prefs_follow *follow)
{
    if (follow->gateway_changed) {
        oc_sa_nav_lists_forgotten(&app->nav, oc_sidebar_forget(&app->sidebar.lists));
        oc_sidebar_marks_reset(&app->marks);
        write_unread_marker(app);
    }
    if (!follow->reload) return;
    oc_sidebar_marks_open_hidden(&app->marks);
    rebuild_tree(app);
    oc_ct_reset_history(&app->contents);
    oc_ct_local_set(&app->contents, oc_text(MSG_LOADING_HISTORY));
    (void)oc_ct_local_append(&app->contents, "\n", 1U);
    show_transcript(app);
    (void)start_job(app, OC_CHAT_AMIGA_JOB_NAVIGATE);
}

/*
 * Benutzen/Speichern of the Einstellungen window: (1) refuse while busy or
 * while queued messages belong to the Gateway being left, (2) adopt the
 * validated copy as the model and connection, (3) persist it (ENV:, with
 * Speichern also ENVARC:; a typed token for the chat and a node without
 * credentials; the node's endpoint, link mode and name), (4) let the node
 * follow, (5) report, (6) let the window follow the new Gateway/session.
 * Returns 1 when the window may close.
 */
static int apply_prefs(app_state *app, int save_envarc)
{
    char token[OC_CREDSTORE_TOKEN_CAPACITY];
    char old_session[sizeof(app->turn.config.session_key)];
    char old_gateway[sizeof(app->turn.config.gateway_id)];
    oc_app_prefs_edit edit;
    oc_app_prefs_files files;
    oc_app_prefs_written written;
    oc_app_prefs_outcome outcome;
    oc_app_prefs_follow follow;
    unsigned long failure;
    switch (oc_app_prefs_check(app_busy(app), oc_chat_send_pending(&app->send),
            &app->settings, &app->prefs.edited, app->turn.config.gateway_id)) {
    case OC_APP_PREFS_APPLY:
        break;
    case OC_APP_PREFS_BUSY:
        oc_prefs_status(&app->prefs, oc_text(MSG_BUSY_WAIT));
        return 0;
    case OC_APP_PREFS_SWITCH_LATER:
        oc_prefs_status(&app->prefs, oc_text(MSG_PROFILE_SWITCH_LATER));
        return 0;
    }
    /* New address, pin, token, or live setting: the next command or the
     * idle restart opens a new session with them. */
    stop_session(app);
    copy_text(old_session, sizeof(old_session), app->turn.config.session_key);
    copy_text(old_gateway, sizeof(old_gateway), app->turn.config.gateway_id);
    oc_app_prefs_edit_of(&app->settings, &app->prefs.edited, &edit);
    memset(&outcome, 0, sizeof(outcome));
    outcome.save_envarc = save_envarc;
    outcome.name_changed = edit.name_changed;
    outcome.exec_changed = oc_prefs_exec_changed(&app->prefs);
    outcome.have_token = oc_prefs_take_token(&app->prefs, token, sizeof(token));
    adopt_prefs(app, &edit);
    files.token_path = app->turn.config.token_path;
    files.node_token_path = app->node_token_path;
    files.node_credential_path = app->node_credential_path;
    oc_app_settings_amiga_write(&app->settings, save_envarc,
        outcome.have_token ? token : NULL, &files, oc_prefs_exec_trusted(&app->prefs), &written);
    memset(token, 0, sizeof(token));
    failure = oc_app_prefs_write_failure(written.saved, written.token_saved, written.node_saved);
    if (failure != 0UL) {
        oc_prefs_status(&app->prefs, oc_text(failure));
        return 0;
    }
    outcome.node_token = written.node_token;
    follow_node(app, &outcome);
    report_prefs(app, &outcome);
    oc_app_prefs_follow_of(old_session, old_gateway, app->turn.config.session_key,
        app->turn.config.gateway_id, app->need_identity, &follow);
    follow_connection(app, &follow);
    return 1;
}

/*
 * Starts the installed node after its first token was handed over, through
 * the same Start-OpenClawNode script the owner runs. Needs the identity the
 * node signs with; asynchronous, the window never waits for it.
 */
static int start_node(app_state *app)
{
    if (app->need_identity || !oc_app_settings_amiga_file_exists(app->turn.config.identity_path))
        return 0;
    return oc_node_led_start_node(&app->node_led);
}

/* --- node LED (oc_node_led_amiga.h) ------------------------------------------ */

static void node_expected(app_state *app, oc_node_expected *expected)
{
    expected->host = app->turn.config.host;
    expected->port = app->turn.config.port;
    expected->secure = app->turn.config.secure;
}

/*
 * The LED follows the node's published status. The status line hears about
 * changes only around a click (or a transition it started) and never while
 * a chat command runs.
 */
static void node_led_update(app_state *app)
{
    oc_node_expected expected;
    node_expected(app, &expected);
    if ((oc_node_led_update(&app->node_led, app->window, app->gadgets[OC_GID_NODE_LED],
            &expected) & OC_NODE_LED_ANNOUNCE) != 0 && !app_busy(app))
        set_status(app, oc_node_led_text(&app->node_led));
}

/* A click on the LED: green stops the node, red (re)starts it, yellow waits. */
static void node_led_click(app_state *app)
{
    oc_node_expected expected;
    int said;
    node_expected(app, &expected);
    said = oc_node_led_click(&app->node_led, app->window, app->gadgets[OC_GID_NODE_LED],
        &expected, app->need_identity);
    if ((said & OC_NODE_LED_ANNOUNCE) != 0 && !app_busy(app))
        set_status(app, oc_node_led_text(&app->node_led));
    set_status(app, oc_node_led_text(&app->node_led));
}

/* Confirmed Neu-koppeln: forget the active gateway's stored pairing. */
static void repair_prefs(app_state *app)
{
    char pair[80];
    if (app_busy(app)) {
        oc_prefs_status(&app->prefs, oc_text(MSG_BUSY_WAIT));
        return;
    }
    /* The connection was authenticated with the pairing being removed. */
    stop_session(app);
    oc_app_settings_amiga_forget_pairing(app->turn.config.credential_path,
        app->turn.config.token_path);
    pair_state_text(app, pair, sizeof(pair));
    oc_prefs_set_pair_state(&app->prefs, pair);
    oc_prefs_status(&app->prefs,
        oc_text(MSG_PAIRING_CLEARED));
}

static void handle_prefs_action(app_state *app, oc_prefs_action action)
{
    if (action == OC_PREFS_ACTION_CANCEL) {
        oc_prefs_close(&app->prefs);
    } else if (action == OC_PREFS_ACTION_USE || action == OC_PREFS_ACTION_SAVE) {
        /* Amiga preferences convention: Benutzen/Speichern close the window. */
        if (apply_prefs(app, action == OC_PREFS_ACTION_SAVE))
            oc_prefs_close(&app->prefs);
    } else if (action == OC_PREFS_ACTION_TEST) {
        if (app_busy(app)) {
            oc_prefs_status(&app->prefs, oc_text(MSG_BUSY_WAIT));
        } else {
            const oc_config_profile *profile;
            profile = &app->prefs.edited.profiles[app->prefs.edited.active];
            copy_text(app->turn.test_host, sizeof(app->turn.test_host),
                profile->host);
            app->turn.test_port = profile->port;
            app->turn.test_secure = profile->tls;
            copy_text(app->turn.test_tls_fingerprint,
                sizeof(app->turn.test_tls_fingerprint), profile->tls_fingerprint);
            if (start_test(app)) oc_prefs_status(&app->prefs, oc_text(MSG_TESTING));
            else oc_prefs_status(&app->prefs, oc_text(MSG_TEST_START_FAILED));
        }
    } else if (action == OC_PREFS_ACTION_REPAIR) {
        repair_prefs(app);
    }
}

/* A client run id (chat.send idempotencyKey), unique per message: the
 * time, fresh entropy when the collector is ready, and a counter. */
static void make_client_run_id(app_state *app, char *output)
{
    unsigned char random[4];
    unsigned long mix;
    mix = 0UL;
    if (app->entropy_open &&
        oc_entropy_random_fill(&app->entropy.collector, random, sizeof(random)) == OC_ENTROPY_OK)
        mix = ((unsigned long)random[0] << 24) | ((unsigned long)random[1] << 16) |
            ((unsigned long)random[2] << 8) | (unsigned long)random[3];
    oc_chat_send_run_id(&app->send, app_ticks(), mix, output);
}

/* Whether queued sends and aborts may use the worker now. */
static int send_work_allowed(app_state *app)
{
    return !app_busy(app) && !app->need_identity && !gateway_missing(app) && !app->want_quit;
}

/*
 * Starts the SEND command for the next message the outbox allows (any
 * chat). The message's chat is named explicitly, so a queued message of a
 * background chat goes out while another chat is open.
 */
static int pump_outbox(app_state *app)
{
    unsigned int slot;
    oc_chat_outbox_entry *entry;
    char run[OC_CHAT_ID_CAPACITY];
    if (!send_work_allowed(app)) return 0;
    if (!oc_chat_send_next(&app->send, outbox_now(), &slot)) return 0;
    make_client_run_id(app, run);
    if (!oc_chat_send_begin(&app->send, slot, run, outbox_now())) return 0;
    entry = &app->send.outbox.entries[slot];
    copy_text(app->turn.message, sizeof(app->turn.message), entry->text);
    copy_text(app->turn.send_session_key, sizeof(app->turn.send_session_key), entry->session_key);
    copy_text(app->turn.send_run_id, sizeof(app->turn.send_run_id), run);
    if (is_open_chat(app, entry->session_key)) {
        char *converted;
        converted = to_amiga(entry->text);
        /* Leaves the "wartet" block and becomes the own entry. */
        append_transcript(app, oc_text(MSG_SPEAKER_USER), converted != NULL ? converted : "?");
        if (converted != NULL) FreeVec(converted);
    }
    if (!start_job(app, OC_CHAT_AMIGA_JOB_SEND)) {
        oc_chat_send_not_started(&app->send, slot, outbox_now());
        oc_chat_timer_amiga_arm(&app->timer, OC_CHAT_TIMER_OUTBOX_POLL_TICKS);
        return 0;
    }
    return 1;
}

/* Abort requests and released runs wait for a free worker. */
static int pump_aborts(app_state *app)
{
    oc_chat_abort_request request;
    if (!send_work_allowed(app)) return 0;
    if (!oc_chat_send_next_abort(&app->send, &request)) return 0;
    copy_text(app->turn.abort_session_key, sizeof(app->turn.abort_session_key),
        request.session_key);
    copy_text(app->turn.abort_run_id, sizeof(app->turn.abort_run_id), request.run_id);
    app->turn.abort_forget = request.forget;
    if (start_job(app, OC_CHAT_AMIGA_JOB_ABORT)) return 1;
    /* A released run stays forgotten; a reply abort is requested again. */
    oc_chat_send_abort_not_started(&app->send, &request);
    return 0;
}

/*
 * Everything that waits for a free worker, in order: a deferred chat
 * switch, the open chat's history refresh after its reply, abort requests,
 * the next outbox message, and a requested roster page. Each runs only
 * while no command is active, so none of them waits behind a reply.
 */
static void pump_work(app_state *app)
{
    char key[OC_CHAT_SESSION_CAPACITY];
    if (app_busy(app) || app->want_quit) return;
    if (oc_sa_nav_take_switch(&app->nav, key, sizeof(key))) {
        switch_session(app, key);
        if (app_busy(app)) return;
    }
    if (oc_ce_life_refresh_begin(&app->life)) {
        if (start_job(app, OC_CHAT_AMIGA_JOB_HISTORY)) return;
        oc_ce_life_refresh_not_started(&app->life);
        set_busy(app, 0);
        set_status(app, oc_text(MSG_READY_HISTORY_STALE));
        maybe_auto_quit(app);
    }
    if (pump_aborts(app)) return;
    if (pump_outbox(app)) return;
    if (oc_sa_nav_view_load_wanted(&app->nav) && !app_busy(app)) {
        (void)load_view(app);
        if (app_busy(app)) return;
    }
    if (!app_busy(app) && oc_sa_nav_take_more(&app->nav)) load_more_sessions(app);
    /* Last: user work always goes first. */
    activity_check(app);
}

/*
 * Senden: the composer's text joins the open chat's FIFO and the composer
 * is emptied for the next message. It goes out at once when the chat has
 * nothing in flight and the worker is free, otherwise it is shown as
 * "Du (wartet)". A full queue keeps the text in the composer.
 */
static int start_turn(app_state *app)
{
    STRPTR exported;
    size_t length;
    unsigned int slot;
    oc_chat_outbox_result queued;
    switch (oc_chat_send_compose_check(app->need_identity, app->turn.check_restored_chat,
            oc_sa_nav_switch_pending(&app->nav), gateway_missing(app))) {
    case OC_CHAT_COMPOSE_OK:
        break;
    case OC_CHAT_COMPOSE_SILENT:
        return 0;
    case OC_CHAT_COMPOSE_KEPT_CHECK:
        set_status(app, oc_text(MSG_DRAFT_KEPT_CHECK));
        return 0;
    case OC_CHAT_COMPOSE_KEPT_SWITCH:
        set_status(app, oc_text(MSG_DRAFT_KEPT_SWITCH));
        return 0;
    case OC_CHAT_COMPOSE_NO_GATEWAY:
        set_status(app, APP_NO_GATEWAY_STATUS);
        return 0;
    }
    exported = (STRPTR)DoGadgetMethod(app->gadgets[OC_GID_INPUT], app->window, NULL,
        GM_TEXTEDITOR_ExportText, NULL);
    if (exported == NULL || exported[0] == '\0') {
        if (exported != NULL) FreeVec(exported);
        /* An empty Senden retries the open chat's never-written messages. */
        if (oc_chat_send_retry_held(&app->send, app->turn.config.session_key) != 0U) {
            show_transcript(app);
            pump_work(app);
            set_ready_status(app);
        }
        return 0;
    }
    length = strlen(exported);
    if (length >= sizeof(app->composer)) {
        FreeVec(exported);
        set_status(app, oc_text(MSG_MESSAGE_TOO_LONG));
        return 0;
    }
    memcpy(app->composer, exported, length + 1U);
    FreeVec(exported);
    if (!oc_amiga_to_utf8(app->composer, app->send_utf8, sizeof(app->send_utf8), NULL)) {
        app->composer[0] = '\0';
        set_status(app, oc_text(MSG_MESSAGE_TOO_LONG));
        return 0;
    }
    queued = oc_chat_outbox_enqueue(&app->send.outbox, app->turn.config.session_key,
        app->send_utf8, outbox_now(), &slot);
    memset(app->send_utf8, 0, sizeof(app->send_utf8));
    app->composer[0] = '\0';
    if (queued != OC_CHAT_OUTBOX_OK) {
        /* The text stays in the composer. */
        set_status(app, oc_text(oc_chat_send_queue_refusal(queued)));
        return 0;
    }
    (void)DoGadgetMethod(app->gadgets[OC_GID_INPUT], app->window, NULL,
        GM_TEXTEDITOR_ClearText, NULL);
    /* Senden also retries this chat's held (never written) messages. */
    (void)oc_chat_send_retry_held(&app->send, app->turn.config.session_key);
    show_transcript(app);
    pump_work(app);
    if (!oc_ce_life_command_active(&app->life) || app->turn.job != OC_CHAT_AMIGA_JOB_SEND ||
            !is_open_chat(app, app->turn.send_session_key))
        set_ready_status(app);
    refresh_controls(app);
    return 1;
}

/* The composer's text (FreeVec) or NULL: the built-in export hook always
 * returns a buffer, so NULL means it could not be read (no memory). */
static STRPTR export_composer(app_state *app)
{
    return (STRPTR)DoGadgetMethod(app->gadgets[OC_GID_INPUT], app->window, NULL,
        GM_TEXTEDITOR_ExportText, NULL);
}

/*
 * Abbrechen on a never-written message (oc_chat_send_held_admit): back
 * into an empty composer, and out of the queue only once the composer was
 * read back holding it. A composer with text is never replaced: the
 * request is refused and both texts stay. Nothing is sent.
 */
static void return_held_message(app_state *app, unsigned int slot)
{
    STRPTR exported;
    char *converted;
    oc_chat_held_outcome outcome;
    exported = export_composer(app);
    outcome = oc_chat_send_held_admit((const char *)exported);
    if (exported != NULL) FreeVec(exported);
    if (outcome == OC_CHAT_HELD_RETURNED) {
        converted = to_amiga(app->send.outbox.entries[slot].text);
        if (converted == NULL) {
            outcome = OC_CHAT_HELD_KEPT_ERROR;
        } else {
            SetGadgetAttrs(app->gadgets[OC_GID_INPUT], app->window, NULL,
                GA_TEXTEDITOR_Contents, converted, TAG_END);
            exported = export_composer(app);
            outcome = oc_chat_send_held_verify(converted, (const char *)exported);
            if (exported != NULL) FreeVec(exported);
            FreeVec(converted);
            /* Not intact: the composer was empty before and is again; the
             * message stays held. */
            if (outcome != OC_CHAT_HELD_RETURNED)
                (void)DoGadgetMethod(app->gadgets[OC_GID_INPUT], app->window, NULL,
                    GM_TEXTEDITOR_ClearText, NULL);
        }
    }
    set_status(app, oc_text(oc_chat_send_held_text(outcome)));
    if (oc_chat_send_held_take(&app->send, slot, outcome)) {
        show_transcript(app);
        pump_work(app);
    }
}

/* Ends the running command only; the connection stays (abort_seq). */
static void cancel_running_command(app_state *app)
{
    oc_chat_amiga_abort_command(&app->turn);
    set_status(app, oc_text(MSG_CANCELLING));
}

/*
 * Abbrechen acts on the open chat only (oc_chat_send_abort_plan): its
 * sending message (abort before the ACK), its acknowledged run
 * (chat.abort), its uncertain message (the user's explicit release:
 * chat.abort, forgotten, never resent; the queue continues), or its held
 * never-written message (back into an empty composer; refused while the
 * composer holds text, so neither text is lost).
 * Without one, the running non-send command (e.g. a history load) is
 * cancelled as before. Other chats are untouched.
 */
static void abort_pressed(app_state *app)
{
    oc_chat_abort_input input;
    oc_chat_abort_action action;
    unsigned int slot;
    input.open_key = app->turn.config.session_key;
    input.command_active = oc_ce_life_command_active(&app->life);
    input.session_running = oc_ce_life_session_running(&app->life);
    input.command_is_send_or_abort = app->turn.job == OC_CHAT_AMIGA_JOB_SEND ||
        app->turn.job == OC_CHAT_AMIGA_JOB_ABORT;
    /* Asked only where it decides, as before: oc_amiga_worker_finished
     * may end a lost worker locally. */
    input.busy = !oc_ce_life_session_running(&app->life) &&
        !oc_chat_outbox_active(&app->send.outbox, input.open_key, NULL) && app_busy(app);
    slot = 0U;
    action = oc_chat_send_abort_plan(&app->send, &input, &slot);
    switch (action) {
    case OC_CHAT_ABORT_NONE:
        return;
    case OC_CHAT_ABORT_COMMAND:
        cancel_running_command(app);
        return;
    case OC_CHAT_ABORT_WORKER:
        (void)oc_amiga_worker_cancel(&app->worker);
        set_status(app, oc_text(MSG_CANCELLING));
        return;
    case OC_CHAT_ABORT_OWN_NOTHING:
        break;
    case OC_CHAT_ABORT_SENDING:
        cancel_running_command(app);
        break;
    case OC_CHAT_ABORT_REPLY:
        oc_chat_send_request_abort(&app->send, slot);
        set_status(app, oc_text(MSG_CANCELLING_REPLY));
        pump_work(app);
        break;
    case OC_CHAT_ABORT_RELEASE:
        if (oc_chat_send_release(&app->send, app->send.outbox.entries[slot].session_key)) {
            append_transcript(app, "OpenClaw", oc_text(MSG_RELEASED_UNCLEAR));
            pump_work(app);
            set_ready_status(app);
        }
        break;
    case OC_CHAT_ABORT_HELD:
        return_held_message(app, slot);
        break;
    }
    /* Every action on the open chat's own message. */
    refresh_controls(app);
}

/*
 * Selecting a sidebar row makes it the current session at once and loads its
 * conversation, as the macOS sidebar's selection does; the same connection
 * refreshes the roster, standing in for the macOS live session subscription.
 */
static void switch_session(app_state *app, const char *key)
{
    switch (oc_sa_nav_switch(&app->nav, key, app->turn.config.session_key, app->need_identity,
            app_busy(app))) {
    case OC_SA_SWITCH_SAME:
        return;
    case OC_SA_SWITCH_RESELECT:
        oc_sidebar_amiga_reselect(&app->sidebar, app->window);
        return;
    case OC_SA_SWITCH_LATER:
        set_status(app, oc_text(MSG_SWITCH_AFTER_REQUEST));
        return;
    case OC_SA_SWITCH_OPEN:
        break;
    }
    oc_ce_life_refresh_forget(&app->life);
    app->turn.check_restored_chat = 0;
    if (!oc_sa_switch_keeps_notice(key)) app->restore_notice = 0;
    copy_text(app->turn.config.session_key, sizeof(app->turn.config.session_key), key);
    /* A click is not reading: the marker stays until the page is shown. */
    oc_sidebar_marks_open_hidden(&app->marks);
    rebuild_tree(app);
    oc_ct_reset_history(&app->contents);
    oc_ct_local_set(&app->contents, oc_text(MSG_LOADING_HISTORY));
    (void)oc_ct_local_append(&app->contents, "\n", 1U);
    show_transcript(app);
    (void)start_job(app, OC_CHAT_AMIGA_JOB_NAVIGATE);
}

/* The "Weitere laden" row: the next Gateway page joins the shown view's roster. */
static void load_more_sessions(app_state *app)
{
    oc_session_roster *roster;
    roster = oc_sidebar_roster(&app->sidebar.lists, app->nav.view);
    if (!oc_sa_nav_begin_more(&app->nav, roster, app_busy(app), app->need_identity)) {
        oc_sidebar_amiga_reselect(&app->sidebar, app->window);
        return;
    }
    if (!start_job(app, OC_CHAT_AMIGA_JOB_SESSIONS)) {
        oc_sa_nav_more_done(&app->nav);
        oc_sidebar_amiga_reselect(&app->sidebar, app->window);
        return;
    }
    set_status(app, oc_text(MSG_LOADING_MORE));
}

/* The first page of the shown view (archive on opening, a stale list). */
static int load_view(app_state *app)
{
    if (!oc_sa_nav_begin_view_load(&app->nav, app_busy(app), app->need_identity)) return 0;
    if (!start_job(app, OC_CHAT_AMIGA_JOB_SESSIONS)) return 0;
    set_status(app, oc_text(oc_sa_loading_text(app->nav.view)));
    return 1;
}

/* A release in the tree (oc_sa_plan_click). */
static void tree_released(app_state *app)
{
    oc_sa_click click;
    oc_sidebar_amiga_click(&app->sidebar, &click);
    switch (oc_sa_plan_click(&click)) {
    case OC_SA_CLICK_MORE:
        load_more_sessions(app);
        break;
    case OC_SA_CLICK_RESELECT:
        oc_sidebar_amiga_reselect(&app->sidebar, app->window);
        break;
    case OC_SA_CLICK_OPEN:
        switch_session(app, oc_sidebar_amiga_row_key(&app->sidebar,
            (unsigned int)(click.data - 1UL)));
        break;
    case OC_SA_CLICK_NONE:
        break;
    }
}

/* A string gadget's text, NULL when it has none. */
static const char *gadget_text(struct Gadget *gadget)
{
    struct StringInfo *info;
    info = (struct StringInfo *)gadget->SpecialInfo;
    return info != NULL && info->Buffer != NULL ? (const char *)info->Buffer : NULL;
}

/* The sidebar search filters locally, like the macOS .searchable field;
 * each view keeps its own search text. */
static void search_changed(app_state *app)
{
    oc_sa_nav_search(&app->nav, gadget_text(app->gadgets[OC_GID_SEARCH]));
    rebuild_tree(app);
}

/* After a sidebar button or menu the composer gets the keyboard back. */
static void focus_composer(app_state *app)
{
    if (app->window != NULL && !app->need_identity)
        ActivateLayoutGadget(app->gadgets[OC_GID_ROOT], app->window, NULL,
            (Object)app->gadgets[OC_GID_INPUT]);
}

/*
 * Proof hook: "<SIDEBARLOG>.geo" with the screen boxes an input.device
 * proof clicks: the bar's buttons, the tree, every session row drawn under
 * the current scroll position (row<N>, with a "rowkey row<N> <key>" line),
 * and the open popup's entries. Replaced by rename, never half written.
 */
static void write_sidebar_geometry(app_state *app, const struct Window *popup,
    WORD popup_line, unsigned int popup_count)
{
    oc_app_sidebar_report report;
    LONG top;
    if (!oc_app_proof_amiga_wants_sidebar(&app->proof) || app->window == NULL) return;
    top = -1L;
    GetAttr(LISTBROWSER_Top, (Object *)app->gadgets[OC_GID_TREE], (ULONG *)&top);
    report.built_view = oc_sidebar_amiga_built_view(&app->sidebar);
    report.top = (long)top;
    report.rows = oc_sidebar_amiga_row_count(&app->sidebar);
    report.boxes[0] = gadget_box(app, "archiveview", OC_GID_VIEW);
    report.boxes[1] = gadget_box(app, "add", OC_GID_ADD);
    report.boxes[2] = gadget_box(app, "remove", OC_GID_REMOVE);
    report.boxes[3] = gadget_box(app, "tree", OC_GID_TREE);
    report.boxes[4] = gadget_box(app, "search", OC_GID_SEARCH);
    report.boxes[5] = gadget_box(app, "input", OC_GID_INPUT);
    report.boxes[6] = gadget_box(app, "send", OC_GID_SEND);
    report.sidebar = &app->sidebar;
    report.window = app->window;
    report.popup = popup;
    report.popup_line = (int)popup_line;
    report.popup_count = popup_count;
    oc_app_proof_amiga_sidebar_geometry(&app->proof, &report);
}

/* Shows the active roster or the read-only archive (Archiv/Aktiv). */
static void show_view(app_state *app, int view)
{
    oc_sa_view_plan plan;
    if (view == APP_VIEW_ARCHIVE && !oc_sidebar_amiga_open_archive(&app->sidebar)) {
        set_status(app, oc_text(MSG_NO_MEMORY_ARCHIVE));
        return;
    }
    oc_sa_nav_show(&app->nav, view, app->sidebar.lists.stale[view], &plan);
    if (app->window != NULL) {
        SetGadgetAttrs(app->gadgets[OC_GID_VIEW], app->window, NULL,
            GA_Text, (ULONG)oc_text(plan.label), TAG_END);
        SetGadgetAttrs(app->gadgets[OC_GID_SEARCH], app->window, NULL,
            STRINGA_TextVal, (ULONG)oc_sa_nav_search_field(&app->nav, view), TAG_END);
    }
    rebuild_tree(app);
    refresh_controls(app);
    sidebar_log_text(app, "VIEW", plan.log);
    if (plan.load) {
        if (!load_view(app)) set_status(app, oc_text(plan.deferred_text));
    } else if (plan.status_text != 0UL) {
        set_status(app, oc_text(plan.status_text));
    } else {
        set_ready_status(app);
    }
}

/* Every sidebar mutation needs the worker; nothing is queued blindly. */
static oc_sa_gate sidebar_gate(app_state *app)
{
    return oc_sa_nav_gate(&app->nav, app->need_identity, app_busy(app));
}

/* The gate's verdict as before a mutation: 1 to go on. */
static int sidebar_ready(app_state *app)
{
    oc_sa_gate gate;
    gate = sidebar_gate(app);
    if (gate == OC_SA_WAIT) set_status(app, oc_text(MSG_WAIT_REQUEST));
    return gate == OC_SA_GO;
}

/* + (parent ""): an independent root; context menu: a child of parent. */
static void start_create(app_state *app, const char *parent)
{
    if (!sidebar_ready(app)) return;
    /* Inputs before the command is posted: the worker may start at once. */
    copy_text(app->turn.create_parent, sizeof(app->turn.create_parent), parent);
    if (!start_job(app, OC_CHAT_AMIGA_JOB_CREATE)) {
        app->turn.create_parent[0] = '\0';
        return;
    }
    sidebar_log_text(app, "CREATE", oc_sa_create_log(parent));
}

/* Posts the ARCHIVE job for target; 0 when it could not start. */
static int start_patch(app_state *app, const oc_session_archive_target *target,
    const oc_sa_patch_texts *texts)
{
    oc_sa_nav_patch_begin(&app->nav, target);
    copy_text(app->turn.patch_key, sizeof(app->turn.patch_key), target->key);
    copy_text(app->turn.patch_session_id, sizeof(app->turn.patch_session_id), target->session_id);
    copy_text(app->turn.patch_lifecycle, sizeof(app->turn.patch_lifecycle), target->lifecycle);
    app->turn.patch_archived = target->archive;
    if (!start_job(app, OC_CHAT_AMIGA_JOB_ARCHIVE)) return 0;
    set_status(app, oc_text(texts->started));
    sidebar_log_text(app, texts->log, target->key);
    return 1;
}

/* -: archives the selected chat of the active tree, exactly that one. */
static void remove_pressed(app_state *app)
{
    int row;
    const char *key;
    oc_session_archive_target target;
    oc_session_archive_verdict verdict;
    oc_sa_patch_texts texts;
    oc_sa_gate gate;
    char body[OC_SESSION_TREE_TITLE_CAPACITY + 200U];
    gate = sidebar_gate(app);
    row = oc_sidebar_amiga_selected_session(&app->sidebar);
    switch (oc_sa_plan_remove(app->nav.view, oc_sidebar_amiga_built_view(&app->sidebar), gate,
            row >= 0)) {
    case OC_SA_REMOVE_NOT_HERE:
        return;
    case OC_SA_REMOVE_GATE:
        if (gate == OC_SA_WAIT) set_status(app, oc_text(MSG_WAIT_REQUEST));
        return;
    case OC_SA_REMOVE_NO_CHAT:
        set_status(app, oc_text(MSG_NO_CHAT_SELECTED));
        return;
    case OC_SA_REMOVE_PREPARE:
        break;
    }
    oc_sa_patch_texts_of(1, &texts);
    key = oc_sidebar_amiga_row_key(&app->sidebar, (unsigned int)row);
    verdict = oc_sa_prepare(&app->sidebar.lists.active, key, 1, &app->send.outbox, &target);
    if (verdict != OC_SESSION_ARCHIVE_OK) {
        set_status(app, oc_session_archive_message(verdict, 1));
        sidebar_log_text(app, texts.refused_log, key);
        return;
    }
    (void)oc_text_format(body, sizeof(body), MSG_ARCHIVE_CONFIRM,
        oc_sidebar_amiga_row_title(&app->sidebar, (unsigned int)row), NULL);
    if (!oc_sidebar_amiga_confirm(app->window, body, oc_text(MSG_ARCHIVE_BUTTONS))) {
        set_status(app, oc_text(MSG_ARCHIVE_CANCELLED));
        sidebar_log_text(app, texts.declined_log, key);
        focus_composer(app);
        return;
    }
    /* The requester was modal: the roster cannot have changed meanwhile. */
    if (!start_patch(app, &target, &texts)) set_status(app, oc_text(texts.start_failed));
    focus_composer(app);
}

/* The archive's context menu action, for exactly the right-clicked row. */
static void restore_chat(app_state *app, const char *key)
{
    oc_session_archive_target target;
    oc_session_archive_verdict verdict;
    oc_sa_patch_texts texts;
    if (app->sidebar.lists.archive == NULL || !sidebar_ready(app)) return;
    oc_sa_patch_texts_of(0, &texts);
    verdict = oc_sa_prepare(app->sidebar.lists.archive, key, 0, NULL, &target);
    if (verdict != OC_SESSION_ARCHIVE_OK) {
        set_status(app, oc_session_archive_message(verdict, 0));
        sidebar_log_text(app, texts.refused_log, key);
        return;
    }
    if (!start_patch(app, &target, &texts)) set_status(app, oc_text(texts.start_failed));
}

/* Proof hook of the open pop-up (oc_popup_amiga_run): its entries' boxes. */
static void popup_shown(void *user, const struct Window *popup, int line, unsigned int count)
{
    write_sidebar_geometry((app_state *)user, popup, (WORD)line, count);
}

/* Proof hook: rewrites the geometry when the drawn rows or the scroll moved. */
static void sidebar_geometry_tick(app_state *app)
{
    if (!oc_app_proof_amiga_wants_sidebar(&app->proof) || app->window == NULL) return;
    if (oc_app_proof_amiga_sidebar_moved(&app->proof,
            oc_sidebar_amiga_signature(&app->sidebar, app->window)))
        write_sidebar_geometry(app, NULL, 0, 0U);
}

/* A right click on the tree at x/y (after the window's input was handled). */
static void open_context_menu(app_state *app, int x, int y)
{
    const char *items[1];
    char key[OC_CHAT_SESSION_CAPACITY];
    char title[OC_SESSION_TREE_TITLE_CAPACITY];
    int view;
    int choice;
    int interrupted;
    if (app->window == NULL || app->need_identity) return;
    view = oc_sidebar_amiga_built_view(&app->sidebar);
    items[0] = oc_text(oc_sa_context_entry(view));
    /* The exact target, fixed before the menu opens. */
    if (!oc_sidebar_amiga_target(&app->sidebar, (WORD)x, (WORD)y, key, sizeof(key),
            title, sizeof(title))) {
        set_status(app, oc_text(MSG_CONTEXT_NONE));
        sidebar_log_text(app, "CONTEXT_NONE", "-");
        return;
    }
    sidebar_log_text(app, "CONTEXT", key);
    /* The worker's news (and CTRL-C) end the menu at once and are
     * dispatched by run_event_loop; the target is then dropped, never
     * acted on after the sidebar may have changed. */
    choice = oc_popup_amiga_run(app->window, (WORD)(app->window->LeftEdge + x),
        (WORD)(app->window->TopEdge + y), title, items, 1U,
        (1UL << app->worker_port->mp_SigBit) | SIGBREAKF_CTRL_C, &interrupted,
        popup_shown, app);
    switch (oc_sa_context_choice(view, choice)) {
    case OC_SA_CONTEXT_CANCEL:
        sidebar_log_text(app, interrupted ? "CONTEXT_INTERRUPTED" : "CONTEXT_CANCEL", key);
        break;
    case OC_SA_CONTEXT_RESTORE:
        restore_chat(app, key);
        break;
    case OC_SA_CONTEXT_NEW_CHILD:
        start_create(app, key);
        break;
    }
    focus_composer(app);
}

/* The editable title field mirrors the macOS rename alert. Its native text
 * is copied into worker-owned UTF-8 storage before sessions.patch starts. */
static void rename_current(app_state *app)
{
    const char *native;
    oc_sa_rename result;
    if (app_busy(app) || app->need_identity) return;
    native = gadget_text(app->gadgets[OC_GID_TITLE]);
    if (native == NULL) return;
    result = oc_sa_rename_label(native, app->turn.rename_label, sizeof(app->turn.rename_label));
    if (result != OC_SA_RENAME_OK) {
        set_status(app, oc_text(oc_sa_rename_text(result)));
        update_title(app);
        return;
    }
    (void)start_job(app, OC_CHAT_AMIGA_JOB_RENAME);
}

static int identity_missing(const char *path)
{
    unsigned char seed[OC_IDENTITY_SEED_BYTES];
    oc_keystore_result result;
    oc_chat_amiga_files_obtain();
    result = oc_keystore_load_seed(path, seed);
    oc_chat_amiga_files_release();
    memset(seed, 0, sizeof(seed));
    return result == OC_KEYSTORE_NOT_FOUND;
}

static void update_identity_progress(app_state *app)
{
    char text[160];
    char number[12];
    unsigned long bits;
    bits = oc_entropy_credited_bits(&app->entropy.collector);
    if (bits < app->reported_bits + 16UL && bits < OC_ENTROPY_TARGET_BITS) return;
    app->reported_bits = bits;
    format_ulong(number, bits > OC_ENTROPY_TARGET_BITS ? OC_ENTROPY_TARGET_BITS : bits);
    (void)oc_text_format(text, sizeof(text), MSG_ENTROPY_PROGRESS, number, NULL);
    set_status(app, text);
}

/* Creates the device identity once the collector is ready; fails closed before. */
static void try_create_identity(app_state *app)
{
    oc_random_source source;
    oc_identity identity;
    oc_keystore_result stored;
    int created;
    update_identity_progress(app);
    if (oc_entropy_status(&app->entropy.collector) != OC_ENTROPY_OK) return;
    oc_entropy_amiga_random_source(&app->entropy, &source);
    memset(&identity, 0, sizeof(identity));
    created = 0;
    oc_chat_amiga_files_obtain();
    stored = oc_keystore_load_or_create(app->turn.config.identity_path, &source, &identity, &created);
    oc_chat_amiga_files_release();
    if (stored != OC_KEYSTORE_OK) {
        /* Reported once; the UI stays locked because nothing can authenticate. */
        oc_identity_wipe(&identity);
        app->identity_failed = 1;
        append_transcript(app, "OpenClaw", oc_text(MSG_IDENTITY_SAVE_FAILED));
        set_status(app, oc_text(MSG_IDENTITY_NOT_SAVED));
        return;
    }
    oc_identity_wipe(&identity);
    app->need_identity = 0;
    append_transcript(app, "OpenClaw", created
        ? oc_text(MSG_IDENTITY_CREATED)
        : oc_text(MSG_IDENTITY_LOADED));
    set_status(app, gateway_missing(app) ? APP_NO_GATEWAY_STATUS : oc_text(MSG_READY));
    set_busy(app, 0);
}

/*
 * The window's IDCMP hook (oc_chat_input_plan_message): the right-button
 * trap over the tree and its context press, the transcript's selection,
 * ReAction's deferred refresh and layout, explicit scroll keys, and the
 * entropy collector's input.
 */
static ULONG idcmp_hook(struct Hook *hook, Object *window, struct IntuiMessage *message)
{
    app_state *app;
    oc_chat_input_event event;
    oc_chat_input_state state;
    oc_chat_input_plan plan;
    (void)window;
    app = (app_state *)hook->h_Data;
    if (message == NULL) return 0UL;
    oc_chat_input_amiga_read(message, &event);
    state.window_open = app->window != NULL;
    state.rmb_trapped = app->nav.rmb_trapped;
    state.need_identity = app->need_identity;
    state.entropy_open = app->entropy_open;
    oc_chat_input_amiga_box(app->window != NULL ? app->gadgets[OC_GID_TREE] : NULL, &state.tree);
    oc_chat_input_plan_message(&event, &state, &plan);
    if (plan.trap != OC_CHAT_INPUT_TRAP_KEEP) {
        oc_chat_input_amiga_trap(app->window, plan.trap);
        oc_sa_nav_trap(&app->nav, plan.trap == OC_CHAT_INPUT_TRAP_SET);
    }
    /* Right button over the tree (RMBTRAP): the row's context menu opens
     * once RA_HandleInput is done, at this exact position. */
    if (plan.context) {
        oc_sa_nav_context_press(&app->nav, (int)message->MouseX, (int)message->MouseY);
        return 0UL;
    }
    /* Marking text in the transcript; dragging past its edges scrolls it,
     * which is explicit scroll input like the wheel. */
    if (plan.transcript &&
            (oc_transcript_amiga_input(&app->transcript, message) & OC_TRANSCRIPT_SCROLLED) != 0)
        oc_tv_follow_dragged(&app->scroll);
    /* LAYOUT_DeferLayout keeps rendering out of input.device. The NDK
     * requires the application to service both deferred notifications;
     * otherwise updates remain pending until another gadget event happens. */
    if (plan.update != OC_CHAT_INPUT_UPDATE_NONE) {
        if (plan.update == OC_CHAT_INPUT_UPDATE_REFRESH) {
            app->refreshes++;
            RefreshGList(app->gadgets[OC_GID_ROOT], app->window, NULL, 1L);
        } else if (plan.update == OC_CHAT_INPUT_UPDATE_LAYOUT) {
            app->layouts++;
            oc_transcript_amiga_invalidate(&app->transcript);
            (void)RethinkLayout(app->gadgets[OC_GID_ROOT], app->window, NULL, FALSE);
            /* The transcript rewrapped; its line count changed without the user. */
            oc_tv_follow_relayout(&app->scroll);
        }
        return 0UL;
    }
    /* Explicit scrolling of the transcript besides its scroller: the wheel
     * (NewMouse codes) and cursor/page keys. */
    if (plan.scroll_key) oc_tv_follow_user_scrolled(&app->scroll);
    if (plan.entropy == OC_CHAT_INPUT_ENTROPY_KEY)
        (void)oc_entropy_amiga_add_rawkey(&app->entropy, message->Code, message->Qualifier);
    else if (plan.entropy == OC_CHAT_INPUT_ENTROPY_MOVE)
        (void)oc_entropy_amiga_add_mousemove(&app->entropy, message->MouseX, message->MouseY,
            message->Qualifier);
    return 0UL;
}

/* One native Copy path serves the menu and its Right-Amiga+C command key
 * (oc_chat_copy_from): a marked transcript first, otherwise ordinary
 * composer copying. */
static void copy_marked_text(app_state *app)
{
    oc_chat_copy_source source;
    const char *text;
    size_t length;
    unsigned long status;
    int marked;
    int ok;
    if (app->window == NULL) return;
    text = NULL;
    length = 0U;
    marked = oc_transcript_amiga_marked(&app->transcript, &text, &length);
    source = oc_chat_copy_from(1, marked,
        !marked && oc_chat_input_amiga_composer_marked(app->gadgets[OC_GID_INPUT]));
    ok = 0;
    if (source == OC_CHAT_COPY_TRANSCRIPT) ok = oc_chat_input_amiga_clip_write(text, length);
    else if (source == OC_CHAT_COPY_COMPOSER)
        ok = oc_chat_input_amiga_composer_copy(app->window, app->gadgets[OC_GID_INPUT]);
    status = oc_chat_copy_text(source, ok);
    if (status != 0UL) set_status(app, oc_text(status));
}

/* Paste always targets the composer: the transcript is read-only. The menu
 * owns Right-Amiga+V, so this one path also serves the keyboard shortcut. */
static void paste_into_composer(app_state *app)
{
    switch (oc_chat_paste_plan(app->window != NULL, app->need_identity)) {
    case OC_CHAT_PASTE_NONE:
        break;
    case OC_CHAT_PASTE_LATER:
        set_status(app, oc_text(MSG_PASTE_LATER));
        break;
    case OC_CHAT_PASTE_NOW:
        set_status(app, oc_text(oc_chat_paste_text(oc_chat_input_amiga_composer_paste(app->window,
            app->gadgets[OC_GID_ROOT], app->gadgets[OC_GID_INPUT]))));
        break;
    }
}

/* The window object on screen (oc_chat_window_amiga_create) with the
 * window's hooks, menu, sidebar rows and current texts. */
static Object *create_window(app_state *app, struct Screen *screen, struct DiskObject *window_icon)
{
    oc_chat_window_spec spec;
    spec.screen = screen;
    spec.own_screen = app->display.own != NULL && screen == app->display.own;
    spec.saved.remember = app->settings.remember_window;
    spec.saved.left = app->settings.win_left;
    spec.saved.top = app->settings.win_top;
    spec.saved.width = app->settings.win_width;
    spec.saved.height = app->settings.win_height;
    spec.screen_title = app->display.title;
    spec.idcmp_hook = &app->idcmp_hook;
    spec.app_port = app->app_port;
    spec.icon = window_icon;
    spec.menu = &app->menu;
    spec.sidebar_labels = oc_sidebar_amiga_labels(&app->sidebar);
    spec.transcript_hook = oc_transcript_amiga_hook(&app->transcript);
    spec.led_pen = oc_node_led_initial_pen(&app->node_led);
    spec.title = app->title[0];
    spec.status = app->status[0];
    spec.composer = app->composer;
    return oc_chat_window_amiga_create(&spec, app->gadgets);
}

/*
 * Reaching the top of the transcript loads the next older page, one request
 * at a time and only while no other job uses the worker. A transcript that
 * does not fill the view keeps loading until it does.
 */
static void maybe_load_older(app_state *app)
{
    ULONG first;
    ULONG total;
    ULONG visible;
    if (app->window == NULL || !oc_ct_older_possible(&app->contents) || app->need_identity ||
        oc_ce_life_refresh_due(&app->life) || app_busy(app)) return;
    oc_transcript_amiga_view(&app->transcript, &first, &total, &visible);
    if (!oc_tv_follow_wants_older(&app->scroll, first, total, visible)) return;
    app->turn.page_offset = oc_ct_older_begin(&app->contents);
    show_transcript_as(app, VIEW_ANCHOR, "older-loading");
    if (!start_job(app, OC_CHAT_AMIGA_JOB_OLDER)) {
        oc_ct_older_end(&app->contents, 0);
        show_transcript_as(app, VIEW_ANCHOR, "older-failed");
    }
}

/*
 * After input, worker events, and on every tick. Explicit scroll input sets
 * the wanted view: following when it reached the newest line, else the
 * reader's distance from the end. Every other change of the view (a resize
 * or relayout rewrapping the text, or clamping) is returned to the wanted
 * view (oc_tv_follow_check), so a following scroller always shows the
 * newest output and a reader keeps his lines.
 */
static void track_view(app_state *app, int window_check)
{
    ULONG first;
    ULONG total;
    ULONG visible;
    unsigned long want;
    oc_tv_check check;
    if (app->window == NULL) return;
    oc_transcript_amiga_view(&app->transcript, &first, &total, &visible);
    want = 0UL;
    check = oc_tv_follow_track(&app->scroll, first, total, visible, &want);
    if (check == OC_TV_CHECK_USER) {
        /* Leaving the top re-arms a page load that failed. */
        oc_ct_reader_moved(&app->contents, first);
        log_view(app, "user");
    } else if (check == OC_TV_CHECK_CORRECT) {
        /* Only a change is corrected: a view clamped after the last
         * correction stays instead of being fought on every tick. The
         * view's own move is recorded first, for the proof log. */
        log_view(app, "gadget");
        scroll_transcript_to(app, want);
        log_view(app, oc_tv_follow_correct_reason(&app->scroll));
    } else if (check == OC_TV_CHECK_GADGET) {
        log_view(app, "gadget");
    }
    oc_tv_follow_tracked(&app->scroll, check != OC_TV_CHECK_SAME, window_check);
    oc_transcript_amiga_sync_scroller(&app->transcript);
    log_composer(app);
    maybe_load_older(app);
}

/* Proof hook: the locale outcome and a few window texts as shown. */
static void write_locale_log(app_state *app)
{
    oc_app_locale_report report;
    report.has_locale = oc_text_amiga_has_locale();
    report.language = oc_text_amiga_language();
    report.strings = app->locale_strings;
    report.status = app->status[app->status_index];
    oc_app_proof_amiga_locale(&app->proof, &report);
}

/* Last startup checkpoint for native GUI proof diagnostics. */
static void write_startup_stage(app_state *app, const char *stage)
{
    oc_app_proof_amiga_startup(&app->proof, stage);
}

/* Proof hook: one line per screen decision (SCREENLOG=). */
static void screen_log_line(app_state *app, const char *line)
{
    oc_app_proof_amiga_screen_line(&app->proof, line);
}

static void screen_log_window(app_state *app)
{
    oc_app_window_report report;
    struct Screen *screen;
    FILE *file;
    if (!oc_app_proof_amiga_wants_screen(&app->proof) || app->window == NULL) return;
    screen = app->window->WScreen;
    report.custom = app->display.own != NULL;
    report.left = (long)app->window->LeftEdge;
    report.top = (long)app->window->TopEdge;
    report.width = (long)app->window->Width;
    report.height = (long)app->window->Height;
    report.screen_width = (long)screen->Width;
    report.screen_height = (long)screen->Height;
    report.depth = (unsigned long)GetBitMapAttr(screen->RastPort.BitMap, BMA_DEPTH);
    report.display_id = (unsigned long)GetVPModeID(&screen->ViewPort);
    report.bar_height = (long)screen->BarHeight;
    report.front = IntuitionBase->FirstScreen == screen;
    file = oc_app_proof_amiga_screen_file(&app->proof);
    if (file == NULL) return;
    oc_app_proof_screen_window(file, &report);
    fclose(file);
}

/*
 * The chat window on app->display.screen: the LED pens are obtained on that
 * screen first (the LED button is built with them). On failure every
 * screen-bound resource is released again, so the caller can close the
 * screen and try another one.
 */
static int open_main_window(app_state *app, struct DiskObject *window_icon)
{
    /* Migration snapping is for the Workbench palette only. */
    if (app->display.own == NULL) snap_colors_to_palette(app);
    /* The transcript obtains its colour pens on this screen when it first
     * paints, with the (possibly snapped) colours. */
    configure_transcript(app);
    oc_transcript_amiga_set_screen(&app->transcript, app->display.screen);
    oc_node_led_obtain_pens(&app->node_led, app->display.screen);
    app->window_object = create_window(app, app->display.screen, window_icon);
    oc_sidebar_amiga_attach(&app->sidebar, app->gadgets[OC_GID_TREE]);
    oc_transcript_amiga_set_gadgets(&app->transcript, app->gadgets[OC_GID_TRANSCRIPT],
        app->gadgets[OC_GID_TRANSCRIPT_SCROLL]);
    write_startup_stage(app, "window-object");
    if (app->window_object != NULL && !(app->display.own != NULL && app->options.screen_fault_window))
        app->window = (struct Window *)RA_OpenWindow(app->window_object);
    if (app->window == NULL) {
        if (app->window_object != NULL) DisposeObject(app->window_object);
        app->window_object = NULL;
        /* Pens, and anything the render hook cached, belong to the failed
         * screen. */
        oc_transcript_amiga_detach(&app->transcript);
        oc_node_led_release_pens(&app->node_led);
        return 0;
    }
    oc_transcript_amiga_set_window(&app->transcript, app->window);
    return 1;
}

/* The product icon: AmiCrab.info, the program's own tool icon. */
static struct DiskObject *app_icon(void)
{
    return GetDiskObject((STRPTR)OC_APP_ICON);
}

/* Startup: the program drawer, from the Workbench start message if any. */
static BPTR startup_program_dir(int argc, char **argv)
{
    BPTR program_dir;
    program_dir = GetProgramDir();
    if (argc == 0) {
        struct WBStartup *startup;
        startup = (struct WBStartup *)argv;
        if (startup->sm_NumArgs > 0L && startup->sm_ArgList != NULL &&
                startup->sm_ArgList[0].wa_Lock != (BPTR)0)
            program_dir = startup->sm_ArgList[0].wa_Lock;
    }
    return program_dir;
}

/* Startup: the effective configuration. Precedence: compiled defaults <
 * ToolTypes < Companion.prefs < CLI. Returns whether Companion.prefs
 * exists but could not be read. */
static int load_configuration(app_state *app, int argc, char **argv)
{
    struct DiskObject *config_icon;
    char settings_error[OC_CONFIG_ERROR_CAPACITY];
    oc_config_amiga_result loaded;
    config_icon = app_icon();
    apply_tooltypes(&app->turn.config, config_icon);
    if (config_icon != NULL) FreeDiskObject(config_icon);
    oc_config_defaults(&app->settings);
    settings_error[0] = '\0';
    loaded = oc_config_amiga_load(&app->settings, settings_error,
        sizeof(settings_error));
    app->settings_found = loaded == OC_CONFIG_AMIGA_OK;
    /* Device-local and shared with the node; missing means the default
     * label, so the chat never depends on the node being installed. */
    (void)oc_config_amiga_device_name(app->settings.device_name,
        sizeof(app->settings.device_name));
    oc_app_device_name(&app->turn.config, &app->settings);
    /* The credential bases are not known yet: the files stay as they are. */
    if (app->settings_found)
        oc_app_connection_from_settings(&app->turn.config, &app->settings, NULL, NULL);
    if (argc > 1) {
        oc_app_options_parse(&app->options, &app->turn.config, argc, argv);
        oc_node_led_set_marker(&app->node_led, app->options.paths.node);
    }
    return loaded == OC_CONFIG_AMIGA_INVALID;
}

/* Startup: the node's files next to the program. The credential group
 * makes the LED's start action possible; missing programs leave the LED
 * informative only. */
static void resolve_node_paths(app_state *app, BPTR program_dir)
{
    static const char *const programs[3] = {
        "PROGDIR:Stop-OpenClawNode", "PROGDIR:OpenClawStart", "PROGDIR:OpenClawNode"
    };
    char path[OC_NODE_LED_PATH_CAPACITY];
    unsigned int i;
    int ok;
    copy_text(app->node_token_path, sizeof(app->node_token_path), "PROGDIR:gateway-token");
    copy_text(app->node_credential_path, sizeof(app->node_credential_path), "PROGDIR:credentials.occr");
    copy_text(path, sizeof(path), "PROGDIR:Start-OpenClawNode");
    if (!resolve_progdir_path(app->node_token_path, sizeof(app->node_token_path), program_dir) ||
        !resolve_progdir_path(app->node_credential_path, sizeof(app->node_credential_path), program_dir) ||
        !resolve_progdir_path(path, sizeof(path), program_dir)) {
        app->node_token_path[0] = '\0';
        path[0] = '\0';
    }
    oc_node_led_set_program(&app->node_led, OC_NODE_LED_START_SCRIPT, path);
    /* Stop script, launcher and node: all or none. */
    ok = 1;
    for (i = 0U; ok && i < 3U; i++) {
        copy_text(path, sizeof(path), programs[i]);
        ok = resolve_progdir_path(path, sizeof(path), program_dir);
        if (ok) oc_node_led_set_program(&app->node_led,
            (oc_node_led_program)(OC_NODE_LED_STOP_SCRIPT + i), path);
    }
    if (!ok) {
        for (i = 0U; i < 3U; i++)
            oc_node_led_set_program(&app->node_led,
                (oc_node_led_program)(OC_NODE_LED_STOP_SCRIPT + i), "");
    }
}

/* Startup: the resolved credential/token names are the per-gateway bases;
 * the active Gateway slot adds its suffix. */
static void select_gateway_paths(app_state *app)
{
    copy_text(app->base_credential_path, sizeof(app->base_credential_path),
        app->turn.config.credential_path);
    copy_text(app->base_token_path, sizeof(app->base_token_path),
        app->turn.config.token_path);
    if (app->settings_found) {
        (void)oc_app_slot_path(app->turn.config.credential_path,
            sizeof(app->turn.config.credential_path), app->base_credential_path,
            app->settings.active);
        (void)oc_app_slot_path(app->turn.config.token_path,
            sizeof(app->turn.config.token_path), app->base_token_path,
            app->settings.active);
    } else {
        /* No settings file yet: the effective ToolTypes/defaults seed the
         * model, so the Einstellungen window shows what the app really uses
         * and the first Speichern/Benutzen persists it. Nothing is written
         * without an explicit action. */
        oc_app_settings_seed(&app->settings, &app->turn.config);
    }
}

static int reaction_classes_open(void)
{
    return ButtonBase && StringBase && TextFieldBase && WindowBase &&
        LayoutBase && LabelBase && ListBrowserBase && SpaceBase;
}

/* Startup: identity state, render hooks, trackers and the first status. */
static void init_view_state(app_state *app, int settings_invalid)
{
    app->entropy_open = oc_entropy_amiga_init(&app->entropy) == OC_ENTROPY_OK;
    app->need_identity = identity_missing(app->turn.config.identity_path);
    app->idcmp_hook.h_Entry = (HOOKFUNC)HookEntry;
    app->idcmp_hook.h_SubEntry = (HOOKFUNC)idcmp_hook;
    app->idcmp_hook.h_Data = app;
    oc_transcript_amiga_init(&app->transcript, transcript_report, app);
    oc_sidebar_marks_init(&app->marks);
    copy_text(app->status[0], sizeof(app->status[0]), settings_invalid
        ? oc_text(MSG_PREFS_FILE_INVALID) : oc_text(MSG_READY));
    if (app->need_identity)
        copy_text(app->status[0], sizeof(app->status[0]), app->entropy_open
            ? oc_text_format(app->status[1], sizeof(app->status[1]), MSG_ENTROPY_PROGRESS, "0", NULL)
            : oc_text(MSG_NO_TIMER));
}

/* Startup: message ports and the two timers. Only the worker and app
 * ports are required; main() releases whatever was opened. */
static int open_event_sources(app_state *app)
{
    app->worker_port = CreateMsgPort();
    app->app_port = CreateMsgPort();
    /* Without timer.device every delta is drawn at once, as before 0.6.13. */
    (void)oc_chat_timer_amiga_open(&app->timer);
    (void)oc_node_led_open_timer(&app->node_led);
    return app->worker_port != NULL && app->app_port != NULL;
}

/* Startup: worker, outbox, history and the intro transcript. */
static void init_chat_state(app_state *app)
{
    configure_transcript(app);
    oc_chat_screen_amiga_init(&app->display);
    oc_node_led_init(&app->node_led);
    oc_ce_life_init(&app->life);
    oc_chat_retry_init(&app->retry);
    oc_chat_test_limit_init(&app->test_limit);
    write_startup_stage(app, "resources");
    oc_amiga_worker_init(&app->worker, app->worker_port, worker_observer, app);
    /* Every chat job (session, list, history, send, test) is something the
     * user waits for: run it at the window's own priority, not below it. */
    oc_amiga_worker_set_priority_policy(&app->worker, OC_WORKER_PRIORITY_SAME_AS_CALLER);
    oc_chat_send_init(&app->send);
    oc_ct_init(&app->contents);
    oc_live_init(&app->live);
    oc_tv_follow_init(&app->scroll);
    oc_ct_local_set(&app->contents, OC_APP_TITLE "\n" OC_APP_NAME_VERSION "\n");
    (void)oc_ct_local_append(&app->contents, oc_text(MSG_INTRO_SUBTITLE),
        strlen(oc_text(MSG_INTRO_SUBTITLE)));
    (void)oc_ct_local_append(&app->contents, "\n\n", 2U);
    {
        char *initial;
        initial = (char *)malloc(oc_ct_local_length(&app->contents) + 1U);
        if (initial != NULL) {
            memcpy(initial, oc_ct_local(&app->contents), oc_ct_local_length(&app->contents) + 1U);
            oc_transcript_amiga_set_text(&app->transcript, initial);
        }
    }
    current_title(app, app->title[0], sizeof(app->title[0]));
}

/* Start screen: the own screen as chosen. Any failure leaves no window
 * and a reason in display.note; the stored choice stays for correction. */
static void try_own_screen(app_state *app)
{
    const oc_screen_mode *mode;
    oc_screen_result screen_result;
    long open_error;
    mode = app->options.screen_mode_override ? &app->options.override_mode
        : &app->settings.screen_mode;
    screen_result = oc_chat_screen_amiga_open_own(&app->display, mode, &app->proof, &open_error);
    if (screen_result == OC_SCREEN_OK && !open_main_window(app, NULL)) {
        screen_result = OC_SCREEN_WINDOW_FAILED;
        screen_log_line(app, app->options.screen_fault_window
            ? "WINDOW_FAILED injected" : "WINDOW_FAILED");
        oc_chat_screen_amiga_drop_own(&app->display, &app->proof);
    }
    if (screen_result != OC_SCREEN_OK)
        oc_chat_screen_amiga_fallback(&app->display, screen_result, open_error, &app->proof);
}

/* Start screen: Companion.prefs, unless a proof argument overrides it.
 * Any failure on the own screen lands on the Workbench with a reason. */
static int open_start_window(app_state *app)
{
    struct DiskObject *window_icon;
    app->display.note[0] = '\0';
    if (oc_app_want_own_screen(app->options.screen_override, app->settings.screen_custom))
        try_own_screen(app);
    else
        screen_log_line(app, "SCREEN_PLAN workbench");
    if (app->window != NULL) return 1;
    if (!oc_chat_screen_amiga_lock_workbench(&app->display)) return 0;
    window_icon = app_icon();
    if (!open_main_window(app, window_icon)) {
        oc_chat_screen_amiga_unlock_workbench(&app->display);
        return 0;
    }
    return 1;
}

/* After the window opened: fallback reason, logs, and the proof marker. */
static void announce_window_open(app_state *app)
{
    if (app->display.note[0] != '\0') {
        /* Discoverable: status now, the transcript until history arrives,
         * the Workbench title bar while the window is active, and the
         * Einstellungen Chat page. */
        set_status(app, app->display.note);
        append_transcript(app, "OpenClaw", app->display.note);
    }
}

static void write_window_open_marker(app_state *app)
{
    write_startup_stage(app, "window-open");
    write_locale_log(app);
    oc_app_proof_amiga_window_open(&app->proof);
}

/* The window's first contents: busy state, LED, focus and a saved draft. */
static void prepare_window(app_state *app, int draft_matches)
{
    set_busy(app, 0);
    node_led_update(app);
    oc_transcript_amiga_sync_scroller(&app->transcript);
    log_view(app, "open");
    ActivateLayoutGadget(app->gadgets[OC_GID_ROOT], app->window, NULL,
        (Object)app->gadgets[OC_GID_INPUT]);
    if (draft_matches && app->options.auto_message[0] == '\0' &&
        load_composer_draft(app->composer, sizeof(app->composer))) {
        SetGadgetAttrs(app->gadgets[OC_GID_INPUT], app->window, NULL,
            GA_TEXTEDITOR_Contents, app->composer, TAG_END);
        app->composer[0] = '\0';
    }
}

/* The first activity once the window is open (oc_app_start_decide). */
static void start_initial_activity(app_state *app)
{
    oc_app_start_input input;
    oc_app_start_plan plan;
    input.gateway_missing = gateway_missing(app);
    input.need_identity = app->need_identity;
    input.auto_new_thread = app->options.auto_new_thread;
    input.has_auto_message = app->options.auto_message[0] != '\0';
    input.check_restored_chat = app->turn.check_restored_chat;
    input.auto_prefs = app->options.auto_prefs;
    input.history_limit = app->turn.config.history_limit;
    input.default_history = OC_APP_DEFAULT_HISTORY;
    oc_app_start_decide(&input, &plan);
    app->turn.config.history_limit = plan.history_limit;
    if (app->options.auto_prefs) open_prefs(app, (unsigned int)(app->options.auto_prefs - 1));
    switch (plan.action) {
    case OC_APP_START_NO_GATEWAY:
        /* First start: no connection, no reconnect backoff; the user is
         * led to the Verbindung page instead. */
        append_transcript(app, "OpenClaw", APP_NO_GATEWAY_TEXT);
        if (plan.show_no_gateway_status) set_status(app, APP_NO_GATEWAY_STATUS);
        if (plan.open_connection_prefs) open_prefs(app, OC_PREFS_PAGE_CONNECTION);
        log_view(app, "no-gateway");
        break;
    case OC_APP_START_NEW_THREAD:
        /* The + button: an independent root. */
        start_create(app, "");
        break;
    case OC_APP_START_AUTO_MESSAGE:
        SetGadgetAttrs(app->gadgets[OC_GID_INPUT], app->window, NULL,
            GA_TEXTEDITOR_Contents, app->options.auto_message, TAG_END);
        (void)start_turn(app);
        break;
    case OC_APP_START_NAVIGATE:
    case OC_APP_START_SESSIONS:
        /* Like the macOS window: roster and current conversation on open.
         * HISTORY=0 skips the conversation; the sidebar still fills. */
        (void)start_job(app, plan.action == OC_APP_START_NAVIGATE
            ? OC_CHAT_AMIGA_JOB_NAVIGATE : OC_CHAT_AMIGA_JOB_SESSIONS);
        break;
    case OC_APP_START_WAIT:
        break;
    }
}

/* WMHI_UNICONIFY: a new window starts without WFLG_RMBTRAP. */
static void window_uniconified(app_state *app)
{
    app->window = (struct Window *)RA_OpenWindow(app->window_object);
    oc_transcript_amiga_set_window(&app->transcript, app->window);
    oc_sa_nav_window_reopened(&app->nav);
    if (app->window == NULL) return;
    oc_transcript_amiga_invalidate(&app->transcript);
    set_busy(app, app_busy(app));
    oc_node_led_redraw(&app->node_led, app->window, app->gadgets[OC_GID_NODE_LED]);
    oc_transcript_amiga_unsync(&app->transcript);
    oc_tv_follow_relayout(&app->scroll);
}

/* WMHI_MENUPICK: every item of a multi-selection. Returns 1 for Quit. */
static int handle_menu_pick(app_state *app, UWORD code)
{
    struct Menu *strip;
    UWORD selection;
    int quit;
    quit = 0;
    strip = NULL;
    GetAttr(WINDOW_MenuStrip, app->window_object, (ULONG *)&strip);
    selection = code;
    while (strip != NULL && selection != MENUNULL) {
        struct MenuItem *item;
        item = ItemAddress(strip, selection);
        if (item == NULL) break;
        switch (oc_app_menu_pick((unsigned int)MENUNUM(selection),
                (unsigned int)ITEMNUM(selection))) {
        case OC_APP_MENU_SETTINGS:
            open_prefs(app, OC_PREFS_PAGE_CONNECTION);
            break;
        case OC_APP_MENU_ABOUT:
            open_prefs(app, OC_PREFS_PAGE_INFO);
            break;
        case OC_APP_MENU_QUIT:
            quit = 1;
            break;
        case OC_APP_MENU_COPY:
            copy_marked_text(app);
            break;
        case OC_APP_MENU_PASTE:
            paste_into_composer(app);
            break;
        case OC_APP_MENU_NONE:
            break;
        }
        selection = item->NextSelect;
    }
    return quit;
}

/* WMHI_GADGETUP of one gadget. */
static void handle_gadget_up(app_state *app, ULONG gadget)
{
    switch (gadget) {
    case OC_GID_TRANSCRIPT_SCROLL:
        oc_transcript_amiga_scroller_moved(&app->transcript);
        oc_tv_follow_user_scrolled(&app->scroll);
        break;
    case OC_GID_SEND:
        (void)start_turn(app);
        /* The button took focus. Return it to the editor even
         * when the send was refused and the draft is intact. */
        if (!app->need_identity)
            ActivateLayoutGadget(app->gadgets[OC_GID_ROOT], app->window, NULL,
                (Object)app->gadgets[OC_GID_INPUT]);
        break;
    case OC_GID_ABORT:
        abort_pressed(app);
        break;
    case OC_GID_NODE_LED:
        node_led_click(app);
        break;
    case OC_GID_TREE:
        tree_released(app);
        break;
    case OC_GID_VIEW:
        show_view(app, oc_sa_other_view(app->nav.view));
        focus_composer(app);
        break;
    case OC_GID_ADD:
        if (app->nav.view == APP_VIEW_ACTIVE) start_create(app, "");
        focus_composer(app);
        break;
    case OC_GID_REMOVE:
        remove_pressed(app);
        break;
    case OC_GID_RENAME:
        rename_current(app);
        break;
    case OC_GID_SEARCH:
        search_changed(app);
        break;
    case OC_GID_CLEAR:
        oc_ct_reset_history(&app->contents);
        oc_ct_local_set(&app->contents, OC_APP_TITLE "\n" OC_APP_NAME_VERSION "\n\n");
        oc_ct_live_forget(&app->contents);
        show_transcript(app);
        break;
    }
}

/* Window and AppWindow signals: every pending window message, then the
 * modal context menu, the view and the identity. Returns 1 to quit. */
static int handle_window_input(app_state *app)
{
    ULONG result;
    UWORD code;
    int quit;
    int x;
    int y;
    quit = 0;
    while ((result = RA_HandleInput(app->window_object, &code)) != WMHI_LASTMSG) {
        switch (result & WMHI_CLASSMASK) {
        case WMHI_CLOSEWINDOW:
            quit = 1;
            break;
        case WMHI_ICONIFY:
            /* No iconify gadget on the own screen; never leave an
             * empty private screen behind. */
            if (app->display.own != NULL) break;
            if (RA_Iconify(app->window_object)) {
                app->window = NULL;
                oc_transcript_amiga_set_window(&app->transcript, NULL);
                oc_transcript_amiga_invalidate(&app->transcript);
            }
            break;
        case WMHI_UNICONIFY:
            window_uniconified(app);
            break;
        case WMHI_NEWSIZE:
            oc_tv_follow_relayout(&app->scroll);
            /* The render hook reports the new box before the
             * transcript is drawn directly again. */
            oc_transcript_amiga_invalidate(&app->transcript);
            break;
        case WMHI_MENUPICK:
            if (handle_menu_pick(app, code)) quit = 1;
            break;
        case WMHI_GADGETUP:
            handle_gadget_up(app, result & WMHI_GADGETMASK);
            break;
        }
    }
    /* After every gadget event: the popup is modal. */
    if (oc_sa_nav_take_context(&app->nav, &x, &y)) open_context_menu(app, x, y);
    track_view(app, 1);
    if (app->need_identity && app->entropy_open && !app->identity_failed)
        try_create_identity(app);
    return quit;
}

/* The window's event loop, until Close, Quit, CTRL-C or a worker quit. */
static void run_event_loop(app_state *app, ULONG window_signal)
{
    ULONG worker_signal;
    ULONG app_signal;
    ULONG timer_signal;
    ULONG led_signal;
    int done;
    worker_signal = 1UL << app->worker_port->mp_SigBit;
    app_signal = 1UL << app->app_port->mp_SigBit;
    timer_signal = oc_chat_timer_amiga_sigmask(&app->timer);
    led_signal = oc_node_led_sigmask(&app->node_led);
    done = 0;
    while (!done) {
        ULONG signals;
        ULONG prefs_signal;
        prefs_signal = (ULONG)oc_prefs_sigmask(&app->prefs);
        signals = Wait(window_signal | worker_signal | app_signal | timer_signal |
            led_signal | prefs_signal | SIGBREAKF_CTRL_C);
        if (prefs_signal != 0UL && (signals & prefs_signal))
            handle_prefs_action(app, oc_prefs_handle(&app->prefs));
        if (signals & timer_signal) {
            window_timer_fired(app);
            /* A retry delay for an unwritten message may have ended. */
            pump_work(app);
            track_view(app, 0);
        }
        if (signals & worker_signal) {
            oc_amiga_worker_dispatch(app->worker_port);
            /* Deferred work: switch, refresh, aborts, outbox, roster page. */
            pump_work(app);
            /* Content changed without input; settle the view now. */
            track_view(app, 0);
            if (app->want_quit) done = 1;
        }
        if (signals & (window_signal | app_signal)) {
            if (handle_window_input(app)) done = 1;
        }
        if (led_signal != 0UL && (signals & led_signal)) {
            if (oc_node_led_timer_due(&app->node_led)) node_led_update(app);
        }
        if (signals & SIGBREAKF_CTRL_C) done = 1;
        /* Before the geometry: rows drawn too small are redrawn first. */
        tree_height_check(app);
        sidebar_geometry_tick(app);
        /* Idle: the session follows the conversation live until the next job. */
        if (!done) maybe_start_idle_session(app);
        /* Without timer.device the LED follows every other wakeup. */
        if (!oc_node_led_has_timer(&app->node_led)) node_led_update(app);
    }
}

/* Exit: stop the worker and keep what the user had. */
static void finish_session(app_state *app)
{
    /* The same wait as stop_session; the session's life no longer matters. */
    oc_chat_amiga_stop(&app->worker, app->worker_port);
    save_last_chat(app);
    save_composer_draft(app);
    oc_chat_timer_amiga_cancel(&app->timer);
    oc_node_led_cancel_timer(&app->node_led);
    oc_prefs_close(&app->prefs);
}

/* Remember the window box like the macOS app, without asking. It is the
 * Workbench box only: the own screen's full-screen window never replaces
 * it (oc_app_window_box_save). */
static void remember_window_box(app_state *app)
{
    oc_app_window_box saved;
    oc_app_window_box current;
    if (app->window == NULL) return;
    saved.left = app->settings.win_left;
    saved.top = app->settings.win_top;
    saved.width = app->settings.win_width;
    saved.height = app->settings.win_height;
    current.left = (long)app->window->LeftEdge;
    current.top = (long)app->window->TopEdge;
    current.width = (unsigned long)app->window->Width;
    current.height = (unsigned long)app->window->Height;
    if (!oc_app_window_box_save(app->settings.remember_window, 1,
            app->display.own != NULL, app->settings_found, &saved, &current))
        return;
    app->settings.win_left = current.left;
    app->settings.win_top = current.top;
    app->settings.win_width = current.width;
    app->settings.win_height = current.height;
    (void)oc_config_amiga_save(&app->settings, 1);
}

/* Exit: logs, the window, all chat memory, pens, and the screen. */
static void release_window(app_state *app)
{
    oc_app_proof_amiga_close(&app->proof);
    DisposeObject(app->window_object);
    app->window_object = NULL;
    /* The nodes are free once the list gadget is gone. */
    oc_sidebar_amiga_dispose(&app->sidebar);
    release_page(app);
    oc_ct_free(&app->contents);
    oc_live_free(&app->live);
    /* Pens belong to the screen's ColorMap: release them before it goes;
     * the window (and the prefs window) are already closed. The transcript
     * also frees its text and wrap cache. */
    oc_transcript_amiga_dispose(&app->transcript);
    oc_node_led_release_pens(&app->node_led);
    oc_chat_screen_amiga_release(&app->display, &app->proof);
}

/* The chat window's life: start-up phases in order, the event loop, exit.
 * Early returns leave the cleanup of opened ports and timers to main(). */
static int run(app_state *app, int argc, char **argv)
{
    ULONG window_signal;
    BPTR program_dir;
    int settings_invalid;
    int draft_matches;
    oc_app_config_defaults(&app->turn.config);
    oc_app_proof_amiga_init(&app->proof, &app->options.paths);
    oc_chat_amiga_files_init();
    oc_sidebar_amiga_init(&app->sidebar);
    oc_sa_nav_init(&app->nav);
    program_dir = startup_program_dir(argc, argv);
    settings_invalid = load_configuration(app, argc, argv);
    write_startup_stage(app, "arguments");
    if (!resolve_worker_paths(&app->turn.config, program_dir)) return 30;
    resolve_node_paths(app, program_dir);
    write_startup_stage(app, "paths");
    select_gateway_paths(app);
    draft_matches = restore_last_chat(app);
    if (!reaction_classes_open()) return 30;
    write_startup_stage(app, "libraries");
    init_view_state(app, settings_invalid);
    if (!open_event_sources(app)) return 20;
    init_chat_state(app);
    if (!open_start_window(app)) return 20;
    screen_log_window(app);
    announce_window_open(app);
    GetAttr(WINDOW_SigMask, app->window_object, &window_signal);
    write_window_open_marker(app);
    prepare_window(app, draft_matches);
    start_initial_activity(app);
    run_event_loop(app, window_signal);
    finish_session(app);
    remember_window_box(app);
    release_window(app);
    return 0;
}

int main(int argc, char **argv)
{
    app_state *app;
    int rc;
    if (argc < 0 || argv == NULL) return 20;
    IntuitionBase = (struct IntuitionBase *)OpenLibrary("intuition.library", 39UL);
    GfxBase = (struct GfxBase *)OpenLibrary("graphics.library", 39UL);
    IconBase = OpenLibrary("icon.library", 39UL);
    UtilityBase = OpenLibrary("utility.library", 39UL);
    /* The state holds the roster and session tree, so it never lives on the stack. */
    app = (app_state *)AllocVec((ULONG)sizeof(*app), MEMF_PUBLIC | MEMF_CLEAR);
    if (IntuitionBase == NULL || GfxBase == NULL || IconBase == NULL ||
            UtilityBase == NULL || app == NULL) rc = 30;
    else {
        /* English is built in; a catalog for a preferred language replaces
         * what it has. Nothing here changes any locale setting. */
        app->locale_strings = oc_text_amiga_open();
        oc_chat_window_amiga_menu_init(&app->menu);
        rc = run(app, argc, argv);
    }
    if (app != NULL) {
        if (app->worker_port != NULL) DeleteMsgPort(app->worker_port);
        if (app->app_port != NULL) DeleteMsgPort(app->app_port);
        oc_chat_timer_amiga_close(&app->timer);
        oc_node_led_close_timer(&app->node_led);
        if (app->entropy_open) oc_entropy_amiga_dispose(&app->entropy);
        memset(app, 0, sizeof(*app));
        FreeVec(app);
    }
    oc_text_amiga_close();
    if (IconBase != NULL) CloseLibrary(IconBase);
    if (UtilityBase != NULL) CloseLibrary(UtilityBase);
    if (GfxBase != NULL) CloseLibrary((struct Library *)GfxBase);
    if (IntuitionBase != NULL) CloseLibrary((struct Library *)IntuitionBase);
    return rc;
}
