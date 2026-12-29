#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "openclaw/oc_transcript_layout.h"
#include "openclaw/oc_transcript_view.h"
#include "scroll_fixture.h"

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

/* --- smart follow (0.9.40) ---------------------------------------------- */

/* A fake wrap: every physical line in visual lines of at most width bytes
 * (an empty one keeps its row); a line "#P<n>" is a figure label followed
 * by n picture rows that share the line end's start. */
static void fake_wrap(oc_transcript_layout *layout, const char *text, size_t width)
{
    size_t at;
    size_t length;
    free(layout->lines);
    memset(layout, 0, sizeof(*layout));
    length = strlen(text);
    layout->capacity = length + 16U;
    layout->lines = (oc_tl_line *)calloc(layout->capacity, sizeof(oc_tl_line));
    at = 0U;
    while (at <= length) {
        size_t end;
        size_t from;
        end = at;
        while (end < length && text[end] != '\n') end++;
        from = at;
        do {
            size_t take;
            take = end - from > width ? width : end - from;
            layout->lines[layout->count].start = (unsigned long)from;
            layout->lines[layout->count].length = (unsigned short)take;
            layout->count++;
            from += take;
        } while (from < end);
        if (end - at >= 3U && text[at] == '#' && text[at + 1U] == 'P') {
            unsigned int rows;
            unsigned int r;
            rows = (unsigned int)(text[at + 2U] - '0');
            for (r = 1U; r <= rows; r++) {
                layout->lines[layout->count].start = (unsigned long)end;
                layout->lines[layout->count].figure = (unsigned char)r;
                layout->count++;
            }
        }
        if (end >= length) break;
        at = end + 1U;
    }
    layout->valid = 1;
}

/* The window around the policy: shown text, wrap, view. */
typedef struct sim {
    char *text;
    oc_transcript_layout layout;
    size_t width;
    unsigned long first;
    unsigned long total;
    unsigned long visible;
    oc_tv_follow f;
} sim;

static void sim_apply(sim *s)
{
    unsigned long want;
    unsigned long last_top;
    unsigned long floor;
    s->total = s->layout.count != 0UL ? s->layout.count : 1UL;
    want = oc_tv_wanted_first(&s->f, s->total, s->visible);
    /* Like the painter: a held view keeps empty rows below the text. */
    floor = oc_tv_follow_floor(&s->f, want, s->visible);
    if (floor > s->total) s->total = floor;
    last_top = oc_tv_last_top(s->total, s->visible);
    s->first = want > last_top ? last_top : want;
    oc_tv_follow_scrolled(&s->f, s->first);
    oc_tv_follow_applied(&s->f, s->total, s->visible);
    /* Like the window's update_arrow after every view it sets. */
    (void)oc_tv_follow_arrow(&s->f, s->first, s->total, s->visible);
}

static void sim_init(sim *s, const char *text, unsigned long visible, size_t width)
{
    memset(s, 0, sizeof(*s));
    s->width = width;
    s->visible = visible;
    oc_tv_follow_init(&s->f);
    oc_tv_follow_set_layout(&s->f, &s->layout);
    s->text = (char *)malloc(strlen(text) + 1U);
    strcpy(s->text, text);
    fake_wrap(&s->layout, s->text, width);
    sim_apply(s);
}

static void sim_set(sim *s, const char *text, oc_tv_text kind)
{
    char *copy;
    copy = (char *)malloc(strlen(text) + 1U);
    strcpy(copy, text);
    oc_tv_follow_text(&s->f, s->text, copy, kind, s->first, s->total, s->visible);
    free(s->text);
    s->text = copy;
    fake_wrap(&s->layout, s->text, s->width);
    sim_apply(s);
}

/* The newest line by the window's own "newest" contents. */
static void sim_newest(sim *s, const char *text)
{
    oc_tv_follow_newest(&s->f);
    sim_set(s, text, OC_TV_TEXT_ANCHOR);
}

/* Explicit scroll input to first, and the window's check. */
static oc_tv_check sim_user(sim *s, unsigned long first)
{
    unsigned long want;
    oc_tv_check check;
    s->first = first;
    oc_tv_follow_user_scrolled(&s->f);
    check = oc_tv_follow_track(&s->f, s->first, s->total, s->visible, &want);
    if (check == OC_TV_CHECK_CORRECT) sim_apply(s);
    return check;
}

static void sim_resize(sim *s, size_t width, unsigned long visible)
{
    s->width = width;
    s->visible = visible;
    fake_wrap(&s->layout, s->text, width);
    oc_tv_follow_relayout(&s->f);
    sim_apply(s);
    s->f.relayout = 0;
}

static void sim_free(sim *s)
{
    free(s->text);
    free(s->layout.lines);
}

static unsigned long line_at(const sim *s, const char *needle)
{
    const char *at;
    at = strstr(s->text, needle);
    return at != NULL ? oc_tv_line_of(&s->layout, (size_t)(at - s->text)) : 9999UL;
}

static int arrow(sim *s)
{
    return oc_tv_follow_arrow(&s->f, s->first, s->total, s->visible);
}

/* "<word> <n>\n" at the end of out (C89: no snprintf). */
static void numbered(char *out, const char *word, unsigned int n)
{
    char digits[12];
    unsigned int used;
    used = 0U;
    do {
        digits[used++] = (char)('0' + n % 10U);
        n /= 10U;
    } while (n != 0U && used < sizeof(digits));
    strcat(out, word);
    strcat(out, " ");
    out += strlen(out);
    while (used > 0U) *out++ = digits[--used];
    *out++ = '\n';
    *out = '\0';
}

/* A transcript of n numbered lines, then the user's message. */
static void history_text(char *out, unsigned int lines)
{
    unsigned int i;
    out[0] = '\0';
    strcat(out, "Assistant:\n");
    for (i = 0U; i < lines; i++) numbered(out, "old line", i);
    strcat(out, "\nYou:\nplease explain\n\n");
}

static void reply_lines(char *out, const char *base, const char *speaker, unsigned int lines)
{
    unsigned int i;
    strcpy(out, base);
    strcat(out, speaker);
    strcat(out, ":\n");
    for (i = 0U; i < lines; i++) numbered(out, "reply line", i);
}

static void test_line_of_and_relocate(void)
{
    oc_transcript_layout layout;
    const char *text;
    memset(&layout, 0, sizeof(layout));
    CHECK(oc_tv_line_of(&layout, 5U) == 0UL);
    CHECK(oc_tv_line_of(NULL, 5U) == 0UL);
    text = "ab\n#P3\ncd\nefghijkl\n";
    fake_wrap(&layout, text, 4U);
    /* ab | #P3 | 3 rows (start 6) | cd | efgh | ijkl | "" */
    CHECK(layout.count == 9UL);
    CHECK(oc_tv_line_of(&layout, 0U) == 0UL);
    CHECK(oc_tv_line_of(&layout, 2U) == 0UL);
    CHECK(oc_tv_line_of(&layout, 3U) == 1UL);
    /* The figure's rows share the start 6: the first row. */
    CHECK(oc_tv_line_of(&layout, 6U) == 2UL);
    CHECK(oc_tv_line_of(&layout, 7U) == 5UL);
    CHECK(oc_tv_line_of(&layout, 14U) == 7UL);
    CHECK(oc_tv_line_of(&layout, 999U) == 8UL);
    free(layout.lines);

    CHECK(oc_tv_common_prefix("abc", "abd") == 2U);
    CHECK(oc_tv_common_prefix("abc", "abc") == 3U);
    CHECK(oc_tv_common_prefix(NULL, "abc") == 0U);
    CHECK(oc_tv_line_start("ab\ncd", 4U) == 3U);
    CHECK(oc_tv_line_start("ab\ncd", 3U) == 3U);
    CHECK(oc_tv_line_start("abcd", 3U) == 0U);
    /* Text added below: unchanged. */
    CHECK(oc_tv_relocate("one\ntwo\n", "one\ntwo\nthree\n", 4U) == 4U);
    /* Text inserted above (an older page): moved by its length. */
    CHECK(oc_tv_relocate("M\none\ntwo\n", "M\nzero\none\ntwo\n", 6U) == 11U);
    /* Shrunk: clamped. */
    CHECK(oc_tv_relocate("one\ntwo\n", "one\n", 8U) == 4U);
    /* The bytes before it re-found after a change above and below. */
    CHECK(oc_tv_relocate(
        "Head A\nYou (waiting):\nthe question about the smart scrolling\n\nAssistant (live):\npart",
        "Head B\nYou:\nthe question about the smart scrolling\n\nAssistant:\npart and more\n\n",
        (size_t)strlen("Head A\nYou (waiting):\nthe question about the smart scrolling\n\n")) ==
        strlen("Head B\nYou:\nthe question about the smart scrolling\n\n"));
    /* Nothing re-found: the start of the first changed line, never later. */
    CHECK(oc_tv_relocate("aaaa\nbbbbbbbbbbbb\nX", "aaaa\nccccccccccccc\nY", 18U) == 5U);
    CHECK(oc_tv_relocate(NULL, "abc", 2U) == 0U);
    CHECK(oc_tv_relocate("abc", NULL, 2U) == 0U);
}

/* A long streamed reply: followed until its first line is the top, then
 * held while it grows; the arrow shows text below until the bottom. */
static void test_smart_follow_long_stream(void)
{
    static char base[4096];
    static char text[8192];
    sim s;
    unsigned int n;
    unsigned long heading;
    history_text(base, 30U);
    sim_init(&s, base, 10UL, 60U);
    CHECK(s.f.follow && s.first == oc_tv_last_top(s.total, 10UL));
    for (n = 1U; n <= 40U; n++) {
        reply_lines(text, base, "Assistant (live)", n);
        sim_set(&s, text, n == 1U ? OC_TV_TEXT_REPLY : OC_TV_TEXT_MORE);
        heading = line_at(&s, "Assistant (live):");
        /* Never past the reply's first line. */
        CHECK(s.first <= heading);
        if (heading > oc_tv_last_top(s.total, s.visible)) {
            CHECK(s.first == oc_tv_last_top(s.total, s.visible));
            CHECK(!arrow(&s));
        } else {
            CHECK(s.first == heading);
        }
    }
    CHECK(s.f.pin && s.first == heading && s.first < oc_tv_last_top(s.total, s.visible));
    CHECK(arrow(&s));
    /* The live entry becomes the final one ("Assistant:"), then the
     * history refresh replaces local entries with stored messages. */
    reply_lines(text, base, "Assistant", 41U);
    strcat(text, "\n");
    sim_set(&s, text, OC_TV_TEXT_MORE);
    CHECK(s.first == line_at(&s, "Assistant:\nreply line 0"));
    {
        static char refreshed[8192];
        static char base2[4096];
        unsigned int i;
        /* The stored history renders the user's own message the same,
         * the marker at the top changed. */
        strcpy(base2, "Beginning of the conversation\n\n");
        strcat(base2, base);
        reply_lines(refreshed, base2, "Assistant", 41U);
        strcat(refreshed, "\nAssistant:\ncommentary after\n\n");
        sim_set(&s, refreshed, OC_TV_TEXT_MORE);
        CHECK(s.first == line_at(&s, "Assistant:\nreply line 0"));
        CHECK(arrow(&s));
        /* The reader pages down by hand: a reader now, the reply's top is
         * gone from the view; more text arrives and the view stays. */
        CHECK(sim_user(&s, s.first + 5UL) == OC_TV_CHECK_USER);
        CHECK(!s.f.follow && s.f.pin && s.f.read);
        i = (unsigned int)s.first;
        strcat(refreshed, "Assistant:\nyet another\n\n");
        sim_set(&s, refreshed, OC_TV_TEXT_MORE);
        CHECK(s.first == (unsigned long)i && arrow(&s));
        /* At the bottom again: following, the arrow is gone ... */
        CHECK(sim_user(&s, oc_tv_last_top(s.total, s.visible)) == OC_TV_CHECK_USER);
        CHECK(s.f.follow && !s.f.pin && !arrow(&s));
        /* ... and more of the same reply follows to the newest line. */
        strcat(refreshed, "one more line\n");
        sim_set(&s, refreshed, OC_TV_TEXT_MORE);
        CHECK(s.first == oc_tv_last_top(s.total, s.visible) && !arrow(&s));
    }
    sim_free(&s);
}

/* One large first chunk and a whole reply without streaming. */
static void test_smart_follow_single_chunk(void)
{
    static char base[4096];
    static char text[8192];
    sim s;
    history_text(base, 30U);
    sim_init(&s, base, 10UL, 60U);
    reply_lines(text, base, "Assistant (live)", 50U);
    sim_set(&s, text, OC_TV_TEXT_REPLY);
    CHECK(s.first == line_at(&s, "Assistant (live):"));
    CHECK(arrow(&s));
    sim_free(&s);
    /* No live reply: the final entry arrives at once. */
    sim_init(&s, base, 10UL, 60U);
    reply_lines(text, base, "Assistant", 50U);
    strcat(text, "\n");
    sim_set(&s, text, OC_TV_TEXT_REPLY);
    CHECK(s.first == line_at(&s, "Assistant:\nreply line 0"));
    CHECK(arrow(&s));
    sim_free(&s);
}

/* A short reply simply follows; the next reply after it is pinned anew. */
static void test_smart_follow_short(void)
{
    static char base[4096];
    static char text[8192];
    sim s;
    history_text(base, 30U);
    sim_init(&s, base, 10UL, 60U);
    reply_lines(text, base, "Assistant", 3U);
    strcat(text, "\n");
    sim_set(&s, text, OC_TV_TEXT_REPLY);
    CHECK(s.first == oc_tv_last_top(s.total, s.visible) && !arrow(&s));
    /* The window ends the reply once its run ended (1.0.16). */
    oc_tv_follow_reply_done(&s.f);
    /* Another reply (another client's, a cron message) of 30 lines. */
    strcpy(base, text);
    reply_lines(text, base, "Assistant", 30U);
    sim_set(&s, text, OC_TV_TEXT_REPLY);
    CHECK(s.first == oc_tv_line_of(&s.layout, strlen(base)) && arrow(&s));
    oc_tv_follow_reply_done(&s.f);
    /* A third reply while the second is held: the view stays. */
    {
        unsigned long held;
        held = s.first;
        strcat(text, "\nAssistant:\nthird\n");
        sim_set(&s, text, OC_TV_TEXT_REPLY);
        CHECK(s.first == held && arrow(&s));
    }
    /* A transcript shorter than the view stays at the top. */
    sim_free(&s);
    sim_init(&s, "You:\nhi\n\n", 10UL, 60U);
    sim_set(&s, "You:\nhi\n\nAssistant:\nhello\n", OC_TV_TEXT_REPLY);
    CHECK(s.first == 0UL && !arrow(&s));
    sim_free(&s);
}

/* The reader scrolled up before the reply: nothing moves. */
static void test_smart_follow_reader_first(void)
{
    static char base[4096];
    static char text[8192];
    sim s;
    unsigned int n;
    history_text(base, 30U);
    sim_init(&s, base, 10UL, 60U);
    CHECK(sim_user(&s, 5UL) == OC_TV_CHECK_USER && !s.f.follow && s.f.read);
    CHECK(!arrow(&s));
    for (n = 1U; n <= 20U; n++) {
        reply_lines(text, base, "Assistant (live)", n);
        sim_set(&s, text, n == 1U ? OC_TV_TEXT_REPLY : OC_TV_TEXT_MORE);
        CHECK(s.first == 5UL);
    }
    CHECK(!s.f.pin && arrow(&s));
    /* The jump of the arrow: the newest line again, no arrow. */
    oc_tv_follow_bottom(&s.f);
    sim_apply(&s);
    CHECK(s.first == oc_tv_last_top(s.total, s.visible) && !arrow(&s));
    reply_lines(text, base, "Assistant (live)", 21U);
    sim_set(&s, text, OC_TV_TEXT_MORE);
    CHECK(s.first == oc_tv_last_top(s.total, s.visible));
    sim_free(&s);
}

/* Scrolling while the reply is followed, before it is held. */
static void test_smart_follow_scroll_during(void)
{
    static char base[4096];
    static char text[8192];
    sim s;
    unsigned long first;
    history_text(base, 30U);
    sim_init(&s, base, 10UL, 60U);
    reply_lines(text, base, "Assistant (live)", 4U);
    sim_set(&s, text, OC_TV_TEXT_REPLY);
    CHECK(s.f.pin && s.first == oc_tv_last_top(s.total, s.visible));
    /* Up two lines: a reader (the pin is parked). */
    first = s.first - 2UL;
    CHECK(sim_user(&s, first) == OC_TV_CHECK_USER && !s.f.follow && s.f.read);
    reply_lines(text, base, "Assistant (live)", 30U);
    sim_set(&s, text, OC_TV_TEXT_MORE);
    CHECK(s.first == first && arrow(&s));
    /* Back at the bottom the reply's start has scrolled away: the pin is
     * dropped and plain following resumes. */
    CHECK(sim_user(&s, oc_tv_last_top(s.total, s.visible)) == OC_TV_CHECK_USER);
    CHECK(s.f.follow && !s.f.pin && !arrow(&s));
    sim_free(&s);
    /* Back to the bottom while the reply's start is still in view: the
     * pin stays and the reply is still held at its start. */
    sim_init(&s, base, 10UL, 60U);
    reply_lines(text, base, "Assistant (live)", 3U);
    sim_set(&s, text, OC_TV_TEXT_REPLY);
    CHECK(sim_user(&s, s.first - 1UL) == OC_TV_CHECK_USER && !s.f.follow);
    reply_lines(text, base, "Assistant (live)", 5U);
    sim_set(&s, text, OC_TV_TEXT_MORE);
    CHECK(!s.f.follow && arrow(&s));
    CHECK(sim_user(&s, oc_tv_last_top(s.total, s.visible)) == OC_TV_CHECK_USER);
    CHECK(s.f.follow && s.f.pin && !arrow(&s));
    reply_lines(text, base, "Assistant (live)", 30U);
    sim_set(&s, text, OC_TV_TEXT_MORE);
    CHECK(s.first == line_at(&s, "Assistant (live):") && arrow(&s));
    sim_free(&s);
}

/* A rewrap keeps the pinned start and the reader's line. */
static void test_smart_follow_relayout(void)
{
    static char base[4096];
    static char text[8192];
    sim s;
    unsigned int i;
    history_text(base, 30U);
    strcat(base, "");
    sim_init(&s, base, 10UL, 60U);
    strcpy(text, base);
    strcat(text, "Assistant (live):\n");
    /* Long wrapped paragraphs and a code-like block. */
    for (i = 0U; i < 12U; i++)
        strcat(text, "a long paragraph that is wrapped into several visual lines here\n");
    strcat(text, "\035    indented code line\n#P2 picture\n");
    sim_set(&s, text, OC_TV_TEXT_REPLY);
    CHECK(s.first == line_at(&s, "Assistant (live):"));
    sim_resize(&s, 20U, 7UL);
    CHECK(s.first == line_at(&s, "Assistant (live):"));
    sim_resize(&s, 200U, 30UL);
    /* Everything of the reply fits now: the bottom, start still in view. */
    CHECK(s.first == oc_tv_last_top(s.total, s.visible));
    CHECK(s.first <= line_at(&s, "Assistant (live):"));
    sim_resize(&s, 30U, 8UL);
    CHECK(s.first == line_at(&s, "Assistant (live):"));
    /* A reader inside a wrapped paragraph keeps that paragraph's byte. */
    CHECK(sim_user(&s, s.first + 3UL) == OC_TV_CHECK_USER && s.f.read);
    {
        size_t byte;
        byte = (size_t)s.layout.lines[s.first].start;
        sim_resize(&s, 45U, 8UL);
        CHECK(s.layout.lines[s.first].start <= byte);
        CHECK(s.first + 1UL >= s.layout.count ||
            (size_t)s.layout.lines[s.first + 1UL].start > byte);
    }
    sim_free(&s);
}

/* Another chat, a new or cleared one, the user's own message. */
static void test_smart_follow_newest(void)
{
    static char base[4096];
    static char text[8192];
    sim s;
    history_text(base, 30U);
    sim_init(&s, base, 10UL, 60U);
    reply_lines(text, base, "Assistant", 40U);
    sim_set(&s, text, OC_TV_TEXT_REPLY);
    CHECK(s.f.pin && arrow(&s));
    sim_newest(&s, "Loading the conversation...\n");
    CHECK(s.f.follow && !s.f.pin && !s.f.read && !arrow(&s));
    sim_newest(&s, text);
    CHECK(s.first == oc_tv_last_top(s.total, s.visible) && !s.f.pin);
    /* A reader in another chat is not carried over either. */
    CHECK(sim_user(&s, 3UL) == OC_TV_CHECK_USER && s.f.read);
    sim_newest(&s, base);
    CHECK(s.f.follow && !s.f.read && s.first == oc_tv_last_top(s.total, s.visible));
    /* An older page above a pinned reply leaves it where it is. */
    reply_lines(text, base, "Assistant (live)", 40U);
    sim_set(&s, text, OC_TV_TEXT_REPLY);
    {
        static char older[12288];
        unsigned long before;
        before = s.first;
        strcpy(older, "Older:\nmessage a\nmessage b\nmessage c\n\n");
        strcat(older, text);
        sim_set(&s, older, OC_TV_TEXT_ANCHOR);
        CHECK(s.first == before + 5UL);
        CHECK(s.first == line_at(&s, "Assistant (live):"));
    }
    sim_free(&s);
}

/*
 * A realistic run (tests/scroll_fixture.h, 1.0.16): every intermediate
 * view and every window check. Once the reply's first line is the top it
 * stays the top through the stream, the tail merges, the final entry and
 * the history refresh; before that the view never moves back; it never
 * goes past the reply's first line.
 */
static void stable_reader_variant(int variant)
{
    static sf_fixture fixture;
    sim s;
    unsigned int i;
    int started;
    int held;
    long last_pos;
    unsigned int moves_back;
    unsigned int past;
    unsigned int unheld;
    sf_build(&fixture, variant);
    CHECK(fixture.count > 40U);
    sim_init(&s, "", SF_VISIBLE, SF_WIDTH);
    started = 0;
    held = 0;
    last_pos = 0L;
    moves_back = 0U;
    past = 0U;
    unheld = 0U;
    for (i = 0U; i < fixture.count; i++) {
        const sf_step *step;
        size_t start;
        unsigned long heading;
        long pos;
        step = &fixture.steps[i];
        if (step->action == SF_STEP_NEWEST) {
            sim_newest(&s, step->text);
        } else if (step->action == SF_STEP_DONE) {
            oc_tv_follow_reply_done(&s.f);
        } else if (step->action == SF_STEP_TICK) {
            unsigned long want;
            unsigned long before;
            before = s.first;
            if (oc_tv_follow_track(&s.f, s.first, s.total, s.visible, &want) ==
                    OC_TV_CHECK_CORRECT)
                sim_apply(&s);
            oc_tv_follow_tracked(&s.f, 0, 1);
            /* A redraw or window check alone never moves the view. */
            CHECK(s.first == before);
        } else {
            sim_set(&s, step->text, step->kind);
        }
        if (step->kind == OC_TV_TEXT_REPLY && !started) {
            started = 1;
            last_pos = s.first < s.layout.count ? (long)s.layout.lines[s.first].start -
                (long)sf_reply_start(&fixture, s.text) : 0L;
        }
        if (!started || s.text == NULL) continue;
        start = sf_reply_start(&fixture, s.text);
        heading = oc_tv_line_of(&s.layout, start);
        pos = s.first < s.layout.count
            ? (long)s.layout.lines[s.first].start - (long)start : 0L;
        if (s.first > heading) past++;
        if (pos < last_pos) moves_back++;
        if (held && s.first != heading) unheld++;
        if (s.first == heading) held = 1;
        last_pos = pos;
    }
    CHECK(held);
    CHECK(past == 0U);
    CHECK(moves_back == 0U);
    CHECK(unheld == 0U);
    /* Held at the start, the rest of the reply is below: the arrow. */
    CHECK(s.f.follow && s.first == oc_tv_line_of(&s.layout, sf_reply_start(&fixture, s.text)));
    CHECK(arrow(&s));
    /* The reader scrolls down by hand: that wins, nothing pulls back. */
    CHECK(sim_user(&s, s.first + 4UL) == OC_TV_CHECK_USER && !s.f.follow);
    {
        unsigned long reader;
        reader = s.first;
        sim_set(&s, fixture.steps[fixture.count - 2U].text, OC_TV_TEXT_REPLY);
        CHECK(s.first == reader);
    }
    /* The arrow: to the newest line, following plainly. */
    oc_tv_follow_bottom(&s.f);
    sim_apply(&s);
    CHECK(s.first == oc_tv_last_top(s.total, s.visible) && !arrow(&s));
    sim_free(&s);
    sf_free(&fixture);
}

static void test_stable_reader_realistic(void)
{
    stable_reader_variant(0);
    stable_reader_variant(1);
    stable_reader_variant(2);
}

/* The live text shrinks while held (the final replace): no move, empty
 * rows below; the user's scroll ends the hold. */
static void test_hold_shrink(void)
{
    static char base[4096];
    static char text[8192];
    sim s;
    unsigned long heading;
    history_text(base, 30U);
    sim_init(&s, base, 10UL, 60U);
    reply_lines(text, base, "Assistant (live)", 25U);
    sim_set(&s, text, OC_TV_TEXT_REPLY);
    heading = line_at(&s, "Assistant (live):");
    CHECK(s.first == heading && s.f.hold);
    reply_lines(text, base, "Assistant (live)", 3U);
    sim_set(&s, text, OC_TV_TEXT_MORE);
    CHECK(s.first == heading && s.total == heading + 10UL);
    CHECK(oc_tv_follow_floor(&s.f, s.first, s.visible) == heading + 10UL);
    CHECK(!arrow(&s));
    /* Growing again: still the same top. */
    reply_lines(text, base, "Assistant (live)", 40U);
    sim_set(&s, text, OC_TV_TEXT_MORE);
    CHECK(s.first == heading && arrow(&s));
    /* The reader scrolls: no hold, no floor. */
    CHECK(sim_user(&s, heading - 2UL) == OC_TV_CHECK_USER && !s.f.hold);
    CHECK(oc_tv_follow_floor(&s.f, s.first, s.visible) == 0UL);
    /* Back at the bottom during the reply: holds from there again. */
    CHECK(sim_user(&s, oc_tv_last_top(s.total, s.visible)) == OC_TV_CHECK_USER);
    CHECK(s.f.follow && s.f.hold);
    {
        unsigned long bottom;
        bottom = s.first;
        /* Shorter again (its top line still there), then longer. */
        reply_lines(text, base, "Assistant (live)", 35U);
        sim_set(&s, text, OC_TV_TEXT_MORE);
        CHECK(s.first == bottom);
        /* Longer: the start scrolled away before, so it follows plainly. */
        reply_lines(text, base, "Assistant (live)", 45U);
        sim_set(&s, text, OC_TV_TEXT_MORE);
        CHECK(s.first == oc_tv_last_top(s.total, s.visible) && s.first > bottom);
        /* Its top line removed: the last line stays at the top. */
        reply_lines(text, base, "Assistant (live)", 20U);
        sim_set(&s, text, OC_TV_TEXT_MORE);
        CHECK(s.first == s.layout.count - 1UL);
    }
    /* Newest contents end everything. */
    sim_newest(&s, base);
    CHECK(!s.f.hold && !s.f.reply && s.first == oc_tv_last_top(s.total, s.visible));
    sim_free(&s);
}

/* 1.0.19 oc_tv_relocate, byte for byte: the reference for #32. */
static size_t ref_relocate(const char *old_text, const char *new_text, size_t offset)
{
    size_t old_length;
    size_t new_length;
    size_t prefix;
    size_t suffix;
    size_t context;
    const char *wanted;
    if (new_text == NULL) return 0U;
    new_length = strlen(new_text);
    if (old_text == NULL) return 0U;
    old_length = strlen(old_text);
    if (offset > old_length) offset = old_length;
    prefix = oc_tv_common_prefix(old_text, new_text);
    if (offset <= prefix) return offset;
    /* Everything from offset on unchanged: moved by what changed above. */
    suffix = 0U;
    while (suffix < old_length - prefix && suffix < new_length - prefix &&
            old_text[old_length - 1U - suffix] == new_text[new_length - 1U - suffix])
        suffix++;
    if (old_length - offset <= suffix) return new_length - (old_length - offset);
    /* Else after the bytes before it, where they end nearest to it. */
    context = offset > OC_TV_CONTEXT ? OC_TV_CONTEXT : offset;
    wanted = old_text + offset - context;
    if (context >= 8U && new_length >= context) {
        const char *at;
        const char *last;
        size_t best;
        size_t best_distance;
        int found;
        found = 0;
        best = 0U;
        best_distance = 0U;
        at = new_text;
        last = new_text + (new_length - context);
        while (at <= last) {
            at = (const char *)memchr(at, (unsigned char)wanted[0], (size_t)(last - at) + 1U);
            if (at == NULL) break;
            if (memcmp(at, wanted, context) == 0) {
                size_t end;
                size_t distance;
                end = (size_t)(at - new_text) + context;
                distance = end > offset ? end - offset : offset - end;
                if (!found || distance < best_distance) {
                    found = 1;
                    best = end;
                    best_distance = distance;
                }
            }
            at++;
        }
        if (found) return best;
    }
    return oc_tv_line_start(new_text, prefix);
}

/* 1.0.19 oc_tv_selection_keep's test (start < end). */
static int ref_keeps(const char *old_text, const char *new_text, size_t end)
{
    return old_text != NULL && strlen(new_text) >= end && memcmp(old_text, new_text, end) == 0;
}

/* #32: the change measured once gives what every step measured itself. */
static void test_change_once(void)
{
    static const char *const texts[] = {
        "",
        "You:\nHallo\n",
        "You:\nHallo\n\nAssistant:\nAntwort eins zwei drei vier fuenf sechs sieben\n",
        "You:\nHallo\n\nAssistant:\nAntwort eins zwei drei vier fuenf sechs sieben acht\n",
        "Older page\n\nYou:\nHallo\n\nAssistant:\nAntwort eins zwei drei vier fuenf sechs sieben\n",
        "You:\nHallo\n\nAssistant (live):\nAntwort eins zwei drei vier fuenf sechs sieben\n",
        "aaaa", "aaaaaa", "abab abab abab abab abab abab abab abab abab abab abab\n",
        "abab abab abab abXb abab abab abab abab abab abab abab\n"
    };
    unsigned int count;
    unsigned int i;
    unsigned int j;
    count = (unsigned int)(sizeof(texts) / sizeof(texts[0]));
    for (i = 0U; i < count; i++) {
        for (j = 0U; j < count; j++) {
            const char *old_text;
            const char *new_text;
            oc_tv_change change;
            size_t offset;
            size_t prefix;
            size_t suffix;
            size_t old_length;
            size_t new_length;
            old_text = texts[i];
            new_text = texts[j];
            old_length = strlen(old_text);
            new_length = strlen(new_text);
            oc_tv_change_of(&change, old_text, new_text);
            prefix = 0U;
            while (prefix < old_length && prefix < new_length && old_text[prefix] == new_text[prefix])
                prefix++;
            suffix = 0U;
            while (suffix < old_length - prefix && suffix < new_length - prefix &&
                    old_text[old_length - 1U - suffix] == new_text[new_length - 1U - suffix])
                suffix++;
            CHECK(change.old_length == old_length && change.new_length == new_length);
            CHECK(change.prefix == prefix && change.suffix == suffix);
            for (offset = 0U; offset <= old_length + 2U; offset++) {
                CHECK(oc_tv_relocate_with(&change, old_text, new_text, offset) ==
                    ref_relocate(old_text, new_text, offset));
                CHECK(oc_tv_relocate(old_text, new_text, offset) ==
                    ref_relocate(old_text, new_text, offset));
            }
            for (offset = 1U; offset <= old_length; offset++) {
                oc_tv_selection selection;
                memset(&selection, 0, sizeof(selection));
                selection.start = offset - 1U;
                selection.end = offset;
                CHECK(oc_tv_selection_keep_with(&selection, &change) ==
                    ref_keeps(old_text, new_text, offset));
                CHECK(ref_keeps(old_text, new_text, offset) ?
                    selection.end == offset : selection.end == 0U);
            }
        }
    }
    /* No old text: nothing in common, every offset to 0. */
    {
        oc_tv_change change;
        oc_tv_selection selection;
        oc_tv_change_of(&change, NULL, "abc");
        CHECK(change.old_length == 0U && change.new_length == 3U && change.prefix == 0U &&
            change.suffix == 0U);
        CHECK(oc_tv_relocate_with(&change, NULL, "abc", 2U) == 0U);
        memset(&selection, 0, sizeof(selection));
        selection.end = 2U;
        CHECK(!oc_tv_selection_keep_with(&selection, &change) && selection.end == 0U);
        oc_tv_change_of(&change, "abc", NULL);
        CHECK(change.new_length == 0U && change.prefix == 0U && change.suffix == 0U);
    }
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
    test_line_of_and_relocate();
    test_smart_follow_long_stream();
    test_smart_follow_single_chunk();
    test_smart_follow_short();
    test_smart_follow_reader_first();
    test_smart_follow_scroll_during();
    test_smart_follow_relayout();
    test_smart_follow_newest();
    test_stable_reader_realistic();
    test_hold_shrink();
    test_change_once();
    if (failures != 0U) {
        printf("test_transcript_view: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_transcript_view: all %u checks passed\n", checks);
    return 0;
}
