#include "openclaw/oc_app_proof.h"
#include "openclaw/oc_history.h"
#include "openclaw/oc_popup.h"
#include "openclaw/oc_text.h"

void oc_app_proof_box_line(FILE *file, const oc_app_proof_box *box)
{
    fprintf(file, "%s %ld %ld %ld %ld\n", box->name, box->left, box->top, box->width,
        box->height);
}

void oc_app_proof_view_geometry(FILE *file, const oc_app_view_report *report)
{
    unsigned int i;
    fprintf(file, "view %lu %lu %lu %d %d\n", report->first, report->total, report->visible,
        report->older_loading, report->follow);
    oc_app_proof_box_line(file, &report->boxes[0]);
    oc_app_proof_box_line(file, &report->boxes[1]);
    if (report->has_font) fprintf(file, "transcriptfont %u 0 0 0\n", report->font_height);
    oc_app_proof_box_line(file, &report->boxes[2]);
    oc_app_proof_box_line(file, &report->boxes[3]);
    oc_app_proof_box_line(file, &report->boxes[4]);
    oc_app_proof_box_line(file, &report->boxes[5]);
    oc_app_proof_box_line(file, &report->boxes[6]);
    oc_app_proof_box_line(file, &report->boxes[7]);
    for (i = 8U; i < OC_APP_PROOF_VIEW_BOXES; i++)
        if (report->boxes[i].name != NULL) oc_app_proof_box_line(file, &report->boxes[i]);
    fprintf(file, "close %ld %ld 14 %ld\n", report->close_left, report->close_top,
        report->border_top);
    fprintf(file, "window %ld %ld %ld %ld\n", report->close_left, report->close_top,
        report->window_width, report->window_height);
    fprintf(file, "edits %lu %lu\n", report->edits, report->replacements);
    fprintf(file, "live %lu %lu\n", report->live_events, report->live_draws);
    fprintf(file, "paints %lu %lu\n", report->paints, report->lines);
    fprintf(file, "composer %lu %lu %lu %lu %lu\n", report->composer[0], report->composer[1],
        report->composer[2], report->composer[3], report->composer[4]);
    fprintf(file, "deferred %lu %lu\n", report->layouts, report->refreshes);
    fprintf(file, "status %lu\n", report->status_draws);
    fprintf(file, "statustext %s\n", report->status_text != NULL ? report->status_text : "");
    fprintf(file, "jobs %lu\n", report->jobs);
    if (report->pin) fprintf(file, "reply pin %lu", report->pin_line);
    else fputs("reply pin -", file);
    fprintf(file, " read %d news %d arrow %d\n", report->reading, report->news, report->arrow);
    if (report->arrow) oc_app_proof_box_line(file, &report->arrow_box);
}

void oc_app_proof_view_line(FILE *file, const char *reason, unsigned long first,
    unsigned long total, unsigned long visible, int follow)
{
    fprintf(file, "%s first=%lu total=%lu visible=%lu bottom=%d follow=%d\n", reason,
        first, total, visible, first == (total > visible ? total - visible : 0UL), follow);
}

static void top_row(FILE *file, const char *text, size_t length)
{
    size_t i;
    if (text == NULL) length = 0U;
    if (length > OC_APP_PROOF_TOP_BYTES) length = OC_APP_PROOF_TOP_BYTES;
    for (i = 0U; i < length; i++) {
        unsigned char byte;
        byte = (unsigned char)text[i];
        fputc(byte < 0x20U || byte == 0x7FU || byte == (unsigned char)'|' ? '.' : (int)byte, file);
    }
    fputc('|', file);
}

void oc_app_proof_view_top(FILE *file, const oc_app_view_report *report)
{
    fprintf(file, "top first=%lu hold=%d reply=%d |", report->first, report->hold,
        report->reply_open);
    top_row(file, report->top_text, report->top_length);
    top_row(file, report->next_text, report->next_length);
    fputc('\n', file);
}

void oc_app_proof_composer_trace_start(FILE *file, unsigned long tick, const char *app_version,
    unsigned int gadget_version, unsigned int gadget_revision, unsigned int font_height,
    long box_width, long box_height)
{
    fprintf(file, "%lu start app=%s gadget=%u.%u font=%u box=%ldx%ld\n", tick,
        app_version != NULL ? app_version : "", gadget_version, gadget_revision, font_height,
        box_width, box_height);
}

void oc_app_proof_composer_trace(FILE *file, unsigned long tick, const char *event,
    const unsigned long view[5], unsigned int present)
{
    static const char *const names[5] = { "x", "y", "first", "entries", "visible" };
    unsigned int i;
    fprintf(file, "%lu %s", tick, event);
    for (i = 0U; i < 5U; i++) {
        if ((present & (1U << i)) != 0U) fprintf(file, " %s=%lu", names[i], view[i]);
        else fprintf(file, " %s=-", names[i]);
    }
    fputc('\n', file);
}

void oc_app_proof_composer_trace_point(FILE *file, unsigned long tick, const char *event,
    long x, long y)
{
    fprintf(file, "%lu %s %ld %ld\n", tick, event, x, y);
}

void oc_app_proof_composer_line(FILE *file, const unsigned long view[5], unsigned long layouts,
    unsigned long refreshes)
{
    fprintf(file, "composer x=%lu y=%lu first=%lu entries=%lu visible=%lu "
        "layouts=%lu refreshes=%lu\n",
        view[0], view[1], view[2], view[3], view[4], layouts, refreshes);
}

void oc_app_proof_sidebar_line(FILE *file, const char *what, const char *detail,
    int archive_view, unsigned int active_count, unsigned int archive_count)
{
    fprintf(file, "%s %s view=%s active=%u archive=%u\n", what, detail,
        archive_view ? "archive" : "active", active_count, archive_count);
}

void oc_app_proof_sidebar_header(FILE *file, int built_view, long top, unsigned int rows,
    int popup_open)
{
    fprintf(file, "view %d %ld %u %d\n", built_view, top, rows, popup_open);
}

void oc_app_proof_popup_lines(FILE *file, long left, long top, long width, int line_height,
    unsigned int count)
{
    unsigned int i;
    for (i = 0U; i < count; i++)
        fprintf(file, "popup%u %ld %ld %ld %d\n", i, left + 4L,
            top + (long)oc_popup_item_top(line_height, i), width - 8L, line_height);
}

void oc_app_proof_roster(FILE *file, const oc_session_roster *roster)
{
    unsigned int i;
    fprintf(file, "ROSTER count=%u extra=%u more=%d next=%lu total=%lu\n",
        roster->count, roster->extra, roster->more, roster->next, roster->total);
    for (i = 0U; i < roster->count; i++) fprintf(file, "%s\n", roster->entries[i].key);
}

void oc_app_proof_unread(FILE *file, const oc_chat_unread *unread, unsigned long reports)
{
    unsigned int i;
    fprintf(file, "UNREAD count=%u marked=%lu cleared=%lu evicted=%lu reports=%lu\n",
        unread->count, unread->marked, unread->cleared, unread->evicted, reports);
    for (i = 0U; i < unread->count; i++)
        fprintf(file, "%lu %s\n", unread->entries[i].seq, unread->entries[i].key);
}

void oc_app_proof_activity(FILE *file, const oc_app_activity_report *report)
{
    const oc_chat_activity *activity;
    const oc_chat_title *titles;
    unsigned int i;
    activity = report->activity;
    titles = report->titles;
    fprintf(file, "ACTIVITY facts=%u rows=%u started=%lu finished=%lu expired=%lu "
        "dropped=%lu evicted=%lu ignored=%lu reports=%lu redraws=%lu checks=%lu "
        "check_failed=%lu\n",
        oc_chat_activity_count(activity), report->symbol_rows,
        activity->started, activity->finished, activity->expired,
        activity->dropped, activity->evicted, activity->ignored,
        report->reports, report->redraws, activity->checks, report->check_failed);
    fprintf(file, "TITLE watches=%u armed=%lu checked=%lu named=%lu given_up=%lu updates=%lu\n",
        oc_chat_title_count(titles), titles->armed, titles->checked, titles->named,
        titles->given_up, report->title_updates);
    for (i = 0U; i < titles->count; i++)
        fprintf(file, "watch %s %u\n", titles->watches[i].key, titles->watches[i].checks);
    fprintf(file, "open-title %s\n", report->open_title != NULL ? report->open_title : "");
    for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
        if (activity->runs[i].used)
            fprintf(file, "fact %s %s\n", activity->runs[i].key,
                activity->runs[i].run[0] != '\0' ? activity->runs[i].run : "-");
    }
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        if (report->outbox->entries[i].state == OC_CHAT_OUTBOX_WAITING)
            fprintf(file, "own %s %s\n", report->outbox->entries[i].session_key,
                report->outbox->entries[i].run_id);
    }
}

void oc_app_proof_result(FILE *file, int completed, int created, const char *session_key,
    const char *page_text, const char *response, const char *error)
{
    if (completed) {
        fputs("CHAT_OK\n", file);
        if (created) {
            fputs("SESSION ", file);
            fputs(session_key != NULL ? session_key : "", file);
        } else if (page_text != NULL) {
            fputs(page_text, file);
        } else {
            fputs(response != NULL ? response : "", file);
        }
        fputc('\n', file);
    } else {
        fputs("CHAT_FAILED\n", file);
        fputs(error != NULL ? error : "", file);
        fputc('\n', file);
    }
}

void oc_app_proof_reply(FILE *file, int ok, const char *text)
{
    fputs(ok ? "CHAT_OK\n" : "CHAT_FAILED\n", file);
    fputs(text != NULL ? text : "", file);
    fputc('\n', file);
}

void oc_app_proof_text(FILE *file, const char *header, const char *text)
{
    fputs(header, file);
    fputc('\n', file);
    if (text != NULL && text[0] != '\0') {
        fputs(text, file);
        fputc('\n', file);
    }
}

void oc_app_proof_link(FILE *file, const char *what, unsigned long value,
    const oc_app_link_counts *counts)
{
    fprintf(file, "%s job=%d value=%lu auth=%lu drops=%lu requests=%lu commands=%lu\n",
        what, counts->job, value, counts->authentications, counts->drops, counts->requests,
        counts->commands);
}

void oc_app_proof_paged(FILE *file, const oc_chat_transcript *contents, const char *shown)
{
    fprintf(file, "HISTORY_COMPLETE pages=%u items=%lu bytes=%lu oldest=%lu newest=%lu\n",
        contents->history.pages, (unsigned long)contents->history.count,
        (unsigned long)oc_history_text_bytes(&contents->history),
        contents->history.oldest_seq, contents->history.newest_seq);
    fputs(shown != NULL ? shown : "", file);
}

void oc_app_proof_live(FILE *file, unsigned long merges, const oc_chat_transcript *contents,
    unsigned long gaps, unsigned long lost, const char *shown)
{
    fprintf(file, "LIVE_TAIL merges=%lu newest=%lu items=%lu gaps=%lu lost=%lu\n",
        merges, contents->history.newest_seq, (unsigned long)contents->history.count,
        gaps, lost);
    fputs(shown != NULL ? shown : "", file);
}

void oc_app_proof_locale(FILE *file, const oc_app_locale_report *report)
{
    fprintf(file, "LOCALE library=%d language=%s strings=%lu of=%lu\n",
        report->has_locale, report->language != NULL ? report->language : "builtin",
        report->strings, (unsigned long)OC_TEXT_COUNT);
    fprintf(file, "menu %s|%s|%s|%s\n", oc_text(MSG_MENU_PROJECT), oc_text(MSG_MENU_SETTINGS),
        oc_text(MSG_MENU_ABOUT), oc_text(MSG_MENU_QUIT));
    fprintf(file, "send %s\nready %s\nyou %s\nassistant %s\n", oc_text(MSG_BUTTON_SEND),
        oc_text(MSG_READY), oc_text(MSG_SPEAKER_USER), oc_text(MSG_SPEAKER_ASSISTANT));
    fprintf(file, "status %s\n", report->status != NULL ? report->status : "");
}

void oc_app_proof_screen_plan(FILE *file, const char *mode_text)
{
    if (mode_text == NULL) fputs("SCREEN_PLAN workbench\n", file);
    else fprintf(file, "SCREEN_PLAN custom mode=%s\n", mode_text);
}

void oc_app_proof_screen_open(FILE *file, unsigned long width, unsigned long height,
    unsigned long depth, unsigned long display_id)
{
    fprintf(file, "SCREEN_OPEN %lux%lux%lu id=0x%08lX\n", width, height, depth, display_id);
}

void oc_app_proof_screen_fallback(FILE *file, int reason, long error)
{
    fprintf(file, "SCREEN_FALLBACK reason=%d error=%ld\n", reason, error);
}

void oc_app_proof_screen_window(FILE *file, const oc_app_window_report *report)
{
    fprintf(file, "WINDOW kind=%s box=%ld,%ld,%ld,%ld screen=%ldx%ldx%lu id=0x%08lX bar=%ld "
        "front=%d iconify=%d\n",
        report->custom ? "custom" : "workbench",
        report->left, report->top, report->width, report->height,
        report->screen_width, report->screen_height, report->depth, report->display_id,
        report->bar_height, report->front ? 1 : 0, report->custom ? 0 : 1);
}
