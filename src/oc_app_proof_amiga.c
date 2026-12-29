#include <string.h>

#include <dos/dos.h>
#include <proto/dos.h>

#include "openclaw/oc_app_proof_amiga.h"
#include "openclaw/oc_version.h"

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

void oc_app_proof_amiga_init(oc_app_proof_amiga *proof, const oc_app_proof_paths *paths)
{
    memset(proof, 0, sizeof(*proof));
    proof->paths = paths;
}

void oc_app_proof_amiga_close(oc_app_proof_amiga *proof)
{
    if (proof->scroll_log != NULL) fclose(proof->scroll_log);
    proof->scroll_log = NULL;
    if (proof->sidebar_log != NULL) {
        oc_chat_amiga_files_obtain();
        fclose(proof->sidebar_log);
        oc_chat_amiga_files_release();
    }
    proof->sidebar_log = NULL;
    if (proof->composer_log != NULL) {
        oc_chat_amiga_files_obtain();
        fclose(proof->composer_log);
        oc_chat_amiga_files_release();
    }
    proof->composer_log = NULL;
}

static unsigned long trace_tick(void)
{
    struct DateStamp now;
    DateStamp(&now);
    return ((unsigned long)now.ds_Days * 1440UL + (unsigned long)now.ds_Minute) * 3000UL +
        (unsigned long)now.ds_Tick;
}

int oc_app_proof_amiga_wants_composer_trace(const oc_app_proof_amiga *proof)
{
    return proof->paths != NULL && proof->paths->composer[0] != '\0' && !proof->composer_log_failed;
}

/* The trace file, opened at the first record; a file that cannot be
 * opened turns the trace off instead of being retried on every key. */
static FILE *composer_trace_file(oc_app_proof_amiga *proof)
{
    if (proof->composer_log == NULL && !proof->composer_log_failed) {
        proof->composer_log = fopen(proof->paths->composer, "wb");
        if (proof->composer_log == NULL) proof->composer_log_failed = 1;
    }
    return proof->composer_log;
}

void oc_app_proof_amiga_composer_trace_start(oc_app_proof_amiga *proof, unsigned int gadget_version,
    unsigned int gadget_revision, unsigned int font_height, long box_width, long box_height)
{
    FILE *file;
    if (!oc_app_proof_amiga_wants_composer_trace(proof)) return;
    oc_chat_amiga_files_obtain();
    file = composer_trace_file(proof);
    if (file != NULL) {
        oc_app_proof_composer_trace_start(file, trace_tick(), OC_APP_VERSION, gadget_version,
            gadget_revision, font_height, box_width, box_height);
        fflush(file);
    }
    oc_chat_amiga_files_release();
}

void oc_app_proof_amiga_composer_trace(oc_app_proof_amiga *proof, const char *event,
    const unsigned long view[5], unsigned int present)
{
    FILE *file;
    unsigned int i;
    if (!oc_app_proof_amiga_wants_composer_trace(proof)) return;
    if (strcmp(event, "look") == 0 && proof->composer_traced_valid &&
            memcmp(view, proof->composer_traced, sizeof(proof->composer_traced)) == 0)
        return;
    for (i = 0U; i < 5U; i++)
        if ((present & (1U << i)) != 0U) proof->composer_traced[i] = view[i];
    if (present == OC_APP_TRACE_ALL) proof->composer_traced_valid = 1;
    oc_chat_amiga_files_obtain();
    file = composer_trace_file(proof);
    if (file != NULL) {
        oc_app_proof_composer_trace(file, trace_tick(), event, view, present);
        fflush(file);
    }
    oc_chat_amiga_files_release();
}

void oc_app_proof_amiga_composer_trace_point(oc_app_proof_amiga *proof, const char *event,
    long x, long y)
{
    FILE *file;
    if (!oc_app_proof_amiga_wants_composer_trace(proof)) return;
    oc_chat_amiga_files_obtain();
    file = composer_trace_file(proof);
    if (file != NULL) {
        oc_app_proof_composer_trace_point(file, trace_tick(), event, x, y);
        fflush(file);
    }
    oc_chat_amiga_files_release();
}

/*
 * A proof reading the old file holds it open, so DeleteFile and Rename
 * fail; a stale file would stall the reader for good. The reader closes
 * it within a few ticks.
 */
static void replace_file(const char *temporary, const char *path)
{
    int attempt;
    for (attempt = 0; attempt < 25; attempt++) {
        (void)DeleteFile((CONST_STRPTR)path);
        if (Rename((CONST_STRPTR)temporary, (CONST_STRPTR)path)) break;
        Delay(2UL);
    }
}

/* path + suffix, cut so that the suffix always fits. */
static void with_suffix(char *output, size_t capacity, const char *path, const char *suffix)
{
    copy_text(output, capacity - strlen(suffix), path);
    strcat(output, suffix);
}

int oc_app_proof_amiga_wants_view(const oc_app_proof_amiga *proof)
{
    return proof->paths->scroll[0] != '\0';
}

void oc_app_proof_amiga_view(oc_app_proof_amiga *proof, const oc_app_view_report *report,
    const char *reason)
{
    FILE *marker;
    char geometry[OC_APP_PATH_CAPACITY + 8U];
    char temporary[OC_APP_PATH_CAPACITY + 8U];
    if (!oc_app_proof_amiga_wants_view(proof)) return;
    if (strcmp(reason, "history") == 0) proof->history_views++;
    with_suffix(geometry, OC_APP_PATH_CAPACITY + 4U, proof->paths->scroll, ".geo");
    with_suffix(temporary, OC_APP_PATH_CAPACITY + 4U, proof->paths->scroll, ".tmp");
    oc_chat_amiga_files_obtain();
    marker = fopen(temporary, "wb");
    if (marker != NULL) {
        oc_app_proof_view_geometry(marker, report);
        fprintf(marker, "historyviews %lu\n", proof->history_views);
        fclose(marker);
        replace_file(temporary, geometry);
    }
    if (proof->scroll_log == NULL) proof->scroll_log = fopen(proof->paths->scroll, "wb");
    if (proof->scroll_log != NULL) {
        oc_app_proof_view_line(proof->scroll_log, reason, report->first, report->total,
            report->visible, report->follow);
        oc_app_proof_view_top(proof->scroll_log, report);
        fflush(proof->scroll_log);
    }
    oc_chat_amiga_files_release();
}

void oc_app_proof_amiga_composer(oc_app_proof_amiga *proof, const unsigned long view[5],
    unsigned long layouts, unsigned long refreshes)
{
    if (!oc_app_proof_amiga_wants_view(proof)) return;
    if (memcmp(view, proof->composer_seen, sizeof(proof->composer_seen)) == 0) return;
    memcpy(proof->composer_seen, view, sizeof(proof->composer_seen));
    oc_chat_amiga_files_obtain();
    if (proof->scroll_log == NULL) proof->scroll_log = fopen(proof->paths->scroll, "wb");
    if (proof->scroll_log != NULL) {
        oc_app_proof_composer_line(proof->scroll_log, view, layouts, refreshes);
        fflush(proof->scroll_log);
    }
    oc_chat_amiga_files_release();
}

int oc_app_proof_amiga_wants_sidebar(const oc_app_proof_amiga *proof)
{
    return proof->paths->sidebar[0] != '\0';
}

void oc_app_proof_amiga_sidebar(oc_app_proof_amiga *proof, const char *what, const char *detail,
    int archive_view, unsigned int active_count, unsigned int archive_count)
{
    if (!oc_app_proof_amiga_wants_sidebar(proof)) return;
    if (proof->sidebar_log == NULL) {
        oc_chat_amiga_files_obtain();
        proof->sidebar_log = fopen(proof->paths->sidebar, "wb");
        oc_chat_amiga_files_release();
    }
    if (proof->sidebar_log == NULL) return;
    oc_app_proof_sidebar_line(proof->sidebar_log, what, detail, archive_view, active_count,
        archive_count);
    fflush(proof->sidebar_log);
}

void oc_app_proof_amiga_sidebar_geometry(oc_app_proof_amiga *proof, const oc_app_sidebar_report *report)
{
    FILE *marker;
    char path[OC_APP_PATH_CAPACITY + 8U];
    char temporary[OC_APP_PATH_CAPACITY + 8U];
    unsigned int i;
    int written;
    if (!oc_app_proof_amiga_wants_sidebar(proof)) return;
    written = 0;
    with_suffix(path, sizeof(path) - 4U, proof->paths->sidebar, ".geo");
    with_suffix(temporary, sizeof(temporary) - 4U, proof->paths->sidebar, ".gtm");
    oc_chat_amiga_files_obtain();
    marker = fopen(temporary, "wb");
    if (marker != NULL) {
        oc_app_proof_sidebar_header(marker, report->built_view, report->top, report->rows,
            report->popup != NULL);
        for (i = 0U; i < sizeof(report->boxes) / sizeof(report->boxes[0]); i++)
            oc_app_proof_box_line(marker, &report->boxes[i]);
        oc_sidebar_amiga_write_rows(report->sidebar, marker, report->window);
        if (report->popup != NULL)
            oc_app_proof_popup_lines(marker, (long)report->popup->LeftEdge,
                (long)report->popup->TopEdge, (long)report->popup->Width,
                report->popup_line, report->popup_count);
        fclose(marker);
        written = 1;
    }
    oc_chat_amiga_files_release();
    if (written) replace_file(temporary, path);
}

int oc_app_proof_amiga_sidebar_moved(oc_app_proof_amiga *proof, unsigned long signature)
{
    if (signature == proof->sidebar_signature) return 0;
    proof->sidebar_signature = signature;
    return 1;
}

/* Rewrites path with one record under the worker's stdio lock. */
static FILE *open_marker(const char *path, const char *mode)
{
    if (path[0] == '\0') return NULL;
    return fopen(path, mode);
}

void oc_app_proof_amiga_roster(oc_app_proof_amiga *proof, const oc_session_roster *roster)
{
    FILE *marker;
    if (proof->paths->roster[0] == '\0') return;
    oc_chat_amiga_files_obtain();
    marker = open_marker(proof->paths->roster, "wb");
    if (marker != NULL) {
        oc_app_proof_roster(marker, roster);
        fclose(marker);
    }
    oc_chat_amiga_files_release();
}

void oc_app_proof_amiga_unread(oc_app_proof_amiga *proof, const oc_chat_unread *unread,
    unsigned long reports)
{
    FILE *marker;
    if (proof->paths->unread[0] == '\0') return;
    oc_chat_amiga_files_obtain();
    marker = open_marker(proof->paths->unread, "wb");
    if (marker != NULL) {
        oc_app_proof_unread(marker, unread, reports);
        fclose(marker);
    }
    oc_chat_amiga_files_release();
}

void oc_app_proof_amiga_activity(oc_app_proof_amiga *proof, const oc_app_activity_report *report,
    oc_sidebar_amiga *sidebar)
{
    FILE *marker;
    if (proof->paths->activity[0] == '\0') return;
    oc_chat_amiga_files_obtain();
    marker = open_marker(proof->paths->activity, "wb");
    if (marker != NULL) {
        oc_app_proof_activity(marker, report);
        oc_sidebar_amiga_write_running(sidebar, marker);
        fclose(marker);
    }
    oc_chat_amiga_files_release();
}

void oc_app_proof_amiga_result(oc_app_proof_amiga *proof, int completed,
    const oc_chat_amiga_turn *turn)
{
    FILE *marker;
    if (proof->paths->result[0] == '\0') return;
    oc_chat_amiga_files_obtain();
    marker = open_marker(proof->paths->result, "wb");
    if (marker != NULL) {
        oc_app_proof_result(marker, completed, turn->job == OC_CHAT_AMIGA_JOB_CREATE,
            turn->config.session_key, turn->page_text, turn->response, turn->error);
        fclose(marker);
    }
    oc_chat_amiga_files_release();
}

void oc_app_proof_amiga_reply(oc_app_proof_amiga *proof, int ok, const char *text)
{
    FILE *marker;
    if (proof->paths->result[0] == '\0') return;
    oc_chat_amiga_files_obtain();
    marker = open_marker(proof->paths->result, "wb");
    if (marker != NULL) {
        oc_app_proof_reply(marker, ok, text);
        fclose(marker);
    }
    oc_chat_amiga_files_release();
}

void oc_app_proof_amiga_text_marker(const char *path, const char *header, const char *text)
{
    FILE *marker;
    oc_chat_amiga_files_obtain();
    marker = open_marker(path, "wb");
    if (marker != NULL) {
        oc_app_proof_text(marker, header, text);
        fclose(marker);
    }
    oc_chat_amiga_files_release();
}

void oc_app_proof_amiga_link(oc_app_proof_amiga *proof, const char *what, unsigned long value,
    const oc_chat_amiga_turn *turn)
{
    FILE *marker;
    oc_app_link_counts counts;
    if (proof->paths->link[0] == '\0') return;
    counts.job = (int)turn->job;
    counts.authentications = turn->link_authentications;
    counts.drops = turn->link_drops;
    counts.requests = turn->link_requests;
    counts.commands = turn->commands_done;
    oc_chat_amiga_files_obtain();
    marker = open_marker(proof->paths->link, "ab");
    if (marker != NULL) {
        oc_app_proof_link(marker, what, value, &counts);
        fclose(marker);
    }
    oc_chat_amiga_files_release();
}

void oc_app_proof_amiga_shot(oc_app_proof_amiga *proof, const char *line)
{
    FILE *marker;
    unsigned int attempt;
    if (proof->paths->shot[0] == '\0') return;
    oc_chat_amiga_files_obtain();
    /* A proof tool polls this file; while it has it open the append is
     * refused. A line must not get lost for that. */
    marker = NULL;
    for (attempt = 0U; marker == NULL && attempt < 10U; attempt++) {
        if (attempt != 0U) Delay(3L);
        marker = open_marker(proof->paths->shot, "ab");
    }
    if (marker != NULL) {
        fputs(line, marker);
        fputc('\n', marker);
        fclose(marker);
    }
    oc_chat_amiga_files_release();
}

void oc_app_proof_amiga_shot_geometry(oc_app_proof_amiga *proof, const char *text)
{
    FILE *marker;
    char geometry[OC_APP_PATH_CAPACITY + 8U];
    char temporary[OC_APP_PATH_CAPACITY + 8U];
    if (proof->paths->shot[0] == '\0' || text == NULL) return;
    with_suffix(geometry, OC_APP_PATH_CAPACITY + 4U, proof->paths->shot, ".geo");
    with_suffix(temporary, OC_APP_PATH_CAPACITY + 4U, proof->paths->shot, ".gtm");
    oc_chat_amiga_files_obtain();
    marker = fopen(temporary, "wb");
    if (marker != NULL) {
        fputs(text, marker);
        fclose(marker);
        replace_file(temporary, geometry);
    }
    oc_chat_amiga_files_release();
}

void oc_app_proof_amiga_shot_text(oc_app_proof_amiga *proof, const char *shown)
{
    char path[OC_APP_PATH_CAPACITY + 8];
    FILE *marker;
    if (proof->paths->shot[0] == '\0' || shown == NULL) return;
    strcpy(path, proof->paths->shot);
    strcat(path, ".text");
    oc_chat_amiga_files_obtain();
    marker = fopen(path, "wb");
    if (marker != NULL) {
        fputs(shown, marker);
        fclose(marker);
    }
    oc_chat_amiga_files_release();
}

int oc_app_proof_amiga_paged(oc_app_proof_amiga *proof, const oc_chat_transcript *contents,
    const char *shown)
{
    FILE *marker;
    int written;
    if (proof->paths->paged[0] == '\0' || !oc_ct_paged_complete(contents) || shown == NULL)
        return 0;
    written = 0;
    oc_chat_amiga_files_obtain();
    marker = fopen(proof->paths->paged, "wb");
    if (marker != NULL) {
        oc_app_proof_paged(marker, contents, shown);
        fclose(marker);
        written = 1;
    }
    oc_chat_amiga_files_release();
    return written;
}

void oc_app_proof_amiga_live(oc_app_proof_amiga *proof, unsigned long merges,
    const oc_chat_transcript *contents, const oc_chat_amiga_turn *turn, const char *shown)
{
    FILE *marker;
    if (proof->paths->live[0] == '\0' || shown == NULL) return;
    oc_chat_amiga_files_obtain();
    marker = fopen(proof->paths->live, "wb");
    if (marker != NULL) {
        oc_app_proof_live(marker, merges, contents, turn->live_gaps, turn->live_lost, shown);
        fclose(marker);
    }
    oc_chat_amiga_files_release();
}

void oc_app_proof_amiga_locale(oc_app_proof_amiga *proof, const oc_app_locale_report *report)
{
    FILE *marker;
    if (proof->paths->locale[0] == '\0') return;
    marker = fopen(proof->paths->locale, "wb");
    if (marker == NULL) return;
    oc_app_proof_locale(marker, report);
    fclose(marker);
}

void oc_app_proof_amiga_startup(oc_app_proof_amiga *proof, const char *stage)
{
    char path[OC_APP_PATH_CAPACITY + 16U];
    FILE *file;
    if (proof->paths->proof[0] == '\0') return;
    copy_text(path, sizeof(path), proof->paths->proof);
    if (strlen(path) + 8U >= sizeof(path)) return;
    strcat(path, ".startup");
    file = fopen(path, "wb");
    if (file == NULL) return;
    fputs(stage, file);
    fputc('\n', file);
    fclose(file);
}

void oc_app_proof_amiga_window_open(oc_app_proof_amiga *proof)
{
    FILE *marker;
    if (proof->paths->proof[0] == '\0') return;
    marker = fopen(proof->paths->proof, "wb");
    if (marker != NULL) {
        fputs("REACTION_WINDOW_OPEN\n", marker);
        fclose(marker);
    }
}

int oc_app_proof_amiga_wants_screen(const oc_app_proof_amiga *proof)
{
    return proof->paths->screen[0] != '\0';
}

FILE *oc_app_proof_amiga_screen_file(oc_app_proof_amiga *proof)
{
    FILE *file;
    if (!oc_app_proof_amiga_wants_screen(proof)) return NULL;
    file = fopen(proof->paths->screen, proof->screen_log_started ? "ab" : "wb");
    if (file != NULL) proof->screen_log_started = 1;
    return file;
}

void oc_app_proof_amiga_screen_line(oc_app_proof_amiga *proof, const char *line)
{
    FILE *file;
    file = oc_app_proof_amiga_screen_file(proof);
    if (file == NULL) return;
    fputs(line, file);
    fputc('\n', file);
    fclose(file);
}
