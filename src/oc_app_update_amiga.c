#include <string.h>

#include <dos/dos.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include "openclaw/oc_app_update_amiga.h"
#include "openclaw/oc_update_online_amiga.h"
#include "openclaw/oc_update_req_amiga.h"
#include "openclaw/oc_text.h"
#include "openclaw/oc_update_keys.h"
#include "openclaw/oc_update_net.h"
#include "openclaw/oc_version.h"

#ifndef OC_APP_BUILD
#define OC_APP_BUILD 0
#endif

struct oc_app_update {
    int ready;
    oc_app_update_host host;
    oc_update_amiga job;
    oc_update_req req;
    oc_update_prefs prefs;
    oc_update_version running;
    char install_dir[OC_UPDATE_PATH_MAX];
    char arguments[512];
    const char *log_path;
    /* The verified offer the window shows (copy). */
    oc_update_offer offer;
    int offer_valid;
    int manual;
    int quit;
    unsigned int shown_step;
    unsigned long shown_bytes;
    struct MsgPort *restart_port;
    /* 1.0.20 (B-W3): an installed update waits here for its restart. */
    oc_update_restart_gate restart;
    /* #128 1.0.25+4: what starts once a released hold has ended. */
    int pending;
    int pending_manual;
};

enum { PENDING_NONE = 0, PENDING_CHECK = 1, PENDING_INSTALL = 2 };

static void release_port(oc_app_update *update);
static void restart_step(oc_app_update *update);
static void restart_now(oc_app_update *update);

static void oc_app_update_running(oc_update_version *version)
{
    if (!oc_update_version_parse(OC_APP_VERSION, version)) memset(version, 0, sizeof(*version));
    version->build = (unsigned int)OC_APP_BUILD;
}

/* --- proof log -------------------------------------------------------------- */

static void log_line(oc_app_update *update, const char *first, const char *second, const char *third)
{
    BPTR file;
    if (update->log_path == NULL || update->log_path[0] == '\0') return;
    file = Open((CONST_STRPTR)update->log_path, MODE_READWRITE);
    if (file == 0) return;
    (void)Seek(file, 0L, OFFSET_END);
    FPuts(file, (CONST_STRPTR)first);
    if (second != NULL) { FPuts(file, (CONST_STRPTR)" "); FPuts(file, (CONST_STRPTR)second); }
    if (third != NULL) { FPuts(file, (CONST_STRPTR)" "); FPuts(file, (CONST_STRPTR)third); }
    FPuts(file, (CONST_STRPTR)"\n");
    Close(file);
}

static void log_number(oc_app_update *update, const char *what, unsigned long value, const char *rest)
{
    char number[12];
    log_line(update, what, oc_text_number(number, value), rest);
}

/* "<log>.geo", replaced by rename (the proof reads it while it changes). */
static void log_geometry(oc_app_update *update)
{
    char text[1024];
    char path[OC_UPDATE_PATH_MAX];
    char temp[OC_UPDATE_PATH_MAX];
    BPTR file;
    size_t n;
    if (update->log_path == NULL || update->log_path[0] == '\0') return;
    if (!oc_update_req_geometry(&update->req, text, sizeof(text))) text[0] = '\0';
    n = strlen(update->log_path);
    if (n + 9U >= sizeof(path)) return;
    strcpy(path, update->log_path);
    strcat(path, ".geo");
    strcpy(temp, update->log_path);
    strcat(temp, ".geo.tmp");
    file = Open((CONST_STRPTR)temp, MODE_NEWFILE);
    if (file == 0) return;
    (void)Write(file, text, (LONG)strlen(text));
    Close(file);
    (void)DeleteFile((CONST_STRPTR)path);
    (void)Rename((CONST_STRPTR)temp, (CONST_STRPTR)path);
}

/* --- helpers --------------------------------------------------------------- */

static void status(oc_app_update *update, const char *text)
{
    if (update->host.status != NULL) update->host.status(update->host.user, text);
}

static struct Screen *screen_of(oc_app_update *update, int *custom)
{
    *custom = 0;
    return update->host.screen != NULL ? update->host.screen(update->host.user, custom) : NULL;
}

static void version_line(char *out, size_t capacity, const oc_update_version *version)
{
    char plain[OC_UPDATE_VERSION_TEXT];
    char build[12];
    (void)oc_update_version_format(version, 0, plain, sizeof(plain));
    if (version->build == 0U) {
        strncpy(out, plain, capacity - 1U);
        out[capacity - 1U] = '\0';
    } else {
        (void)oc_text_format(out, capacity, MSG_UPDATE_VERSION_BUILD, plain, oc_text_number(build, version->build));
    }
}

static unsigned long error_text(oc_update_amiga_error error)
{
    switch (error) {
    case OC_UPDATE_AMIGA_NO_KEY: return MSG_UPDATE_ERR_NO_KEY;
    case OC_UPDATE_AMIGA_SOURCE: return MSG_UPDATE_ERR_SOURCE;
    case OC_UPDATE_AMIGA_TIMEOUT: return MSG_UPDATE_ERR_TIMEOUT;
    case OC_UPDATE_AMIGA_HTTP: return MSG_UPDATE_ERR_HTTP;
    case OC_UPDATE_AMIGA_TLS: return MSG_UPDATE_ERR_TLS;
    case OC_UPDATE_AMIGA_MANIFEST: return MSG_UPDATE_ERR_MANIFEST;
    case OC_UPDATE_AMIGA_NO_LHA: return MSG_UPDATE_ERR_NO_LHA;
    case OC_UPDATE_AMIGA_SPACE: return MSG_UPDATE_ERR_SPACE;
    case OC_UPDATE_AMIGA_ARCHIVE: return MSG_UPDATE_ERR_ARCHIVE;
    case OC_UPDATE_AMIGA_EXTRACT: return MSG_UPDATE_ERR_EXTRACT;
    case OC_UPDATE_AMIGA_FILES: return MSG_UPDATE_ERR_FILES;
    case OC_UPDATE_AMIGA_SWAP: return MSG_UPDATE_ERR_SWAP;
    case OC_UPDATE_AMIGA_ROLLBACK: return MSG_UPDATE_ROLLBACK_FAILED;
    case OC_UPDATE_AMIGA_BUSY: return MSG_UPDATE_ERR_BUSY;
    case OC_UPDATE_AMIGA_CANCELLED: return MSG_UPDATE_ERR_CANCELLED;
    case OC_UPDATE_AMIGA_MEMORY: return MSG_UPDATE_ERR_MEMORY;
    default: return MSG_UPDATE_ERR_NETWORK;
    }
}

static const char *error_name(oc_update_amiga_error error)
{
    static const char *const names[] = {
        "OK", "NO_KEY", "SOURCE", "NETWORK", "TIMEOUT", "HTTP", "TLS", "MANIFEST", "NO_LHA", "SPACE",
        "ARCHIVE", "EXTRACT", "FILES", "SWAP", "ROLLBACK", "BUSY", "CANCELLED", "MEMORY"
    };
    return (unsigned int)error < sizeof(names) / sizeof(names[0]) ? names[error] : "?";
}

static void open_info(oc_app_update *update, const char *first, const char *second)
{
    struct Screen *screen;
    int custom;
    oc_update_req_close(&update->req);
    screen = screen_of(update, &custom);
    if (screen == NULL || !oc_update_req_open_info(&update->req, screen, custom, first, second)) {
        status(update, first);
        return;
    }
    log_line(update, "WINDOW", "info", NULL);
    log_geometry(update);
}

/* --- start ---------------------------------------------------------------- */

oc_app_update *oc_app_update_new(const oc_app_update_host *host, const char *install_dir,
    const char *arguments, const char *log_path)
{
    oc_app_update *update;
    update = (oc_app_update *)AllocVec((ULONG)sizeof(*update), MEMF_ANY | MEMF_CLEAR);
    if (update == NULL) return NULL;
    update->host = *host;
    oc_app_update_running(&update->running);
    oc_update_req_init(&update->req);
    oc_update_amiga_load_prefs(&update->prefs);
    update->log_path = log_path;
    if (install_dir != NULL && strlen(install_dir) < sizeof(update->install_dir))
        strcpy(update->install_dir, install_dir);
    if (arguments != NULL && strlen(arguments) < sizeof(update->arguments)) strcpy(update->arguments, arguments);
    update->ready = update->install_dir[0] != '\0' && oc_update_amiga_open(&update->job);
    return update;
}

/* #128 1.0.25+4: the held connections go unless the offer is on the
 * screen (Later, Ignore, its window closed, Options, an info, a failed
 * open): the worker closes them in its own task; nothing waits. */
static void hold_follow(oc_app_update *update)
{
    if (!update->ready || !oc_update_amiga_holding(&update->job) || update->req.kind == OC_UPDATE_REQ_OFFER) return;
    oc_update_amiga_release(&update->job);
    log_line(update, "HOLD", "released", NULL);
}

static void start_check(oc_app_update *update, int manual)
{
    if (!update->ready) return;
    if (!oc_update_amiga_idle(&update->job)) {
        if (update->job.holding) {
            /* A held offer: let it go, check fresh once it has ended. */
            if (oc_update_amiga_holding(&update->job)) {
                oc_update_amiga_release(&update->job);
                log_line(update, "HOLD", "released", "check");
            }
            update->pending = PENDING_CHECK;
            update->pending_manual = manual;
            update->offer_valid = 0;
        }
        if (manual) status(update, oc_text(MSG_UPDATE_CHECKING));
        return;
    }
    update->manual = manual;
    update->offer_valid = 0;
    if (!oc_update_amiga_start_check(&update->job, &update->prefs, &update->running, update->install_dir, manual)) {
        if (manual) status(update, oc_text(MSG_UPDATE_ERR_MEMORY));
        return;
    }
    log_line(update, "CHECK", manual ? "manual" : "auto", oc_update_source_name(update->prefs.source));
    if (manual) status(update, oc_text(MSG_UPDATE_CHECKING));
}

void oc_app_update_start(oc_app_update *update)
{
    oc_update_amiga_startup startup;
    char version[64];
    char text[256];
    unsigned long today;
    if (!update->ready) {
        log_line(update, "READY", "0", NULL);
        return;
    }
    {
        char running[32];
        (void)oc_update_version_format(&update->running, 1, running, sizeof(running));
        log_line(update, "START", running, oc_update_is_test_build() ? "test" : "release");
    }
    /* The restart record first: offline, before anything else. */
    oc_update_amiga_startup_run(update->install_dir, &update->running, &startup);
    switch (startup.action) {
    case OC_UPDATE_STARTUP_CONFIRM:
        version_line(version, sizeof(version), &update->running);
        (void)oc_text_format(text, sizeof(text), MSG_UPDATE_CONFIRMED, version, NULL);
        status(update, text);
        log_line(update, "RECORD", "confirmed", NULL);
        /* One plain line, the version and build; OK. */
        open_info(update, text, NULL);
        break;
    case OC_UPDATE_STARTUP_ROLLBACK:
        version_line(version, sizeof(version), &startup.info.previous);
        if (startup.rollback_ok) (void)oc_text_format(text, sizeof(text), MSG_UPDATE_ROLLED_BACK, version, NULL);
        else strncpy(text, oc_text(MSG_UPDATE_ROLLBACK_FAILED), sizeof(text) - 1U);
        status(update, text);
        log_line(update, "RECORD", startup.rollback_ok ? "rolledback" : "rollbackfailed", NULL);
        open_info(update, text, NULL);
        break;
    case OC_UPDATE_STARTUP_LEAVE:
        log_line(update, "RECORD", "left", NULL);
        break;
    default:
        break;
    }
    if (startup.result_found) {
        /* The watchdog's note (its own words, ASCII) under the headline
         * its tag asks for (review3 #5): undone, undoing failed, or not
         * undone; superseded when this start decided the record itself. */
        log_line(update, "RESULT", startup.result, NULL);
        switch (oc_update_note_headline(startup.result, startup.action)) {
        case OC_UPDATE_NOTE_UNDONE:
            version_line(version, sizeof(version), &update->running);
            (void)oc_text_format(text, sizeof(text), MSG_UPDATE_ROLLED_BACK, version, NULL);
            open_info(update, text, startup.result);
            break;
        case OC_UPDATE_NOTE_UNDO_FAILED:
            open_info(update, oc_text(MSG_UPDATE_ROLLBACK_FAILED), startup.result);
            break;
        case OC_UPDATE_NOTE_NOT_UNDONE:
            open_info(update, oc_text(MSG_UPDATE_NOT_UNDONE), startup.result);
            break;
        default:
            break;
        }
    }
    today = oc_update_amiga_today();
    {
        oc_update_trust trust;
        oc_update_trust_get(&trust);
        /* Without a key nothing can ever be offered: no automatic check,
         * no status line at every start (the menu item says why). */
        if (!trust.present) {
            log_line(update, "SCHEDULE", oc_update_schedule_name(update->prefs.schedule), "nokey");
            return;
        }
    }
    if (startup.action == OC_UPDATE_STARTUP_NONE && !startup.result_found &&
        oc_update_check_due(&update->prefs, today))
        start_check(update, 0);
    else
        log_line(update, "SCHEDULE", oc_update_schedule_name(update->prefs.schedule), "notdue");
}

/* --- results ---------------------------------------------------------------- */

static void open_offer(oc_app_update *update)
{
    struct Screen *screen;
    int custom;
    char version[32];
    oc_update_req_close(&update->req);
    screen = screen_of(update, &custom);
    if (screen == NULL || !oc_update_req_open_offer(&update->req, screen, custom, &update->offer, &update->running,
            update->prefs.source)) {
        status(update, oc_text(MSG_UPDATE_ERR_MEMORY));
        return;
    }
    (void)oc_update_version_format(&update->offer.version, 1, version, sizeof(version));
    log_line(update, "WINDOW", "offer", version);
    log_number(update, "OFFERSIZE", update->offer.archive_size, NULL);
    log_number(update, "OFFERNOTES", (unsigned long)update->offer.note_count, NULL);
    log_geometry(update);
}

static void check_done(oc_app_update *update, oc_update_amiga_work *work)
{
    char version[64];
    char text[256];
    char full[32];
    /* The check ran to its end: the schedule counts from today. */
    if (!update->manual || work->error == OC_UPDATE_AMIGA_OK) {
        update->prefs.last_set = 1;
        update->prefs.last_day = oc_update_amiga_today();
        (void)oc_update_amiga_save_prefs(&update->prefs);
    }
    if (work->error != OC_UPDATE_AMIGA_OK) {
        (void)oc_text_format(text, sizeof(text), MSG_UPDATE_CHECK_FAILED, oc_text(error_text(work->error)), NULL);
        log_line(update, "CHECKED", error_name(work->error), work->detail);
        status(update, text);
        if (update->manual) open_info(update, text, NULL);
        return;
    }
    (void)oc_update_version_format(&work->offer.version, 1, full, sizeof(full));
    if (work->verdict == OC_UPDATE_VERDICT_OFFER) {
        update->offer = work->offer;
        update->offer_valid = 1;
        log_line(update, "CHECKED", "OFFER", full);
        if (oc_update_amiga_holding(&update->job)) log_number(update, "HOLD", (unsigned long)work->timing.hold, NULL);
        open_offer(update);
        return;
    }
    version_line(version, sizeof(version), &update->running);
    if (work->verdict == OC_UPDATE_VERDICT_IGNORED) {
        log_line(update, "CHECKED", "IGNORED", full);
        (void)oc_text_format(text, sizeof(text), MSG_UPDATE_IGNORED_STATUS, full, NULL);
        status(update, text);
        return;
    }
    log_line(update, "CHECKED", "CURRENT", full);
    (void)oc_text_format(text, sizeof(text), MSG_UPDATE_CURRENT, version, NULL);
    status(update, text);
    if (update->manual) open_info(update, text, NULL);
}

static void install_done(oc_app_update *update, oc_update_amiga_work *work)
{
    char text[256];
    oc_update_req_close(&update->req);
    if (work->error != OC_UPDATE_AMIGA_OK) {
        (void)oc_text_format(text, sizeof(text), MSG_UPDATE_INSTALL_FAILED, oc_text(error_text(work->error)), NULL);
        log_line(update, "INSTALLED", error_name(work->error), work->detail);
        status(update, text);
        open_info(update, text, work->error == OC_UPDATE_AMIGA_ROLLBACK ? work->detail : NULL);
        return;
    }
    log_number(update, "DOWNLOADED", work->archive_bytes, work->stage_name);
    log_line(update, "INSTALLED", "OK", work->detail);
    /* 1.0.20 (B-W3): files attached during the download would be lost by
     * the restart, so it waits for them (oc_app_update_poll_quit). */
    oc_update_restart_gate_arm(&update->restart);
    restart_step(update);
}

static int would_lose_attachments(oc_app_update *update)
{
    return update->host.attachments != NULL && update->host.attachments(update->host.user);
}

/* The restart of an installed update, once nothing would be lost. */
static void restart_step(oc_app_update *update)
{
    if (!update->restart.due) return;
    switch (oc_update_restart_gate_step(&update->restart, would_lose_attachments(update))) {
    case OC_UPDATE_RESTART_HOLD_TELL:
        log_line(update, "RESTART", "held", "attachments");
        status(update, oc_text(MSG_UPDATE_DRAFT_ATTACHED));
        return;
    case OC_UPDATE_RESTART_GO:
        restart_now(update);
        return;
    default:
        return;
    }
}

static void restart_now(oc_app_update *update)
{
    /* The watchdog waits for this port to go: the very end of this process. */
    update->restart_port = CreateMsgPort();
    if (update->restart_port != NULL) {
        update->restart_port->mp_Node.ln_Name = (char *)OC_UPDATE_RESTART_PORT;
        update->restart_port->mp_Node.ln_Pri = 0;
        AddPort(update->restart_port);
    }
    if (!oc_update_amiga_start_watchdog(update->install_dir, update->arguments)) {
        /* The files are new, the record complete: the next start confirms. */
        log_line(update, "WATCHDOG", "failed", NULL);
        release_port(update);
        open_info(update, oc_text(MSG_UPDATE_ERR_RESTART), oc_text(MSG_UPDATE_RESTARTING));
        return;
    }
    log_line(update, "WATCHDOG", "started", NULL);
    status(update, oc_text(MSG_UPDATE_RESTARTING));
    update->quit = 1;
}

static void show_progress(oc_app_update *update)
{
    unsigned int step;
    unsigned long bytes;
    char text[OC_UPDATE_REQ_LINE];
    char done[12];
    char total[12];
    unsigned long message;
    if (update->req.kind != OC_UPDATE_REQ_PROGRESS) return;
    oc_update_amiga_progress(&update->job, &step, &bytes);
    if (step == update->shown_step && bytes == update->shown_bytes) return;
    if (step != update->shown_step) log_number(update, "STEP", (unsigned long)step, NULL);
    update->shown_step = step;
    update->shown_bytes = bytes;
    switch (step) {
    case OC_UPDATE_STEP_CONNECT: message = MSG_UPDATE_STEP_CONNECT; break;
    case OC_UPDATE_STEP_DOWNLOAD: message = MSG_UPDATE_STEP_DOWNLOAD; break;
    case OC_UPDATE_STEP_VERIFY: message = MSG_UPDATE_STEP_VERIFY; break;
    case OC_UPDATE_STEP_EXTRACT: message = MSG_UPDATE_STEP_EXTRACT; break;
    case OC_UPDATE_STEP_INSTALL: message = MSG_UPDATE_STEP_INSTALL; break;
    default: message = MSG_UPDATE_STEP_PREPARE; break;
    }
    if (message == MSG_UPDATE_STEP_DOWNLOAD)
        (void)oc_text_format(text, sizeof(text), message, oc_text_number(done, bytes / 1024UL),
            oc_text_number(total, (update->offer.archive_size + 1023UL) / 1024UL));
    else
        strncpy(text, oc_text(message), sizeof(text) - 1U), text[sizeof(text) - 1U] = '\0';
    oc_update_req_set_progress(&update->req, text, bytes, update->offer.archive_size);
    if (step == OC_UPDATE_STEP_DOWNLOAD) log_number(update, "PROGRESS", bytes, NULL);
}

/* --- the user's answers -------------------------------------------------------- */

static void begin_install(oc_app_update *update)
{
    struct Screen *screen;
    int custom;
    char version[64];
    if (!update->offer_valid) return;
    if (update->restart.due) {
        /* Installed already; only the restart waits. */
        status(update, oc_text(MSG_UPDATE_DRAFT_ATTACHED));
        return;
    }
    if (would_lose_attachments(update)) {
        /* Pictures and files live only in memory; the restart would lose them. */
        log_line(update, "CONSENT", "refused", "attachments");
        status(update, oc_text(MSG_UPDATE_DRAFT_ATTACHED));
        return;
    }
    oc_update_req_close(&update->req);
    if (oc_update_amiga_continue_install(&update->job, &update->prefs, &update->running, update->install_dir,
            &update->offer)) {
        /* #128 1.0.25+4: the same worker, on the connections it holds. */
        log_line(update, "CONSENT", "update", "held");
    } else if (update->job.holding) {
        /* The hold is just ending (or the source changed): fresh, once
         * the worker has closed everything. */
        oc_update_amiga_release(&update->job);
        update->pending = PENDING_INSTALL;
        log_line(update, "CONSENT", "update", "pending");
    } else if (!oc_update_amiga_start_install(&update->job, &update->prefs, &update->running, update->install_dir,
            &update->offer)) {
        status(update, oc_text(MSG_UPDATE_ERR_MEMORY));
        return;
    } else {
        log_line(update, "CONSENT", "update", NULL);
    }
    update->shown_step = 0U;
    update->shown_bytes = 0UL;
    version_line(version, sizeof(version), &update->offer.version);
    screen = screen_of(update, &custom);
    if (screen != NULL && oc_update_req_open_progress(&update->req, screen, custom, version)) {
        log_line(update, "WINDOW", "progress", NULL);
        log_geometry(update);
    }
}

static void options_answer(oc_app_update *update, oc_update_req_action action)
{
    oc_update_prefs edited;
    edited = update->prefs;
    if (action == OC_UPDATE_REQ_ACTION_RESET) {
        update->prefs.ignore_set = 0;
        memset(&update->prefs.ignore, 0, sizeof(update->prefs.ignore));
        (void)oc_update_amiga_save_prefs(&update->prefs);
        oc_update_req_options_reset_shown(&update->req);
        log_line(update, "OPTIONS", "reset", NULL);
        return;
    }
    if (action == OC_UPDATE_REQ_ACTION_CANCEL) {
        oc_update_req_close(&update->req);
        log_line(update, "OPTIONS", "cancel", NULL);
        return;
    }
    oc_update_req_read_options(&update->req, &edited);
    if (edited.url[0] != '\0') {
        oc_update_url url;
        if (!oc_update_url_parse(edited.url, &url)) {
            status(update, oc_text(MSG_UPDATE_INVALID_URL));
            log_line(update, "OPTIONS", "invalidurl", NULL);
            return;
        }
    }
    if (edited.drawer[0] != '\0' && !oc_update_drawer_valid(edited.drawer)) {
        status(update, oc_text(MSG_UPDATE_INVALID_DRAWER));
        log_line(update, "OPTIONS", "invaliddrawer", NULL);
        return;
    }
    update->prefs = edited;
    oc_update_req_close(&update->req);
    if (oc_update_amiga_save_prefs(&update->prefs)) {
        status(update, oc_text(MSG_UPDATE_OPTIONS_SAVED));
        log_line(update, "OPTIONS", "saved", oc_update_schedule_name(update->prefs.schedule));
    } else {
        status(update, oc_text(MSG_UPDATE_OPTIONS_NOT_SAVED));
        log_line(update, "OPTIONS", "notsaved", NULL);
    }
    if (action == OC_UPDATE_REQ_ACTION_CHECK_NOW) start_check(update, 1);
}

static void window_answer(oc_app_update *update, oc_update_req_action action)
{
    char full[32];
    char text[256];
    switch (update->req.kind) {
    case OC_UPDATE_REQ_OFFER:
        (void)oc_update_version_format(&update->offer.version, 1, full, sizeof(full));
        if (action == OC_UPDATE_REQ_ACTION_UPDATE) {
            begin_install(update);
        } else if (action == OC_UPDATE_REQ_ACTION_IGNORE) {
            update->prefs.ignore_set = 1;
            update->prefs.ignore = update->offer.version;
            (void)oc_update_amiga_save_prefs(&update->prefs);
            oc_update_req_close(&update->req);
            (void)oc_text_format(text, sizeof(text), MSG_UPDATE_IGNORED_STATUS, full, NULL);
            status(update, text);
            log_line(update, "CONSENT", "ignore", full);
        } else if (action == OC_UPDATE_REQ_ACTION_LATER) {
            oc_update_req_close(&update->req);
            (void)oc_text_format(text, sizeof(text), MSG_UPDATE_LATER_STATUS, full, NULL);
            status(update, text);
            log_line(update, "CONSENT", "later", full);
        }
        break;
    case OC_UPDATE_REQ_PROGRESS:
        if (action == OC_UPDATE_REQ_ACTION_CANCEL) {
            if (update->pending == PENDING_INSTALL) {
                /* Not started yet: nothing was fetched or changed. */
                update->pending = PENDING_NONE;
                (void)oc_text_format(text, sizeof(text), MSG_UPDATE_INSTALL_FAILED,
                    oc_text(MSG_UPDATE_ERR_CANCELLED), NULL);
                status(update, text);
                open_info(update, text, NULL);
            } else {
                oc_update_amiga_cancel(&update->job);
            }
            log_line(update, "CANCEL", NULL, NULL);
        }
        break;
    case OC_UPDATE_REQ_OPTIONS:
        if (action != OC_UPDATE_REQ_ACTION_NONE) options_answer(update, action);
        break;
    case OC_UPDATE_REQ_INFO:
        if (action != OC_UPDATE_REQ_ACTION_NONE) {
            oc_update_req_close(&update->req);
            log_line(update, "WINDOW", "closed", NULL);
        }
        break;
    default:
        break;
    }
}

/* --- loop --------------------------------------------------------------------- */

ULONG oc_app_update_sigmask(const oc_app_update *update)
{
    if (!update->ready) return 0UL;
    return oc_update_amiga_sigmask(&update->job) | oc_update_req_sigmask(&update->req);
}

/* #128 1.0.25+4: a check or an install asked for while a hold ended. */
static void run_pending(oc_app_update *update)
{
    int pending;
    if (update->pending == PENDING_NONE || !oc_update_amiga_idle(&update->job)) return;
    pending = update->pending;
    update->pending = PENDING_NONE;
    if (pending == PENDING_CHECK) {
        start_check(update, update->pending_manual);
        return;
    }
    if (!update->offer_valid || !oc_update_amiga_start_install(&update->job, &update->prefs, &update->running,
            update->install_dir, &update->offer)) {
        oc_update_req_close(&update->req);
        status(update, oc_text(MSG_UPDATE_ERR_MEMORY));
        return;
    }
    log_line(update, "CONSENT", "update", NULL);
}

void oc_app_update_handle(oc_app_update *update, ULONG signals)
{
    ULONG req_signal;
    if (!update->ready) return;
    req_signal = oc_update_req_sigmask(&update->req);
    if (req_signal != 0UL && (signals & req_signal)) window_answer(update, oc_update_req_handle(&update->req));
    if (signals & oc_update_amiga_sigmask(&update->job)) {
        if (oc_update_amiga_handle(&update->job)) {
            oc_update_amiga_work *work;
            work = oc_update_amiga_take(&update->job);
            if (work != NULL) {
                if (work->job == OC_UPDATE_AMIGA_CHECK) check_done(update, work);
                else install_done(update, work);
            }
        } else {
            show_progress(update);
        }
    }
    hold_follow(update);
    run_pending(update);
}

/* B-W9: a menu choice is never answered with nothing (oc_update_menu_gate). */
static int menu_allowed(oc_app_update *update, int is_check)
{
    switch (oc_update_menu_gate(update->ready, update->req.kind == OC_UPDATE_REQ_PROGRESS,
            update->restart.due, is_check)) {
    case OC_UPDATE_MENU_GO:
        return 1;
    case OC_UPDATE_MENU_UNAVAILABLE:
        log_line(update, "MENU", "unavailable", NULL);
        status(update, oc_text(MSG_UPDATE_UNAVAILABLE));
        return 0;
    case OC_UPDATE_MENU_RESTART_WAITS:
        /* 1.0.20 (B-W3): installed; the restart waits for the attachments. */
        status(update, oc_text(MSG_UPDATE_DRAFT_ATTACHED));
        return 0;
    default:
        /* The progress window is on the screen: it is the answer. */
        return 0;
    }
}

void oc_app_update_menu_check(oc_app_update *update)
{
    log_line(update, "MENU", "check", NULL);
    if (!menu_allowed(update, 1)) return;
    oc_update_req_close(&update->req);
    start_check(update, 1);
    hold_follow(update);
}

void oc_app_update_menu_options(oc_app_update *update)
{
    struct Screen *screen;
    int custom;
    log_line(update, "MENU", "options", NULL);
    if (!menu_allowed(update, 0)) return;
    oc_update_req_close(&update->req);
    screen = screen_of(update, &custom);
    if (screen != NULL && oc_update_req_open_options(&update->req, screen, custom, &update->prefs)) {
        log_line(update, "WINDOW", "options", NULL);
        log_geometry(update);
    } else {
        log_line(update, "WINDOW", "options-failed", NULL);
        status(update, oc_text(MSG_UPDATE_OPTIONS_FAILED));
    }
    hold_follow(update);
}

int oc_app_update_wants_quit(const oc_app_update *update)
{
    return update->quit;
}

int oc_app_update_poll_quit(oc_app_update *update)
{
    if (update == NULL) return 0;
    restart_step(update);
    return update->quit;
}

void oc_app_update_close(oc_app_update *update)
{
    oc_update_req_close(&update->req);
    if (update->ready) oc_update_amiga_close(&update->job);
    update->ready = 0;
}

static void release_port(oc_app_update *update)
{
    if (update->restart_port == NULL) return;
    RemPort(update->restart_port);
    update->restart_port->mp_Node.ln_Name = NULL;
    DeleteMsgPort(update->restart_port);
    update->restart_port = NULL;
}

void oc_app_update_free(oc_app_update *update)
{
    if (update == NULL) return;
    oc_app_update_close(update);
    release_port(update);
    FreeVec(update);
}
