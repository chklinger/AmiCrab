#include <stdio.h>
#include <string.h>

#include "openclaw/oc_chat_window.h"
#include "openclaw/oc_version.h"

/*
 * Characterization of the chat window's box and locked controls as
 * create_window and set_busy in src/openclaw_app.c decided them inline up
 * to 0.9.18. Pinned on purpose: the composer stays editable while a reply
 * is in flight; Senden and the tree stay usable while busy; a remembered
 * box is used only when it fits the screen completely; the own screen's
 * full-screen window never uses (or replaces) the Workbench box.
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

static oc_chat_window_screen screen_of(long width, long height, unsigned int font, long bar,
    int own)
{
    oc_chat_window_screen screen;
    screen.width = width;
    screen.height = height;
    screen.font_height = font;
    screen.bar_height = bar;
    screen.own_screen = own;
    return screen;
}

static oc_chat_window_saved saved_box(int remember, long left, long top, unsigned long width,
    unsigned long height)
{
    oc_chat_window_saved saved;
    saved.remember = remember;
    saved.left = left;
    saved.top = top;
    saved.width = width;
    saved.height = height;
    return saved;
}

static void test_default_box(void)
{
    oc_chat_window_screen screen;
    oc_chat_window_saved saved;
    oc_chat_window_layout layout;
    saved = saved_box(0, 0L, 0L, 0UL, 0UL);
    /* A large Workbench: 760 x 450, centred. */
    screen = screen_of(1024L, 768L, 8U, 10L, 0);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 1);
    CHECK(layout.width == 760UL && layout.height == 450UL);
    CHECK(layout.left == 0L && layout.top == 0L);
    CHECK(layout.restore == 0 && layout.center == 1);
    CHECK(layout.composer_height == 62UL);
    CHECK(layout.transcript_min_width == 380UL);
    CHECK(layout.transcript_min_height == 250UL);
    /* Exactly 800 x 480 is not "larger": the screen less a margin. */
    screen = screen_of(800L, 480L, 0U, 10L, 0);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 1);
    CHECK(layout.width == 776UL && layout.height == 448UL);
    /* No screen font: 8 lines are assumed. */
    CHECK(layout.composer_height == 62UL);
    screen = screen_of(640L, 256L, 11U, 10L, 0);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 1);
    CHECK(layout.width == 616UL && layout.height == 224UL);
    CHECK(layout.composer_height == 65UL);
    CHECK(layout.transcript_min_width == 308UL);
    CHECK(layout.transcript_min_height == 24UL);
    /* Small boxes keep the least transcript size. */
    screen = screen_of(400L, 200L, 8U, 10L, 0);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 1);
    CHECK(layout.width == 376UL && layout.height == 168UL);
    CHECK(layout.transcript_min_width == 200UL);
    CHECK(layout.transcript_min_height == 120UL);
}

static void test_remembered_box(void)
{
    oc_chat_window_screen screen;
    oc_chat_window_saved saved;
    oc_chat_window_layout layout;
    screen = screen_of(1024L, 768L, 8U, 10L, 0);
    saved = saved_box(1, 10L, 20L, 600UL, 400UL);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 1);
    CHECK(layout.restore == 1 && layout.center == 0);
    CHECK(layout.left == 10L && layout.top == 20L);
    CHECK(layout.width == 600UL && layout.height == 400UL);
    CHECK(layout.transcript_min_width == 300UL);
    CHECK(layout.transcript_min_height == 200UL);
    /* Exactly at the screen's edge still fits. */
    saved = saved_box(1, 424L, 368L, 600UL, 400UL);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 1 && layout.restore == 1);
    /* One pixel beyond, too small, negative, or not remembered: default. */
    saved = saved_box(1, 425L, 368L, 600UL, 400UL);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 1 && layout.restore == 0);
    CHECK(layout.width == 760UL && layout.center == 1);
    saved = saved_box(1, 0L, 369L, 600UL, 400UL);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 1 && layout.restore == 0);
    saved = saved_box(1, 0L, 0L, 199UL, 400UL);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 1 && layout.restore == 0);
    saved = saved_box(1, 0L, 0L, 200UL, 99UL);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 1 && layout.restore == 0);
    saved = saved_box(1, 0L, 0L, 200UL, 100UL);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 1 && layout.restore == 1);
    saved = saved_box(1, -1L, 0L, 600UL, 400UL);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 1 && layout.restore == 0);
    saved = saved_box(1, 0L, -1L, 600UL, 400UL);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 1 && layout.restore == 0);
    saved = saved_box(0, 10L, 20L, 600UL, 400UL);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 1 && layout.restore == 0);
}

static void test_own_screen(void)
{
    oc_chat_window_screen screen;
    oc_chat_window_saved saved;
    oc_chat_window_layout layout;
    /* The own screen ignores the remembered box and fills the screen
     * below its title bar (BarHeight + 1 lines). */
    saved = saved_box(1, 10L, 20L, 600UL, 400UL);
    screen = screen_of(800L, 600L, 8U, 10L, 1);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 1);
    CHECK(layout.restore == 0 && layout.center == 0);
    CHECK(layout.left == 0L && layout.top == 11L);
    CHECK(layout.width == 800UL && layout.height == 589UL);
    CHECK(layout.transcript_min_width == 400UL);
    CHECK(layout.transcript_min_height == 389UL);
    /* No usable room: no window. */
    screen = screen_of(100L, 600L, 8U, 10L, 1);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 0);
    screen = screen_of(800L, 11L, 8U, 10L, 1);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 0);
}

/* Screenshot state of the next plan(): a capture under way, and a picture
 * in the open chat's draft. */
static int plan_shot_active;
static int plan_draft_picture;

static int plan_file_picking;

static void plan(int busy, int identity, int check_restored, int archive, int own,
    int disabled[OC_CHAT_CONTROLS])
{
    oc_chat_controls_input input;
    input.busy = busy;
    input.need_identity = identity;
    input.check_restored_chat = check_restored;
    input.archive_view = archive;
    input.own_message_active = own;
    input.shot_active = plan_shot_active;
    input.draft_picture = plan_draft_picture;
    input.file_picking = plan_file_picking;
    memset(disabled, 0x5A, sizeof(int) * OC_CHAT_CONTROLS);
    oc_chat_window_controls(&input, disabled);
}

/* One letter per control in oc_chat_controls order (i s t v a r t r a,
 * then screenshot p, its remove x and File... f), upper case = locked. */
static int same(const int disabled[OC_CHAT_CONTROLS], const char *expected)
{
    unsigned int i;
    for (i = 0U; i < OC_CHAT_CONTROLS; i++) {
        int want;
        want = expected[i] >= 'A' && expected[i] <= 'Z';
        if ((disabled[i] != 0) != want || (disabled[i] != 0 && disabled[i] != 1)) return 0;
    }
    return 1;
}

static void test_controls(void)
{
    int disabled[OC_CHAT_CONTROLS];
    /* input send tree view add remove title rename abort */
    CHECK(OC_CHAT_CONTROLS == 12U);
    CHECK(oc_chat_controls[0] == OC_GID_INPUT);
    CHECK(oc_chat_controls[1] == OC_GID_SEND);
    CHECK(oc_chat_controls[2] == OC_GID_TREE);
    CHECK(oc_chat_controls[3] == OC_GID_VIEW);
    CHECK(oc_chat_controls[4] == OC_GID_ADD);
    CHECK(oc_chat_controls[5] == OC_GID_REMOVE);
    CHECK(oc_chat_controls[6] == OC_GID_TITLE);
    CHECK(oc_chat_controls[7] == OC_GID_RENAME);
    CHECK(oc_chat_controls[8] == OC_GID_ABORT);
    CHECK(oc_chat_controls[9] == OC_GID_SHOT);
    CHECK(oc_chat_controls[10] == OC_GID_ATTACH_REMOVE);
    CHECK(oc_chat_controls[11] == OC_GID_FILE);
    plan_shot_active = 0;
    plan_draft_picture = 0;
    /* Idle: everything but Abbrechen (and Remove without a picture). */
    plan(0, 0, 0, 0, 0, disabled);
    CHECK(same(disabled, "istvarrtApXf"));
    /* Busy: the composer, Senden, the tree and the view switch stay usable,
     * and so does Screenshot (the picture only joins the draft). */
    plan(1, 0, 0, 0, 0, disabled);
    CHECK(same(disabled, "istvARTRapXf"));
    /* Idle with an own message in flight: Abbrechen is usable. */
    plan(0, 0, 0, 0, 1, disabled);
    CHECK(same(disabled, "istvarrtapXf"));
    /* The archive view: + and - are locked even when idle. */
    plan(0, 0, 0, 1, 0, disabled);
    CHECK(same(disabled, "istvARrtApXf"));
    /* An unconfirmed restored chat: only Senden waits. */
    plan(0, 0, 1, 0, 0, disabled);
    CHECK(same(disabled, "iStvarrtApXf"));
    /* No identity: everything but Abbrechen of a running command. */
    plan(0, 1, 0, 0, 0, disabled);
    CHECK(same(disabled, "ISTVARRTAPXF"));
    plan(1, 1, 1, 1, 1, disabled);
    CHECK(same(disabled, "ISTVARRTaPXF"));
    /* A screenshot under way: no second one, and Abbrechen stops it. */
    plan_shot_active = 1;
    plan(0, 0, 0, 0, 0, disabled);
    CHECK(same(disabled, "istvarrtaPXf"));
    plan_shot_active = 0;
    /* A picture in the open chat's draft: Remove is usable, whatever runs.
     * Screenshot stays usable also with four (0.9.33): a fifth press is
     * answered by the limit cue, never by a dead button. */
    plan_draft_picture = 1;
    plan(0, 0, 0, 0, 0, disabled);
    CHECK(same(disabled, "istvarrtApxf"));
    plan(1, 0, 0, 0, 0, disabled);
    CHECK(same(disabled, "istvARTRapxf"));
    plan_draft_picture = 0;
    /* The file requester open (0.9.36): File... stays usable - it shows
     * the open requester, never a second one; everything else as before. */
    plan_file_picking = 1;
    plan(0, 0, 0, 0, 0, disabled);
    CHECK(same(disabled, "istvarrtApXf"));
    plan(1, 0, 0, 0, 0, disabled);
    CHECK(same(disabled, "istvARTRapXf"));
    /* Without an identity it stays locked like Screenshot. */
    plan(0, 1, 0, 0, 0, disabled);
    CHECK(disabled[11] != 0);
    plan_file_picking = 0;
}

/*
 * 0.9.21 product title: exact, ASCII, without a version (that lives in $VER
 * and the About page), and wide enough for the default Workbench box. With
 * topaz 8 (8 pixels per character) it needs 344 pixels plus the close,
 * iconify, zoom and depth gadgets (at most 4 x 24 pixels) and 8 pixels of
 * spacing. Narrower boxes (a remembered small window, a 320-pixel own
 * screen) are clipped by Intuition at the gadgets; nothing is shortened in
 * the program.
 */
static int title_fits(unsigned long width)
{
    return width >= (unsigned long)strlen(OC_APP_TITLE) * 8UL + 4UL * 24UL + 8UL;
}

static void test_title(void)
{
    oc_chat_window_screen screen;
    oc_chat_window_saved saved;
    oc_chat_window_layout layout;
    size_t i;
    int ascii;
    CHECK(strcmp(OC_APP_TITLE, "AmiCrab - an OpenClaw Companion for AmigaOS") == 0);
    CHECK(strlen(OC_APP_TITLE) == 43U);
    CHECK(strstr(OC_APP_TITLE, OC_APP_VERSION) == NULL);
    CHECK(strncmp(OC_APP_TITLE, OC_APP_NAME " ", strlen(OC_APP_NAME) + 1U) == 0);
    ascii = 1;
    for (i = 0U; OC_APP_TITLE[i] != '\0'; i++)
        if ((unsigned char)OC_APP_TITLE[i] < 0x20U || (unsigned char)OC_APP_TITLE[i] > 0x7eU) ascii = 0;
    CHECK(ascii);
    CHECK(strcmp(OC_APP_NAME_VERSION, "AmiCrab " OC_APP_VERSION) == 0);
    saved = saved_box(0, 0L, 0L, 0UL, 0UL);
    /* PAL hires Workbench 640 x 256 and a large one: the full title. */
    screen = screen_of(640L, 256L, 8U, 10L, 0);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 1);
    CHECK(title_fits(layout.width));
    screen = screen_of(1024L, 768L, 8U, 10L, 0);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 1);
    CHECK(title_fits(layout.width));
    /* The smallest remembered box is clipped, not refused. */
    saved = saved_box(1, 10L, 20L, 200UL, 150UL);
    CHECK(oc_chat_window_layout_for(&screen, &saved, &layout) == 1);
    CHECK(layout.width == 200UL && !title_fits(layout.width));
}

/* Regression (0.9.25, A6000 and others): after Return, a blank line and
 * Backspace the composer's cursor stood a full line below the text. The
 * native proof's texteditor.gadget reported these first lines then. */
/* Regression (0.9.31 native proof): Return three times, Backspace four
 * times left the painting a line away from the gadget's first line. */
static void test_composer_shrunk(void)
{
    CHECK(oc_chat_composer_shrunk(2UL, 7UL, 0UL, 4UL) == 1);
    CHECK(oc_chat_composer_shrunk(2UL, 7UL, 0UL, 6UL) == 1);
    CHECK(oc_chat_composer_shrunk(5UL, 10UL, 4UL, 9UL) == 1);
    /* Typing, Return, cursor keys, deleting without a scroll: no. */
    CHECK(oc_chat_composer_shrunk(0UL, 4UL, 2UL, 7UL) == 0);
    CHECK(oc_chat_composer_shrunk(4UL, 9UL, 4UL, 9UL) == 0);
    CHECK(oc_chat_composer_shrunk(4UL, 9UL, 1UL, 9UL) == 0);
    CHECK(oc_chat_composer_shrunk(4UL, 9UL, 4UL, 8UL) == 0);
    CHECK(oc_chat_composer_shrunk(0UL, 2UL, 0UL, 1UL) == 0);
    CHECK(oc_chat_composer_shrunk(0xffffffffUL, 4UL, 0UL, 3UL) == 0);
    CHECK(oc_chat_composer_shrunk(3UL, 4UL, 0xffffffffUL, 3UL) == 0);
}

static void test_composer_track(void)
{
    oc_chat_composer_track track;
    /* 0.9.32, PiStorm (native RTG proof, quick keys): looked at only on
     * wakeups the composer went 6 lines from line 1, then 7 from line 1;
     * nothing seems removed although the gadget painted from line 2. */
    oc_chat_composer_track_reset(&track);
    oc_chat_composer_track_note(&track, 1, 1UL, 1, 6UL);
    oc_chat_composer_track_note(&track, 1, 1UL, 1, 7UL);
    CHECK(oc_chat_composer_track_take(&track) == 0);
    /* Its notifications carry every step: Return 7 from 2, Return 8 from
     * 3, Backspace 7 from 1 (only the changed attributes each time). */
    oc_chat_composer_track_reset(&track);
    oc_chat_composer_track_note(&track, 1, 1UL, 1, 6UL);
    oc_chat_composer_track_note(&track, 1, 2UL, 1, 7UL);
    oc_chat_composer_track_note(&track, 0, 0UL, 0, 0UL);
    oc_chat_composer_track_note(&track, 1, 3UL, 1, 8UL);
    CHECK(oc_chat_composer_track_take(&track) == 0);
    oc_chat_composer_track_note(&track, 1, 1UL, 1, 7UL);
    /* The window's own look afterwards changes nothing; taken once. */
    oc_chat_composer_track_note(&track, 1, 1UL, 1, 7UL);
    CHECK(oc_chat_composer_track_take(&track) == 1);
    CHECK(oc_chat_composer_track_take(&track) == 0);
    /* A notification with one attribute keeps the other; lines and
     * first line notified apart are still one shrink. */
    oc_chat_composer_track_reset(&track);
    oc_chat_composer_track_note(&track, 1, 3UL, 1, 8UL);
    oc_chat_composer_track_note(&track, 0, 0UL, 1, 7UL);
    CHECK(oc_chat_composer_track_take(&track) == 0);
    oc_chat_composer_track_note(&track, 1, 1UL, 0, 0UL);
    CHECK(oc_chat_composer_track_take(&track) == 1);
    CHECK(track.first == 1UL && track.entries == 7UL);
    /* After a shrink the next one needs new falling values. */
    oc_chat_composer_track_note(&track, 1, 1UL, 1, 7UL);
    CHECK(oc_chat_composer_track_take(&track) == 0);
    /* Nothing is judged before both are known. */
    oc_chat_composer_track_reset(&track);
    oc_chat_composer_track_note(&track, 1, 3UL, 0, 0UL);
    oc_chat_composer_track_note(&track, 1, 1UL, 1, 7UL);
    CHECK(oc_chat_composer_track_take(&track) == 0);
    /* 0.9.35, 47.69 at a quick Return, Return, Backspace (native trace):
     * 8 lines from 3, 9 from 4, then 8 from 5. A line removed while the
     * first line moved down is realigned too, taken once. */
    oc_chat_composer_track_reset(&track);
    oc_chat_composer_track_note(&track, 1, 3UL, 1, 8UL);
    oc_chat_composer_track_note(&track, 1, 4UL, 1, 9UL);
    CHECK(oc_chat_composer_track_take(&track) == 0);
    oc_chat_composer_track_note(&track, 1, 5UL, 1, 8UL);
    oc_chat_composer_track_note(&track, 1, 5UL, 1, 8UL);
    CHECK(oc_chat_composer_track_take(&track) == 1);
    CHECK(oc_chat_composer_track_take(&track) == 0);
    CHECK(track.first == 5UL && track.entries == 8UL);
    /* A first line of 0xffffffff (all lines fit) is no move down. */
    oc_chat_composer_track_reset(&track);
    oc_chat_composer_track_note(&track, 1, 0UL, 1, 3UL);
    oc_chat_composer_track_note(&track, 1, 0xffffffffUL, 1, 2UL);
    CHECK(oc_chat_composer_track_take(&track) == 0);
    oc_chat_composer_track_note(&track, 1, 1UL, 1, 1UL);
    CHECK(oc_chat_composer_track_take(&track) == 0);
    /* Lines removed with the first line staying: no (Backspace inside
     * the text of a scrolled view). */
    oc_chat_composer_track_reset(&track);
    oc_chat_composer_track_note(&track, 1, 3UL, 1, 9UL);
    oc_chat_composer_track_note(&track, 1, 3UL, 1, 8UL);
    CHECK(oc_chat_composer_track_take(&track) == 0);
    /* Typing that wraps, Return, scrolling without removed lines: no. */
    oc_chat_composer_track_reset(&track);
    oc_chat_composer_track_note(&track, 1, 0UL, 1, 4UL);
    oc_chat_composer_track_note(&track, 1, 1UL, 1, 6UL);
    oc_chat_composer_track_note(&track, 1, 2UL, 1, 7UL);
    oc_chat_composer_track_note(&track, 1, 1UL, 1, 7UL);
    oc_chat_composer_track_note(&track, 1, 2UL, 1, 7UL);
    oc_chat_composer_track_note(&track, 1, 2UL, 1, 6UL);
    oc_chat_composer_track_note(&track, 1, 3UL, 1, 8UL);
    CHECK(oc_chat_composer_track_take(&track) == 0);
    /* Up a line, then a line removed: as two looks a wakeup apart. */
    oc_chat_composer_track_note(&track, 1, 2UL, 1, 8UL);
    oc_chat_composer_track_note(&track, 1, 2UL, 1, 7UL);
    CHECK(oc_chat_composer_track_take(&track) == 1);
    /* The 0.9.31 three-bs case seen step by step still counts. */
    oc_chat_composer_track_note(&track, 1, 2UL, 1, 7UL);
    oc_chat_composer_track_note(&track, 1, 0UL, 1, 4UL);
    CHECK(oc_chat_composer_track_take(&track) == 1);
}

static void test_composer_first(void)
{
    unsigned long fixed;
    fixed = 77UL;
    /* Valid views stay alone, also every scrolled one seen while typing. */
    CHECK(oc_chat_composer_first_fix(0UL, 1UL, 4UL, &fixed) == 0 && fixed == 77UL);
    CHECK(oc_chat_composer_first_fix(0UL, 4UL, 4UL, &fixed) == 0);
    CHECK(oc_chat_composer_first_fix(1UL, 5UL, 4UL, &fixed) == 0);
    CHECK(oc_chat_composer_first_fix(3UL, 7UL, 4UL, &fixed) == 0);
    CHECK(oc_chat_composer_first_fix(6UL, 10UL, 4UL, &fixed) == 0);
    CHECK(oc_chat_composer_first_fix(0UL, 10UL, 4UL, &fixed) == 0);
    CHECK(fixed == 77UL);
    /* Return, Return, Backspace: first 0xffffffff with 4 of 4 lines. */
    CHECK(oc_chat_composer_first_fix(0xffffffffUL, 4UL, 4UL, &fixed) == 1 && fixed == 0UL);
    CHECK(oc_chat_composer_first_fix(0xffffffffUL, 10UL, 4UL, &fixed) == 1 && fixed == 0UL);
    /* Backspace from a scrolled line: first 4 with 6 of 4 lines. */
    CHECK(oc_chat_composer_first_fix(4UL, 6UL, 4UL, &fixed) == 1 && fixed == 2UL);
    /* 0.9.31, A1200: Return, Return, Backspace after long wrapped prose
     * left first 10 with 10 of 5 lines (no cursor drawn, wrong lines
     * painted), first 9 after cursor up. Seen only on wakeups other than
     * window messages: the active composer gets the window's ticks. */
    CHECK(oc_chat_composer_first_fix(10UL, 10UL, 5UL, &fixed) == 1 && fixed == 5UL);
    CHECK(oc_chat_composer_first_fix(9UL, 10UL, 5UL, &fixed) == 1 && fixed == 5UL);
    CHECK(oc_chat_composer_first_fix(5UL, 10UL, 5UL, &fixed) == 0);
    CHECK(oc_chat_composer_first_fix(1UL, 3UL, 4UL, &fixed) == 1 && fixed == 0UL);
}

int main(void)
{
    test_default_box();
    test_composer_first();
    test_composer_shrunk();
    test_composer_track();
    test_title();
    test_remembered_box();
    test_own_screen();
    test_controls();
    if (failures != 0U) {
        printf("chat window tests failed: %u of %u\n", failures, checks);
        return 1;
    }
    printf("chat window tests passed: %u checks\n", checks);
    return 0;
}
