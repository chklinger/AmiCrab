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

static void plan(int busy, int identity, int check_restored, int archive, int own,
    int disabled[OC_CHAT_CONTROLS])
{
    oc_chat_controls_input input;
    input.busy = busy;
    input.need_identity = identity;
    input.check_restored_chat = check_restored;
    input.archive_view = archive;
    input.own_message_active = own;
    memset(disabled, 0x5A, sizeof(int) * OC_CHAT_CONTROLS);
    oc_chat_window_controls(&input, disabled);
}

/* One letter per control in oc_chat_controls order (i s t v a r t r a),
 * upper case = locked. */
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
    CHECK(OC_CHAT_CONTROLS == 9U);
    CHECK(oc_chat_controls[0] == OC_GID_INPUT);
    CHECK(oc_chat_controls[1] == OC_GID_SEND);
    CHECK(oc_chat_controls[2] == OC_GID_TREE);
    CHECK(oc_chat_controls[3] == OC_GID_VIEW);
    CHECK(oc_chat_controls[4] == OC_GID_ADD);
    CHECK(oc_chat_controls[5] == OC_GID_REMOVE);
    CHECK(oc_chat_controls[6] == OC_GID_TITLE);
    CHECK(oc_chat_controls[7] == OC_GID_RENAME);
    CHECK(oc_chat_controls[8] == OC_GID_ABORT);
    /* Idle: everything but Abbrechen. */
    plan(0, 0, 0, 0, 0, disabled);
    CHECK(same(disabled, "istvarrtA"));
    /* Busy: the composer, Senden, the tree and the view switch stay usable. */
    plan(1, 0, 0, 0, 0, disabled);
    CHECK(same(disabled, "istvARTRa"));
    /* Idle with an own message in flight: Abbrechen is usable. */
    plan(0, 0, 0, 0, 1, disabled);
    CHECK(same(disabled, "istvarrta"));
    /* The archive view: + and - are locked even when idle. */
    plan(0, 0, 0, 1, 0, disabled);
    CHECK(same(disabled, "istvARrtA"));
    /* An unconfirmed restored chat: only Senden waits. */
    plan(0, 0, 1, 0, 0, disabled);
    CHECK(same(disabled, "iStvarrtA"));
    /* No identity: everything but Abbrechen of a running command. */
    plan(0, 1, 0, 0, 0, disabled);
    CHECK(same(disabled, "ISTVARRTA"));
    plan(1, 1, 1, 1, 1, disabled);
    CHECK(same(disabled, "ISTVARRTa"));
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

int main(void)
{
    test_default_box();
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
