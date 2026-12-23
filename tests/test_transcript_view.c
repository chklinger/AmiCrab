#include <stdio.h>
#include <string.h>

#include "openclaw/oc_transcript_layout.h"
#include "openclaw/oc_transcript_view.h"

/*
 * Characterization of the painted transcript's view as the window decided
 * it inline up to 0.9.18 (update_transcript_metrics, transcript_layout,
 * wanted_first, track_view, apply_view, show_transcript_as,
 * set_transcript_selection, select_transcript_word, track_transcript_mouse,
 * keep_selection_for, copy_marked_text, the double click test in
 * idcmp_hook, and transcript_present's repaint plan).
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

static void test_metrics(void)
{
    unsigned long top;
    unsigned long total;
    unsigned long visible;
    CHECK(oc_tv_last_top(100UL, 20UL) == 80UL);
    CHECK(oc_tv_last_top(20UL, 20UL) == 0UL);
    CHECK(oc_tv_last_top(5UL, 20UL) == 0UL);
    top = 90UL;
    oc_tv_metrics(100UL, 8U, 165U, &top, &total, &visible);
    /* Partial rows do not count: 165 / 8 = 20 rows. */
    CHECK(total == 100UL && visible == 20UL && top == 80UL);
    top = 10UL;
    oc_tv_metrics(100UL, 8U, 165U, &top, &total, &visible);
    CHECK(top == 10UL);
    /* No lines yet: one (empty) line; no font: one row. */
    top = 3UL;
    oc_tv_metrics(0UL, 0U, 400U, &top, &total, &visible);
    CHECK(total == 1UL && visible == 1UL && top == 0UL);
    /* An area lower than one row still shows one. */
    top = 0UL;
    oc_tv_metrics(50UL, 11U, 7U, &top, &total, &visible);
    CHECK(visible == 1UL && total == 50UL);
    top = 60UL;
    oc_tv_metrics(50UL, 11U, 7U, &top, &total, &visible);
    CHECK(top == 49UL);

    CHECK(oc_tv_wrap_limit(400, 0, 6) == 400);
    CHECK(oc_tv_wrap_limit(400, 1, 6) == 396);  /* 6 / 2 + 1 */
    CHECK(oc_tv_wrap_limit(400, 1, 7) == 396);  /* 7 / 2 + 1 */
    CHECK(oc_tv_wrap_limit(3, 1, 9) == 1);
    CHECK(oc_tv_wrap_limit(0, 0, 9) == 1);
}

static void test_wanted(void)
{
    oc_tv_follow f;
    oc_tv_follow_init(&f);
    CHECK(f.follow == 1 && f.anchor_tail == 0UL && f.set_first == 0UL &&
        f.seen_total == 0UL && f.seen_visible == 0UL && f.settled_checks == 0U);
    CHECK(oc_tv_wanted_first(&f, 100UL, 20UL) == 80UL);
    CHECK(oc_tv_wanted_first(&f, 10UL, 20UL) == 0UL);
    /* A reader 30 lines from the end. */
    f.follow = 0;
    f.anchor_tail = 30UL;
    CHECK(oc_tv_wanted_first(&f, 100UL, 20UL) == 70UL);
    /* 50 lines inserted above (an older page): the same lines stay. */
    CHECK(oc_tv_wanted_first(&f, 150UL, 20UL) == 120UL);
    /* The anchor never points past the last full view. */
    f.anchor_tail = 10UL;
    CHECK(oc_tv_wanted_first(&f, 100UL, 20UL) == 80UL);
    /* Shrunk below the anchor: the top. */
    f.anchor_tail = 120UL;
    CHECK(oc_tv_wanted_first(&f, 100UL, 20UL) == 0UL);
    CHECK(oc_tv_wanted_first(&f, 120UL, 20UL) == 0UL);
    /* No anchor counts as following. */
    f.anchor_tail = 0UL;
    CHECK(oc_tv_wanted_first(&f, 100UL, 20UL) == 80UL);
}

static void test_follow_check(void)
{
    oc_tv_follow f;
    unsigned long want;
    oc_tv_follow_init(&f);
    /* First check after contents: the gadget shows the top, the window
     * wants the newest line. */
    want = 12345UL;
    CHECK(oc_tv_follow_check(&f, 0UL, 100UL, 20UL, 0, &want) == OC_TV_CHECK_CORRECT);
    CHECK(want == 80UL && f.seen_total == 100UL && f.seen_visible == 20UL);
    CHECK(f.set_first == 0UL);  /* set only once the window scrolled */
    oc_tv_follow_scrolled(&f, 80UL);
    /* Quiet afterwards. */
    CHECK(oc_tv_follow_check(&f, 80UL, 100UL, 20UL, 0, &want) == OC_TV_CHECK_SAME);
    /* Scroll input without any move is not a user move. */
    CHECK(oc_tv_follow_check(&f, 80UL, 100UL, 20UL, 1, &want) == OC_TV_CHECK_SAME);
    /* The reader scrolls up 30 lines. */
    CHECK(oc_tv_follow_check(&f, 50UL, 100UL, 20UL, 1, &want) == OC_TV_CHECK_USER);
    CHECK(f.follow == 0 && f.anchor_tail == 50UL && f.set_first == 50UL);
    /* New output below: the anchor is the distance from the end, so the
     * reader's view moves down with it (as up to 0.9.18). */
    want = 0UL;
    CHECK(oc_tv_follow_check(&f, 50UL, 110UL, 20UL, 0, &want) == OC_TV_CHECK_CORRECT);
    CHECK(want == 60UL && f.seen_total == 110UL && f.set_first == 50UL);
    oc_tv_follow_scrolled(&f, 60UL);
    /* An older page above (50 lines): the gadget kept the top line number,
     * the window moves the view down to keep the reader's lines. */
    CHECK(oc_tv_follow_check(&f, 60UL, 160UL, 20UL, 0, &want) == OC_TV_CHECK_CORRECT);
    CHECK(want == 110UL);
    oc_tv_follow_scrolled(&f, 110UL);
    /* Back to the bottom by hand: following again. */
    CHECK(oc_tv_follow_check(&f, 140UL, 160UL, 20UL, 1, &want) == OC_TV_CHECK_USER);
    CHECK(f.follow == 1 && f.anchor_tail == 20UL);
    /* One line above the bottom is not following. */
    CHECK(oc_tv_follow_check(&f, 139UL, 160UL, 20UL, 1, &want) == OC_TV_CHECK_USER);
    CHECK(f.follow == 0 && f.anchor_tail == 21UL);
    /* A resize (more rows): the wanted top follows the anchor. */
    CHECK(oc_tv_follow_check(&f, 139UL, 160UL, 30UL, 0, &want) == OC_TV_CHECK_CORRECT);
    CHECK(want == 130UL);  /* last top 130 < 160 - 21 */
    oc_tv_follow_scrolled(&f, 130UL);
    /* The gadget clamps after the correction: accepted, not fought. */
    CHECK(oc_tv_follow_check(&f, 130UL, 160UL, 30UL, 0, &want) == OC_TV_CHECK_SAME);
    /* New geometry with the view already where the window wants it: the
     * gadget's change is accepted. */
    oc_tv_follow_init(&f);
    f.set_first = 80UL;
    f.seen_total = 100UL;
    f.seen_visible = 20UL;
    CHECK(oc_tv_follow_check(&f, 85UL, 105UL, 20UL, 0, &want) == OC_TV_CHECK_GADGET);
    CHECK(f.set_first == 85UL && f.seen_total == 105UL);
    /* Scroll input that did not move the top line is no user move: the
     * geometry change goes through the gadget path. */
    CHECK(oc_tv_follow_check(&f, 85UL, 106UL, 21UL, 1, &want) == OC_TV_CHECK_GADGET);
    CHECK(f.seen_total == 106UL && f.seen_visible == 21UL && f.follow == 1);
    CHECK(oc_tv_follow_check(&f, 85UL, 107UL, 21UL, 1, &want) == OC_TV_CHECK_CORRECT);
    CHECK(want == 86UL);

    /* apply_view: geometry seen after scrolling to the wanted view. */
    oc_tv_follow_applied(&f, 200UL, 25UL);
    CHECK(f.seen_total == 200UL && f.seen_visible == 25UL);

    /* Settling: a change restarts, quiet window checks count up to 3,
     * other checks (worker, timer) do not count. */
    f.settled_checks = 2U;
    oc_tv_follow_settle(&f, 1, 1);
    CHECK(f.settled_checks == 0U);
    oc_tv_follow_settle(&f, 0, 0);
    CHECK(f.settled_checks == 0U);
    oc_tv_follow_settle(&f, 0, 1);
    oc_tv_follow_settle(&f, 0, 1);
    oc_tv_follow_settle(&f, 0, 1);
    oc_tv_follow_settle(&f, 0, 1);
    CHECK(f.settled_checks == 3U);
    /* New contents: unsettled; FOLLOW also follows again. */
    f.follow = 0;
    oc_tv_follow_contents(&f, 0);
    CHECK(f.settled_checks == 0U && f.follow == 0);
    oc_tv_follow_contents(&f, 1);
    CHECK(f.follow == 1);
}

static void test_selection(void)
{
    oc_tv_selection s;
    size_t old_start;
    size_t old_end;
    size_t start;
    size_t end;
    memset(&s, 0, sizeof(s));
    CHECK(oc_tv_select(&s, 5U, 9U, &old_start, &old_end));
    CHECK(s.start == 5U && s.end == 9U && old_start == 0U && old_end == 0U);
    CHECK(!oc_tv_select(&s, 9U, 5U, &old_start, &old_end));
    CHECK(oc_tv_select(&s, 12U, 2U, &old_start, &old_end));
    CHECK(s.start == 2U && s.end == 12U && old_start == 5U && old_end == 9U);
    CHECK(oc_tv_select(&s, 3U, 3U, &old_start, &old_end));
    CHECK(s.start == 3U && s.end == 3U);

    /* Press, drag both ways, release. */
    memset(&s, 0, sizeof(s));
    CHECK(!oc_tv_select_track(&s, 4U, 0, &start, &end));
    CHECK(oc_tv_select_track(&s, 10U, 1, &start, &end));
    CHECK(s.selecting && s.anchor == 10U && start == 10U && end == 10U);
    CHECK(oc_tv_select_track(&s, 15U, 1, &start, &end));
    CHECK(start == 10U && end == 15U);
    CHECK(oc_tv_select_track(&s, 3U, 1, &start, &end));
    CHECK(start == 3U && end == 10U && s.anchor == 10U);
    CHECK(oc_tv_select_track(&s, 7U, 0, &start, &end));
    CHECK(start == 7U && end == 10U && !s.selecting);
    CHECK(!oc_tv_select_track(&s, 8U, 0, &start, &end));

    CHECK(oc_tv_click_near(10, 10, 14, 6));
    CHECK(!oc_tv_click_near(10, 10, 15, 10));
    CHECK(!oc_tv_click_near(10, 10, 10, 5));
    CHECK(oc_tv_click_near(0, 0, -4, 4));
}

static void test_words(void)
{
    const char *text = "Du:\nfoo_bar, Gr\xFC\xDF" "e 42!\n\nx";
    size_t length;
    size_t start;
    size_t end;
    length = strlen(text);
    CHECK(oc_tv_word_byte((unsigned char)'a') && oc_tv_word_byte((unsigned char)'Z') &&
        oc_tv_word_byte((unsigned char)'0') && oc_tv_word_byte((unsigned char)'_') &&
        oc_tv_word_byte(0x80U) && oc_tv_word_byte(0xFFU));
    CHECK(!oc_tv_word_byte((unsigned char)' ') && !oc_tv_word_byte((unsigned char)'-') &&
        !oc_tv_word_byte((unsigned char)':') && !oc_tv_word_byte(0x7FU));
    /* Inside "foo_bar". */
    CHECK(oc_tv_word_at(text, length, 6U, &start, &end));
    CHECK(start == 4U && end == 11U);
    /* Latin-1 letters belong to the word. */
    CHECK(oc_tv_word_at(text, length, 15U, &start, &end));
    CHECK(start == 13U && end == 18U);
    /* Punctuation selects just itself. */
    CHECK(oc_tv_word_at(text, length, 11U, &start, &end));
    CHECK(start == 11U && end == 12U);
    CHECK(oc_tv_word_at(text, length, 12U, &start, &end));
    CHECK(start == 12U && end == 13U);
    /* A line end or an empty line selects nothing. */
    CHECK(!oc_tv_word_at(text, length, 3U, &start, &end));
    CHECK(!oc_tv_word_at(text, length, 23U, &start, &end));
    /* Past the end: the last byte. */
    CHECK(oc_tv_word_at(text, length, 999U, &start, &end));
    CHECK(start == length - 1U && end == length);
    CHECK(!oc_tv_word_at("", 0U, 0U, &start, &end));
    CHECK(!oc_tv_word_at("ab\n", 3U, 50U, &start, &end));
    CHECK(!oc_tv_word_at(NULL, 0U, 0U, &start, &end));
    CHECK(oc_tv_word_at("abc", 3U, 0U, &start, &end) && start == 0U && end == 3U);
    CHECK(oc_tv_word_at("abc", 3U, 2U, &start, &end) && start == 0U && end == 3U);
    CHECK(!oc_tv_word_at("a\r\nb", 4U, 1U, &start, &end));
}

static void test_keep_and_copy(void)
{
    oc_tv_selection s;
    size_t start;
    size_t length;
    memset(&s, 0, sizeof(s));
    /* No selection: nothing to keep or drop. */
    CHECK(oc_tv_selection_keep(&s, "abc", "xyz"));
    s.start = 2U;
    s.end = 5U;
    s.anchor = 2U;
    /* Text appended below: kept. */
    CHECK(oc_tv_selection_keep(&s, "hello", "hello world"));
    CHECK(s.start == 2U && s.end == 5U);
    /* A change after the selection: kept. */
    CHECK(oc_tv_selection_keep(&s, "hello world", "hello there"));
    /* Shortened into the selection: dropped. */
    s.selecting = 1;
    CHECK(!oc_tv_selection_keep(&s, "hello", "hell"));
    CHECK(s.start == 0U && s.end == 0U && s.anchor == 0U && !s.selecting);
    /* A change before the selection end: dropped. */
    s.start = 2U;
    s.end = 5U;
    CHECK(!oc_tv_selection_keep(&s, "hello", "heLlo"));
    /* No previous text: dropped. */
    s.start = 0U;
    s.end = 1U;
    CHECK(!oc_tv_selection_keep(&s, NULL, "hello"));

    memset(&s, 0, sizeof(s));
    CHECK(!oc_tv_marked(&s, "hello", &start, &length));
    s.start = 1U;
    s.end = 4U;
    CHECK(oc_tv_marked(&s, "hello", &start, &length) && start == 1U && length == 3U);
    s.end = 5U;
    CHECK(oc_tv_marked(&s, "hello", &start, &length) && length == 4U);
    s.end = 6U;
    CHECK(!oc_tv_marked(&s, "hello", &start, &length));
    CHECK(!oc_tv_marked(&s, NULL, &start, &length));
}

static void test_drag(void)
{
    unsigned long top;
    unsigned long line;
    int x;
    /* Inside the area: the line under the pointer. */
    top = 10UL;
    x = 33;
    CHECK(!oc_tv_drag(1, &x, 17, 160U, 8U, &top, 100UL, 20UL, &line));
    CHECK(line == 12UL && x == 33 && top == 10UL);
    /* A press above the area (not selecting yet) clamps to the top row. */
    CHECK(!oc_tv_drag(0, &x, -5, 160U, 8U, &top, 100UL, 20UL, &line));
    CHECK(line == 10UL && x == 33);
    /* Not selecting: below the area maps beyond the rows, unclamped. */
    CHECK(!oc_tv_drag(0, &x, 170, 160U, 8U, &top, 100UL, 20UL, &line));
    CHECK(line == 31UL && top == 10UL);
    /* Dragging above scrolls up one line and lands at the line start. */
    CHECK(oc_tv_drag(1, &x, -1, 160U, 8U, &top, 100UL, 20UL, &line));
    CHECK(top == 9UL && line == 9UL && x == 0);
    /* Dragging below scrolls down and lands at the end of the last row. */
    x = 5;
    CHECK(oc_tv_drag(1, &x, 160, 160U, 8U, &top, 100UL, 20UL, &line));
    CHECK(top == 10UL && line == 29UL && x == 0x7FFF);
    /* At the very top/bottom nothing scrolls but the landing applies. */
    top = 0UL;
    CHECK(!oc_tv_drag(1, &x, -9, 160U, 8U, &top, 100UL, 20UL, &line));
    CHECK(top == 0UL && line == 0UL && x == 0);
    top = 80UL;
    CHECK(!oc_tv_drag(1, &x, 999, 160U, 8U, &top, 100UL, 20UL, &line));
    CHECK(top == 80UL && line == 99UL && x == 0x7FFF);
    /* A short transcript never scrolls. */
    top = 0UL;
    CHECK(!oc_tv_drag(1, &x, 200, 160U, 8U, &top, 5UL, 20UL, &line));
    CHECK(top == 0UL && line == 19UL);
}

static void test_plan(void)
{
    oc_tv_paint_plan p;
    oc_tv_plan(0, 0UL, 0UL, 20UL, OC_TL_NONE, &p);
    CHECK(p.full);
    /* Nothing changed: nothing drawn. */
    oc_tv_plan(1, 10UL, 10UL, 20UL, OC_TL_NONE, &p);
    CHECK(!p.full && p.scroll == 0L && p.head_rows == 0UL && p.from == 20UL);
    /* Three lines down: scroll up the pixels, draw the last three rows. */
    oc_tv_plan(1, 10UL, 13UL, 20UL, OC_TL_NONE, &p);
    CHECK(!p.full && p.scroll == 3L && p.head_rows == 0UL && p.from == 17UL);
    /* Three lines up: scroll down, draw the first three rows. */
    oc_tv_plan(1, 10UL, 7UL, 20UL, OC_TL_NONE, &p);
    CHECK(!p.full && p.scroll == -3L && p.head_rows == 3UL && p.from == 20UL);
    /* A page or more: full repaint. */
    oc_tv_plan(1, 10UL, 30UL, 20UL, OC_TL_NONE, &p);
    CHECK(p.full);
    oc_tv_plan(1, 30UL, 10UL, 20UL, 5UL, &p);
    CHECK(p.full);
    oc_tv_plan(1, 10UL, 29UL, 20UL, OC_TL_NONE, &p);
    CHECK(!p.full && p.scroll == 19L && p.from == 1UL);
    /* Changed text from visual line 25 in a view of 10..29: rows 15.. */
    oc_tv_plan(1, 10UL, 10UL, 20UL, 25UL, &p);
    CHECK(!p.full && p.from == 15UL);
    /* Changed above the view: everything shown is redrawn. */
    oc_tv_plan(1, 10UL, 10UL, 20UL, 4UL, &p);
    CHECK(p.from == 0UL);
    /* Changed below the view: nothing. */
    oc_tv_plan(1, 10UL, 10UL, 20UL, 30UL, &p);
    CHECK(p.from == 20UL);
    /* Scroll and change combined: the earlier row wins. */
    oc_tv_plan(1, 10UL, 12UL, 20UL, 20UL, &p);
    CHECK(p.scroll == 2L && p.from == 8UL);
    oc_tv_plan(1, 10UL, 12UL, 20UL, 31UL, &p);
    CHECK(p.from == 18UL);
    oc_tv_plan(1, 10UL, 8UL, 20UL, 15UL, &p);
    CHECK(p.scroll == -2L && p.head_rows == 2UL && p.from == 7UL);
}

/*
 * The window's scroll input between checks and the older-page decision,
 * as app_state's user_scroll/layout_changed and track_view/maybe_load_older
 * in src/openclaw_app.c carried them up to 0.9.18.
 */
static void test_follow_input(void)
{
    oc_tv_follow f;
    unsigned long want;
    memset(&f, 0x5A, sizeof(f));
    oc_tv_follow_init(&f);
    CHECK(f.follow && !f.user_input && !f.relayout);
    /* Settle on the newest line first. */
    CHECK(oc_tv_follow_track(&f, 0UL, 100UL, 20UL, &want) == OC_TV_CHECK_CORRECT);
    CHECK(strcmp(oc_tv_follow_correct_reason(&f), "settle") == 0);
    oc_tv_follow_scrolled(&f, 80UL);
    oc_tv_follow_tracked(&f, 1, 1);
    CHECK(f.settled_checks == 0U);
    /* A scroller/wheel move is user input for exactly one check. */
    oc_tv_follow_user_scrolled(&f);
    CHECK(f.user_input && f.follow);
    CHECK(oc_tv_follow_track(&f, 50UL, 100UL, 20UL, &want) == OC_TV_CHECK_USER);
    CHECK(!f.user_input && !f.follow && f.anchor_tail == 50UL);
    /* The same move again without input is the gadget's, not the user's. */
    CHECK(oc_tv_follow_track(&f, 40UL, 100UL, 20UL, &want) == OC_TV_CHECK_CORRECT);
    CHECK(want == 50UL && strcmp(oc_tv_follow_correct_reason(&f), "anchor") == 0);
    oc_tv_follow_scrolled(&f, 50UL);
    /* A relayout names the correction "resize" until the check is done. */
    oc_tv_follow_relayout(&f);
    CHECK(strcmp(oc_tv_follow_correct_reason(&f), "resize") == 0);
    oc_tv_follow_tracked(&f, 1, 0);
    CHECK(!f.relayout && strcmp(oc_tv_follow_correct_reason(&f), "anchor") == 0);
    /* A drag past an edge stops following at once. */
    oc_tv_follow_init(&f);
    oc_tv_follow_dragged(&f);
    CHECK(!f.follow && f.user_input);
    oc_tv_follow_init(&f);
    oc_tv_follow_relayout(&f);
    CHECK(strcmp(oc_tv_follow_correct_reason(&f), "resize") == 0);

    /* Older pages: only on a settled view (two quiet window checks) ... */
    oc_tv_follow_init(&f);
    f.follow = 0;
    CHECK(!oc_tv_follow_wants_older(&f, 0UL, 100UL, 20UL));
    oc_tv_follow_tracked(&f, 0, 1);
    CHECK(!oc_tv_follow_wants_older(&f, 0UL, 100UL, 20UL));
    /* (a check after a timer or worker event does not count) */
    oc_tv_follow_tracked(&f, 0, 0);
    CHECK(!oc_tv_follow_wants_older(&f, 0UL, 100UL, 20UL));
    oc_tv_follow_tracked(&f, 0, 1);
    CHECK(f.settled_checks == 2U && oc_tv_follow_wants_older(&f, 0UL, 100UL, 20UL));
    /* ... at the top only ... */
    CHECK(!oc_tv_follow_wants_older(&f, 1UL, 100UL, 20UL));
    /* ... and never for a following view that merely shows the top of a
     * longer transcript; a short one keeps loading until it fills. */
    f.follow = 1;
    CHECK(!oc_tv_follow_wants_older(&f, 0UL, 100UL, 20UL));
    CHECK(oc_tv_follow_wants_older(&f, 0UL, 20UL, 20UL));
    CHECK(oc_tv_follow_wants_older(&f, 0UL, 5UL, 20UL));
    /* New contents unsettle the view again. */
    oc_tv_follow_contents(&f, 0);
    CHECK(!oc_tv_follow_wants_older(&f, 0UL, 5UL, 20UL));
}

int main(void)
{
    test_metrics();
    test_wanted();
    test_follow_check();
    test_selection();
    test_words();
    test_keep_and_copy();
    test_drag();
    test_plan();
    test_follow_input();
    if (failures != 0U) {
        printf("test_transcript_view: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_transcript_view: all %u checks passed\n", checks);
    return 0;
}
