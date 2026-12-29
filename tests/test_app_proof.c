#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "openclaw/oc_app_proof.h"
#include "openclaw/oc_popup.h"
#include "openclaw/oc_text.h"

#include "oc_test_tmpfile.h"

/*
 * Characterization of the chat window's proof hook texts, as
 * log_view_locked, log_composer, sidebar_log_text, write_sidebar_geometry,
 * write_roster_marker, write_unread_marker, write_activity_marker,
 * write_result_marker, write_reply_marker, write_text_marker,
 * write_link_marker, write_paged_marker, write_live_marker,
 * write_locale_log and the screen log lines of src/openclaw_app.c wrote
 * them up to 0.9.18. The FS-UAE proofs parse exactly these lines, so every
 * field, its order and spacing is pinned.
 */

static unsigned int failures;
static unsigned int checks;

#define CHECK(condition) check((condition) != 0, #condition, __LINE__)

static void check(int ok, const char *text, int line)
{
    checks++;
    if (ok) return;
    failures++;
    printf("FAIL line %d: %s\n", line, text);
}

static char written[8192];

static FILE *start(void)
{
    FILE *file;
    file = oc_test_tmpfile();
    CHECK(file != NULL);
    return file;
}

/* Reads back what was written to file and closes it. */
static const char *finish(FILE *file)
{
    size_t used;
    written[0] = '\0';
    if (file == NULL) return written;
    rewind(file);
    used = fread(written, 1U, sizeof(written) - 1U, file);
    written[used] = '\0';
    fclose(file);
    return written;
}

static void expect(FILE *file, const char *expected, int line)
{
    const char *text;
    text = finish(file);
    check(strcmp(text, expected) == 0, expected, line);
    if (strcmp(text, expected) != 0) printf("  got:\n%s\n  want:\n%s\n", text, expected);
}

#define EXPECT(file, expected) expect(file, expected, __LINE__)

/* printf into a static buffer (C89 has no snprintf; sprintf is avoided). */
static const char *format(const char *pattern, ...)
{
    static char formatted[2048];
    va_list arguments;
    FILE *file;
    size_t used;
    formatted[0] = '\0';
    file = oc_test_tmpfile();
    if (file == NULL) return formatted;
    va_start(arguments, pattern);
    (void)vfprintf(file, pattern, arguments);
    va_end(arguments);
    rewind(file);
    used = fread(formatted, 1U, sizeof(formatted) - 1U, file);
    formatted[used] = '\0';
    fclose(file);
    return formatted;
}

static oc_app_proof_box box(const char *name, long left, long top, long width, long height)
{
    oc_app_proof_box result;
    result.name = name;
    result.left = left;
    result.top = top;
    result.width = width;
    result.height = height;
    return result;
}

static void test_view(void)
{
    oc_app_view_report report;
    FILE *file;
    memset(&report, 0, sizeof(report));
    report.first = 3UL;
    report.total = 40UL;
    report.visible = 10UL;
    report.older_loading = 1;
    report.follow = 0;
    report.boxes[0] = box("scroller", 700L, 30L, 16L, 300L);
    report.boxes[1] = box("transcript", 200L, 30L, 500L, 300L);
    report.boxes[2] = box("input", 200L, 350L, 500L, 62L);
    report.boxes[3] = box("nodeled", 200L, 420L, 18L, 14L);
    report.boxes[4] = box("send", 220L, 420L, 120L, 14L);
    report.boxes[5] = box("search", 10L, 30L, 180L, 14L);
    report.boxes[6] = box("shot", 560L, 400L, 90L, 14L);
    report.boxes[7] = box("attachremove", 650L, 400L, 60L, 14L);
    report.boxes[8] = box("strip", 200L, 400L, 350L, 22L);
    report.boxes[10] = box("slot2", 231L, 401L, 26L, 20L);
    report.has_font = 1;
    report.font_height = 8U;
    report.close_left = 20L;
    report.close_top = -2L;
    report.border_top = 11L;
    report.window_width = 640L;
    report.window_height = 400L;
    report.edits = 1UL;
    report.replacements = 2UL;
    report.live_events = 3UL;
    report.live_draws = 4UL;
    report.paints = 5UL;
    report.lines = 6UL;
    report.composer[0] = 7UL;
    report.composer[1] = 8UL;
    report.composer[2] = 9UL;
    report.composer[3] = 10UL;
    report.composer[4] = 11UL;
    report.layouts = 12UL;
    report.refreshes = 13UL;
    report.status_draws = 14UL;
    report.status_text = "Ready.";
    report.jobs = 15UL;
    file = start();
    if (file != NULL) oc_app_proof_view_geometry(file, &report);
    EXPECT(file,
        "view 3 40 10 1 0\n"
        "scroller 700 30 16 300\n"
        "transcript 200 30 500 300\n"
        "transcriptfont 8 0 0 0\n"
        "input 200 350 500 62\n"
        "nodeled 200 420 18 14\n"
        "send 220 420 120 14\n"
        "search 10 30 180 14\n"
        "shot 560 400 90 14\n"
        "attachremove 650 400 60 14\n"
        "strip 200 400 350 22\n"
        "slot2 231 401 26 20\n"
        "close 20 -2 14 11\n"
        "window 20 -2 640 400\n"
        "edits 1 2\n"
        "live 3 4\n"
        "paints 5 6\n"
        "composer 7 8 9 10 11\n"
        "deferred 12 13\n"
        "status 14\n"
        "statustext Ready.\n"
        "jobs 15\n"
        "reply pin - read 0 news 0 arrow 0\n");
    /* A held reply with the down arrow drawn (0.9.40). */
    report.pin = 1;
    report.pin_line = 33UL;
    report.news = 1;
    report.arrow = 1;
    report.arrow_box.name = "arrow";
    report.arrow_box.left = 686L;
    report.arrow_box.top = 322L;
    report.arrow_box.width = 9L;
    report.arrow_box.height = 8L;
    file = start();
    if (file != NULL) oc_app_proof_view_geometry(file, &report);
    finish(file);
    CHECK(strstr(written, "jobs 15\nreply pin 33 read 0 news 1 arrow 1\n"
        "arrow 686 322 9 8\n") != NULL);
    report.pin = 0;
    report.news = 0;
    report.arrow = 0;
    /* Without the painter's box: the gadget box and no font line. */
    report.has_font = 0;
    report.status_text = NULL;
    file = start();
    if (file != NULL) oc_app_proof_view_geometry(file, &report);
    finish(file);
    CHECK(strstr(written, "transcriptfont") == NULL);
    CHECK(strstr(written, "transcript 200 30 500 300\ninput ") != NULL);
    CHECK(strstr(written, "statustext \n") != NULL);

    file = start();
    if (file != NULL) {
        oc_app_proof_view_line(file, "user", 30UL, 40UL, 10UL, 1);
        oc_app_proof_view_line(file, "gadget", 0UL, 5UL, 10UL, 0);
        oc_app_proof_view_line(file, "older", 3UL, 40UL, 10UL, 0);
    }
    EXPECT(file,
        "user first=30 total=40 visible=10 bottom=1 follow=1\n"
        "gadget first=0 total=5 visible=10 bottom=1 follow=0\n"
        "older first=3 total=40 visible=10 bottom=0 follow=0\n");
    /* The top rows' text after a view line (1.0.16). */
    report.first = 12UL;
    report.hold = 1;
    report.reply_open = 1;
    report.top_text = "Assistent (laufend):\nIch|x";
    report.top_length = 20U;
    report.next_text = "Ich sehe|mir \035das an und lese die Dateien und noch mehr Text dahinter";
    report.next_length = strlen(report.next_text);
    file = start();
    if (file != NULL) oc_app_proof_view_top(file, &report);
    EXPECT(file, "top first=12 hold=1 reply=1 |Assistent (laufend):|Ich sehe.mir .das an und lese die Dateie|\n");
    report.top_text = NULL;
    report.next_text = NULL;
    report.hold = 0;
    report.reply_open = 0;
    file = start();
    if (file != NULL) oc_app_proof_view_top(file, &report);
    EXPECT(file, "top first=12 hold=0 reply=0 |||\n");
    {
        unsigned long view[5];
        view[0] = 1UL;
        view[1] = 2UL;
        view[2] = 0UL;
        view[3] = 3UL;
        view[4] = 4UL;
        file = start();
        if (file != NULL) oc_app_proof_composer_line(file, view, 5UL, 6UL);
        EXPECT(file, "composer x=1 y=2 first=0 entries=3 visible=4 layouts=5 refreshes=6\n");
    }
}

static void test_composer_trace(void)
{
    FILE *file;
    unsigned long view[5];
    view[0] = 12UL;
    view[1] = 2UL;
    view[2] = 5UL;
    view[3] = 13UL;
    view[4] = 5UL;
    file = start();
    if (file != NULL) {
        oc_app_proof_composer_trace_start(file, 100UL, "0.9.34", 47U, 69U, 13U, 465L, 73L);
        oc_app_proof_composer_trace(file, 101UL, "look", view, OC_APP_TRACE_ALL);
        /* A notification carries only what changed. */
        oc_app_proof_composer_trace(file, 102UL, "notify", view, OC_APP_TRACE_X | OC_APP_TRACE_FIRST);
        oc_app_proof_composer_trace(file, 103UL, "notify", view, 0U);
        oc_app_proof_composer_trace_point(file, 104UL, "press", 40L, 9L);
        oc_app_proof_composer_trace(file, 105UL, "resync-before", view, OC_APP_TRACE_ALL);
    }
    EXPECT(file,
        "100 start app=0.9.34 gadget=47.69 font=13 box=465x73\n"
        "101 look x=12 y=2 first=5 entries=13 visible=5\n"
        "102 notify x=12 y=- first=5 entries=- visible=-\n"
        "103 notify x=- y=- first=- entries=- visible=-\n"
        "104 press 40 9\n"
        "105 resync-before x=12 y=2 first=5 entries=13 visible=5\n");
    file = start();
    if (file != NULL) oc_app_proof_composer_trace_start(file, 0UL, NULL, 0U, 0U, 0U, 0L, 0L);
    EXPECT(file, "0 start app= gadget=0.0 font=0 box=0x0\n");
}

static void test_sidebar(void)
{
    FILE *file;
    oc_app_proof_box b;
    file = start();
    if (file != NULL) {
        oc_app_proof_sidebar_line(file, "VIEW", "archive", 1, 12U, 3U);
        oc_app_proof_sidebar_line(file, "LIST active", "64", 0, 64U, 0U);
        oc_app_proof_sidebar_header(file, 0, -1L, 7U, 1);
        b = box("tree", 4L, 40L, 150L, 300L);
        oc_app_proof_box_line(file, &b);
        oc_app_proof_popup_lines(file, 100L, 200L, 120L, 9, 2U);
        oc_app_proof_popup_lines(file, 100L, 200L, 120L, 9, 0U);
    }
    finish(file);
    CHECK(strncmp(written, "VIEW archive view=archive active=12 archive=3\n"
        "LIST active 64 view=active active=64 archive=0\n"
        "view 0 -1 7 1\n"
        "tree 4 40 150 300\n", strlen("VIEW archive view=archive active=12 archive=3\n"
        "LIST active 64 view=active active=64 archive=0\n"
        "view 0 -1 7 1\n"
        "tree 4 40 150 300\n")) == 0);
    {
        const char *popup;
        popup = strstr(written, "popup0");
        CHECK(popup != NULL && strcmp(popup, format("popup0 104 %d 112 9\npopup1 104 %d 112 9\n",
            200 + oc_popup_item_top(9, 0U), 200 + oc_popup_item_top(9, 1U))) == 0);
    }
}

static void test_roster_unread(void)
{
    oc_session_roster roster;
    oc_chat_unread unread;
    FILE *file;
    memset(&roster, 0, sizeof(roster));
    roster.count = 2U;
    roster.extra = 1U;
    roster.more = 1;
    roster.next = 64UL;
    roster.total = 70UL;
    strcpy(roster.entries[0].key, "agent:main:main");
    strcpy(roster.entries[1].key, "agent:main:x");
    file = start();
    if (file != NULL) oc_app_proof_roster(file, &roster);
    EXPECT(file, "ROSTER count=2 extra=1 more=1 next=64 total=70\nagent:main:main\nagent:main:x\n");
    memset(&unread, 0, sizeof(unread));
    unread.count = 1U;
    unread.marked = 3UL;
    unread.cleared = 2UL;
    unread.evicted = 0UL;
    unread.entries[0].seq = 9UL;
    strcpy(unread.entries[0].key, "agent:main:x");
    file = start();
    if (file != NULL) oc_app_proof_unread(file, &unread, 11UL);
    EXPECT(file, "UNREAD count=1 marked=3 cleared=2 evicted=0 reports=11\n9 agent:main:x\n");
    roster.count = 0U;
    file = start();
    if (file != NULL) oc_app_proof_roster(file, &roster);
    EXPECT(file, "ROSTER count=0 extra=1 more=1 next=64 total=70\n");
}

static void test_activity(void)
{
    oc_chat_activity activity;
    oc_chat_title titles;
    oc_chat_outbox outbox;
    oc_app_activity_report report;
    FILE *file;
    oc_chat_activity_init(&activity);
    oc_chat_title_init(&titles);
    oc_chat_outbox_init(&outbox);
    activity.started = 1UL;
    activity.finished = 2UL;
    activity.expired = 3UL;
    activity.dropped = 4UL;
    activity.evicted = 5UL;
    activity.ignored = 6UL;
    activity.checks = 7UL;
    activity.runs[1].used = 1;
    strcpy(activity.runs[1].key, "agent:main:f");
    activity.runs[1].run[0] = '\0';
    activity.runs[2].used = 1;
    strcpy(activity.runs[2].key, "agent:main:g");
    strcpy(activity.runs[2].run, "run-g");
    titles.count = 1U;
    titles.armed = 1UL;
    titles.checked = 2UL;
    titles.named = 3UL;
    titles.given_up = 4UL;
    strcpy(titles.watches[0].key, "agent:main:t");
    titles.watches[0].checks = 2U;
    outbox.entries[3].state = OC_CHAT_OUTBOX_WAITING;
    strcpy(outbox.entries[3].session_key, "agent:main:o");
    strcpy(outbox.entries[3].run_id, "run-o");
    outbox.entries[4].state = OC_CHAT_OUTBOX_SENDING;
    strcpy(outbox.entries[4].session_key, "agent:main:s");
    report.activity = &activity;
    report.titles = &titles;
    report.outbox = &outbox;
    report.symbol_rows = 2U;
    report.reports = 8UL;
    report.redraws = 9UL;
    report.check_failed = 10UL;
    report.title_updates = 11UL;
    report.open_title = "Mein Chat";
    file = start();
    if (file != NULL) oc_app_proof_activity(file, &report);
    EXPECT(file,
        "ACTIVITY facts=2 rows=2 started=1 finished=2 expired=3 dropped=4 evicted=5 "
        "ignored=6 reports=8 redraws=9 checks=7 check_failed=10\n"
        "TITLE watches=1 armed=1 checked=2 named=3 given_up=4 updates=11\n"
        "watch agent:main:t 2\n"
        "open-title Mein Chat\n"
        "fact agent:main:f -\n"
        "fact agent:main:g run-g\n"
        "own agent:main:o run-o\n");
}

static void test_results(void)
{
    FILE *file;
    oc_app_link_counts counts;
    file = start();
    if (file != NULL) oc_app_proof_result(file, 1, 1, "agent:main:new", "page", "reply", "e");
    EXPECT(file, "CHAT_OK\nSESSION agent:main:new\n");
    file = start();
    if (file != NULL) oc_app_proof_result(file, 1, 0, "k", "page text", "reply", "e");
    EXPECT(file, "CHAT_OK\npage text\n");
    file = start();
    if (file != NULL) oc_app_proof_result(file, 1, 0, "k", NULL, "reply", "e");
    EXPECT(file, "CHAT_OK\nreply\n");
    file = start();
    if (file != NULL) oc_app_proof_result(file, 0, 1, "k", "page", "reply", "Gateway down");
    EXPECT(file, "CHAT_FAILED\nGateway down\n");
    file = start();
    if (file != NULL) oc_app_proof_reply(file, 1, "Hallo");
    EXPECT(file, "CHAT_OK\nHallo\n");
    file = start();
    if (file != NULL) oc_app_proof_reply(file, 0, NULL);
    EXPECT(file, "CHAT_FAILED\n\n");
    file = start();
    if (file != NULL) oc_app_proof_text(file, "CHAT_STREAMING", "Teil");
    EXPECT(file, "CHAT_STREAMING\nTeil\n");
    file = start();
    if (file != NULL) oc_app_proof_text(file, "CHAT_REFRESHED", "");
    EXPECT(file, "CHAT_REFRESHED\n");
    file = start();
    if (file != NULL) oc_app_proof_text(file, "CHAT_REFRESHED", NULL);
    EXPECT(file, "CHAT_REFRESHED\n");
    counts.job = 3;
    counts.authentications = 1UL;
    counts.drops = 2UL;
    counts.requests = 3UL;
    counts.commands = 4UL;
    file = start();
    if (file != NULL) oc_app_proof_link(file, "LINK", 1UL, &counts);
    EXPECT(file, "LINK job=3 value=1 auth=1 drops=2 requests=3 commands=4\n");
}

static void test_history_markers(void)
{
    oc_chat_transcript contents;
    FILE *file;
    oc_ct_init(&contents);
    contents.history.pages = 2U;
    contents.history.oldest_seq = 4UL;
    contents.history.newest_seq = 9UL;
    file = start();
    if (file != NULL) oc_app_proof_paged(file, &contents, "Du:\nHallo\n");
    EXPECT(file, "HISTORY_COMPLETE pages=2 items=0 bytes=0 oldest=4 newest=9\nDu:\nHallo\n");
    file = start();
    if (file != NULL) oc_app_proof_live(file, 5UL, &contents, 1UL, 0UL, "text");
    EXPECT(file, "LIVE_TAIL merges=5 newest=9 items=0 gaps=1 lost=0\ntext");
    oc_ct_free(&contents);
}

static void test_locale_screen(void)
{
    oc_app_locale_report locale;
    oc_app_window_report window;
    FILE *file;
    const char *expected;
    locale.has_locale = 0;
    locale.language = NULL;
    locale.strings = 0UL;
    locale.status = "Ready.";
    file = start();
    if (file != NULL) oc_app_proof_locale(file, &locale);
    expected = format("LOCALE library=0 language=builtin strings=0 of=%lu\n"
        "menu %s|%s|%s|%s\nsend %s\nready %s\nyou %s\nassistant %s\nstatus Ready.\n",
        (unsigned long)OC_TEXT_COUNT, oc_text(MSG_MENU_PROJECT), oc_text(MSG_MENU_SETTINGS),
        oc_text(MSG_MENU_ABOUT), oc_text(MSG_MENU_QUIT), oc_text(MSG_BUTTON_SEND),
        oc_text(MSG_READY), oc_text(MSG_SPEAKER_USER), oc_text(MSG_SPEAKER_ASSISTANT));
    EXPECT(file, expected);
    locale.has_locale = 1;
    locale.language = "deutsch";
    locale.strings = 355UL;
    file = start();
    if (file != NULL) oc_app_proof_locale(file, &locale);
    finish(file);
    CHECK(strncmp(written, "LOCALE library=1 language=deutsch strings=355 of=", 49U) == 0);

    file = start();
    if (file != NULL) {
        oc_app_proof_screen_plan(file, NULL);
        oc_app_proof_screen_plan(file, "0x00029004,800,600,8");
        oc_app_proof_screen_open(file, 800UL, 600UL, 8UL, 0x29004UL);
        oc_app_proof_screen_fallback(file, 3, -5L);
    }
    EXPECT(file,
        "SCREEN_PLAN workbench\n"
        "SCREEN_PLAN custom mode=0x00029004,800,600,8\n"
        "SCREEN_OPEN 800x600x8 id=0x00029004\n"
        "SCREEN_FALLBACK reason=3 error=-5\n");
    memset(&window, 0, sizeof(window));
    window.custom = 1;
    window.left = 0L;
    window.top = 11L;
    window.width = 800L;
    window.height = 589L;
    window.screen_width = 800L;
    window.screen_height = 600L;
    window.depth = 8UL;
    window.display_id = 0x29004UL;
    window.bar_height = 10L;
    window.front = 1;
    file = start();
    if (file != NULL) oc_app_proof_screen_window(file, &window);
    EXPECT(file, "WINDOW kind=custom box=0,11,800,589 screen=800x600x8 id=0x00029004 bar=10 "
        "front=1 iconify=0\n");
    window.custom = 0;
    window.front = 7;
    file = start();
    if (file != NULL) oc_app_proof_screen_window(file, &window);
    EXPECT(file, "WINDOW kind=workbench box=0,11,800,589 screen=800x600x8 id=0x00029004 bar=10 "
        "front=1 iconify=1\n");
}

int main(void)
{
    test_composer_trace();
    test_view();
    test_sidebar();
    test_roster_unread();
    test_activity();
    test_results();
    test_history_markers();
    test_locale_screen();
    if (failures != 0U) {
        printf("app proof tests failed: %u of %u\n", failures, checks);
        return 1;
    }
    printf("app proof tests passed: %u checks\n", checks);
    return 0;
}
