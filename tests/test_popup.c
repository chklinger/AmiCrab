#include <stdio.h>
#include <string.h>

#include "openclaw/oc_popup.h"

/*
 * Characterization of the sidebar pop-up menu as run_popup, popup_item_at,
 * draw_popup and context_row in src/openclaw_app.c decided inline up to
 * 0.9.18: placement on the screen, the entry under the pointer, how
 * buttons, keys, deactivation and the 30 s timeout end the menu, and the
 * strict row resolution of a right click on the session tree.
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

static void test_place(void)
{
    oc_popup_place place;
    long widths[3];
    widths[0] = 80L;
    widths[1] = 40L;
    widths[2] = 500L;
    /* Topaz 8 (line 12): the title row is centred on the pointer. */
    CHECK(oc_popup_place_at(&place, 8, 100L, widths, 1U, 300L, 200L, 640L, 256L));
    CHECK(place.line == 12);
    CHECK(place.width == 112L);       /* title 100 + 12 beats item 80 + 20 */
    CHECK(place.height == 32L);       /* 12 * 2 + 8 */
    CHECK(place.left == 296L && place.top == 194L);
    /* A wide entry sets the width. */
    CHECK(oc_popup_place_at(&place, 8, 10L, widths, 2U, 0L, 0L, 640L, 256L));
    CHECK(place.width == 100L && place.height == 44L);
    /* At the screen's top-left corner it is clamped to 0. */
    CHECK(place.left == 0L && place.top == 0L);
    /* Near the bottom-right corner it moves left and up to stay visible. */
    CHECK(oc_popup_place_at(&place, 8, 100L, widths, 1U, 630L, 250L, 640L, 256L));
    CHECK(place.left == 528L && place.top == 224L);
    /* Wider than the screen: full width at the left edge. */
    widths[0] = 900L;
    CHECK(oc_popup_place_at(&place, 11, 10L, widths, 1U, 50L, 20L, 640L, 512L));
    CHECK(place.width == 640L && place.left == 0L);
    CHECK(place.line == 15 && place.top == 13L);  /* 20 - 15 / 2 */
    /* Taller than the screen: top clamps to 0 after moving up. */
    CHECK(oc_popup_place_at(&place, 100, 10L, widths, 2U, 0L, 50L, 640L, 200L));
    CHECK(place.height == 320L && place.top == 0L);
    /* No entries, or more than the menu holds: no menu. */
    CHECK(!oc_popup_place_at(&place, 8, 10L, widths, 0U, 0L, 0L, 640L, 256L));
    CHECK(!oc_popup_place_at(&place, 8, 10L, widths, OC_POPUP_ITEMS + 1U, 0L, 0L, 640L, 256L));
    CHECK(oc_popup_place_at(&place, 8, 10L, widths, OC_POPUP_ITEMS, 0L, 0L, 640L, 256L));
}

static void test_items(void)
{
    /* line 12: title row 3..14, separator at 15, entry 0 from y 17. */
    CHECK(oc_popup_item_top(12, 0U) == 17);
    CHECK(oc_popup_item_top(12, 1U) == 29);
    CHECK(oc_popup_item_at(112L, 10, 16, 12, 2U) == -1);
    CHECK(oc_popup_item_at(112L, 10, 17, 12, 2U) == 0);
    CHECK(oc_popup_item_at(112L, 10, 28, 12, 2U) == 0);
    CHECK(oc_popup_item_at(112L, 10, 29, 12, 2U) == 1);
    CHECK(oc_popup_item_at(112L, 10, 40, 12, 2U) == 1);
    CHECK(oc_popup_item_at(112L, 10, 41, 12, 2U) == -1);
    CHECK(oc_popup_item_at(112L, 10, 29, 12, 1U) == -1);
    /* The 2-pixel frame on both sides is no entry. */
    CHECK(oc_popup_item_at(112L, 1, 20, 12, 1U) == -1);
    CHECK(oc_popup_item_at(112L, 2, 20, 12, 1U) == 0);
    CHECK(oc_popup_item_at(112L, 109, 20, 12, 1U) == 0);
    CHECK(oc_popup_item_at(112L, 110, 20, 12, 1U) == -1);
    /* Positions outside the window (pointer left the pop-up). */
    CHECK(oc_popup_item_at(112L, -5, 20, 12, 1U) == -1);
    CHECK(oc_popup_item_at(112L, 10, -20, 12, 1U) == -1);
    CHECK(oc_popup_item_at(112L, 10, 20, 0, 1U) == -1);
}

static void test_input(void)
{
    oc_popup_state s;
    oc_popup_start(&s);
    CHECK(s.hover == -1 && s.result == -1 && !s.done && !s.released && s.ticks == 0UL);
    CHECK(!s.interrupted);
    /* Hover changes redraw only when the entry changes. */
    CHECK(oc_popup_input(&s, OC_POPUP_MOVE, 0, 0, 0U) == 1 && s.hover == 0);
    CHECK(oc_popup_input(&s, OC_POPUP_MOVE, 0, 0, 0U) == 0);
    CHECK(oc_popup_input(&s, OC_POPUP_MOVE, -1, 1, 0U) == 1 && s.hover == -1);
    CHECK(!s.done);

    /* Right button held from the tree and released on an entry: chosen. */
    oc_popup_start(&s);
    (void)oc_popup_input(&s, OC_POPUP_MENU_UP, 0, 0, 0U);
    CHECK(s.done && s.result == 0);

    /* A quick right click (released on the title) keeps the menu open... */
    oc_popup_start(&s);
    (void)oc_popup_input(&s, OC_POPUP_MENU_UP, -1, 0, 0U);
    CHECK(!s.done && s.released);
    /* ...then a left click on an entry chooses it. */
    (void)oc_popup_input(&s, OC_POPUP_SELECT_DOWN, 0, 0, 0U);
    CHECK(!s.done);
    (void)oc_popup_input(&s, OC_POPUP_SELECT_UP, 0, 0, 0U);
    CHECK(s.done && s.result == 0);

    /* After the first release a second release off an entry cancels. */
    oc_popup_start(&s);
    (void)oc_popup_input(&s, OC_POPUP_MENU_UP, -1, 0, 0U);
    (void)oc_popup_input(&s, OC_POPUP_SELECT_UP, -1, 0, 0U);
    CHECK(s.done && s.result == -1);

    /* The right button released outside the pop-up cancels at once. */
    oc_popup_start(&s);
    (void)oc_popup_input(&s, OC_POPUP_MENU_UP, -1, 1, 0U);
    CHECK(s.done && s.result == -1 && s.released);

    /* A left release on the title before any right release stays open. */
    oc_popup_start(&s);
    (void)oc_popup_input(&s, OC_POPUP_SELECT_UP, -1, 0, 0U);
    CHECK(!s.done && !s.released);
    /* Pressing either button outside cancels, inside does not. */
    (void)oc_popup_input(&s, OC_POPUP_MENU_DOWN, -1, 0, 0U);
    CHECK(!s.done);
    (void)oc_popup_input(&s, OC_POPUP_SELECT_DOWN, -1, 1, 0U);
    CHECK(s.done && s.result == -1);
    oc_popup_start(&s);
    (void)oc_popup_input(&s, OC_POPUP_MENU_DOWN, -1, 1, 0U);
    CHECK(s.done);
    oc_popup_start(&s);
    (void)oc_popup_input(&s, OC_POPUP_OTHER_BUTTON, 0, 1, 0U);
    CHECK(!s.done);

    /* Keys: Escape cancels; Return/Enter choose the hovered entry only. */
    oc_popup_start(&s);
    (void)oc_popup_input(&s, OC_POPUP_KEY, -1, 0, OC_POPUP_KEY_RETURN);
    CHECK(!s.done);
    (void)oc_popup_input(&s, OC_POPUP_MOVE, 1, 0, 0U);
    (void)oc_popup_input(&s, OC_POPUP_KEY, 1, 0, 0xC4U); /* Return up */
    CHECK(!s.done);
    (void)oc_popup_input(&s, OC_POPUP_KEY, 1, 0, OC_POPUP_KEY_ENTER);
    CHECK(s.done && s.result == 1);
    oc_popup_start(&s);
    (void)oc_popup_input(&s, OC_POPUP_MOVE, 0, 0, 0U);
    (void)oc_popup_input(&s, OC_POPUP_KEY, 0, 0, OC_POPUP_KEY_ESCAPE);
    CHECK(s.done && s.result == -1);

    /* Losing activation cancels. */
    oc_popup_start(&s);
    (void)oc_popup_input(&s, OC_POPUP_INACTIVE, 0, 0, 0U);
    CHECK(s.done && s.result == -1);

    /* 300 ticks wait, the 301st cancels. */
    oc_popup_start(&s);
    {
        unsigned long i;
        for (i = 0UL; i < OC_POPUP_TIMEOUT_TICKS; i++)
            (void)oc_popup_input(&s, OC_POPUP_TICK, -1, 0, 0U);
    }
    CHECK(!s.done);
    (void)oc_popup_input(&s, OC_POPUP_TICK, -1, 0, 0U);
    CHECK(s.done && s.result == -1);
    /* Only an interrupt is reported as one. */
    CHECK(!s.interrupted);

    /* B-W10 #33: the own timer's deadline ends a menu that never got a
     * tick (never activated): cancelled, not reported as an interrupt. */
    oc_popup_start(&s);
    CHECK(oc_popup_input(&s, OC_POPUP_DEADLINE, -1, 0, 0U) == 0);
    CHECK(s.done && s.result == -1 && !s.interrupted);
    /* An entry under the pointer is not taken by the deadline either. */
    oc_popup_start(&s);
    (void)oc_popup_input(&s, OC_POPUP_MOVE, 0, 0, 0U);
    (void)oc_popup_input(&s, OC_POPUP_DEADLINE, 0, 0, 0U);
    CHECK(s.done && s.result == -1 && s.hover == 0);
    /* After a quick right click that kept the menu open, too. */
    oc_popup_start(&s);
    (void)oc_popup_input(&s, OC_POPUP_MENU_UP, -1, 0, 0U);
    CHECK(!s.done);
    (void)oc_popup_input(&s, OC_POPUP_DEADLINE, -1, 0, 0U);
    CHECK(s.done && s.result == -1);
    /* The deadline is the same 30 s as the tick limit (DOS ticks). */
    CHECK(OC_POPUP_DEADLINE_TICKS == 30UL * 50UL);
    CHECK(OC_POPUP_DEADLINE_TICKS / 50UL == OC_POPUP_TIMEOUT_TICKS / 10UL);
}

/* The worker's signal ends the menu at once; nothing chosen, nothing lost. */
static void test_interrupt(void)
{
    oc_popup_state s;
    oc_popup_wake wake;
    const unsigned long popup = 1UL << 9;
    const unsigned long worker = 1UL << 17;
    const unsigned long ctrl_c = 1UL << 12;
    const unsigned long timer = 1UL << 20;

    /* Right away: cancelled. */
    oc_popup_start(&s);
    CHECK(oc_popup_input(&s, OC_POPUP_INTERRUPT, -1, 0, 0U) == 0);
    CHECK(s.done && s.result == -1 && s.interrupted);
    /* An entry under the pointer is not taken... */
    oc_popup_start(&s);
    (void)oc_popup_input(&s, OC_POPUP_MOVE, 0, 0, 0U);
    (void)oc_popup_input(&s, OC_POPUP_INTERRUPT, 0, 0, 0U);
    CHECK(s.done && s.result == -1 && s.interrupted && s.hover == 0);
    /* ...nor after a quick right click that kept the menu open... */
    oc_popup_start(&s);
    (void)oc_popup_input(&s, OC_POPUP_MENU_UP, -1, 0, 0U);
    CHECK(!s.done && s.released);
    (void)oc_popup_input(&s, OC_POPUP_INTERRUPT, 0, 0, 0U);
    CHECK(s.done && s.result == -1 && s.interrupted);
    /* ...nor late in the timeout. */
    oc_popup_start(&s);
    {
        unsigned long i;
        for (i = 0UL; i < OC_POPUP_TIMEOUT_TICKS - 1UL; i++)
            (void)oc_popup_input(&s, OC_POPUP_TICK, -1, 0, 0U);
    }
    CHECK(!s.done);
    (void)oc_popup_input(&s, OC_POPUP_INTERRUPT, -1, 0, 0U);
    CHECK(s.done && s.result == -1 && s.interrupted);
    /* A fresh menu starts uninterrupted. */
    oc_popup_start(&s);
    CHECK(!s.interrupted && !s.done);

    /* Signals of one wakeup. The menu's own input alone: read it. */
    oc_popup_wake_split(&wake, popup, popup, worker | ctrl_c);
    CHECK(wake.input && !wake.interrupt && wake.repost == 0UL);
    /* The worker alone: cancel, and hand the signal back. */
    oc_popup_wake_split(&wake, worker, popup, worker | ctrl_c);
    CHECK(!wake.input && wake.interrupt && wake.repost == worker);
    /* Input and worker together: the interrupt wins, nothing is lost. */
    oc_popup_wake_split(&wake, popup | worker, popup, worker | ctrl_c);
    CHECK(wake.input && wake.interrupt && wake.repost == worker);
    /* Every interrupt signal that came is handed back. */
    oc_popup_wake_split(&wake, popup | worker | ctrl_c, popup, worker | ctrl_c);
    CHECK(wake.interrupt && wake.repost == (worker | ctrl_c));
    oc_popup_wake_split(&wake, ctrl_c, popup, worker | ctrl_c);
    CHECK(wake.interrupt && wake.repost == ctrl_c);
    /* Signals outside both masks are not the menu's to touch. */
    oc_popup_wake_split(&wake, popup | timer, popup, worker | ctrl_c);
    CHECK(wake.input && !wake.interrupt && wake.repost == 0UL);
    /* Without interrupt signals the menu behaves as before. */
    oc_popup_wake_split(&wake, popup | worker, popup, 0UL);
    CHECK(wake.input && !wake.interrupt && wake.repost == 0UL);
    /* The pop-up's own bit is never reposted, even if named twice. */
    oc_popup_wake_split(&wake, popup, popup, popup | worker);
    CHECK(wake.input && !wake.interrupt && wake.repost == 0UL);
    oc_popup_wake_split(&wake, 0UL, popup, worker);
    CHECK(!wake.input && !wake.interrupt && wake.repost == 0UL);
    /* B-W10 #33: the deadline timer's bit belongs to the menu (it is
     * passed with the pop-up's mask): never reposted to the caller, and a
     * worker signal at the same moment still wins. */
    {
        const unsigned long deadline = 1UL << 21;
        oc_popup_wake_split(&wake, deadline, popup | deadline, worker | ctrl_c);
        CHECK(wake.input && !wake.interrupt && wake.repost == 0UL);
        oc_popup_wake_split(&wake, deadline | worker, popup | deadline, worker | ctrl_c);
        CHECK(wake.interrupt && wake.repost == worker);
    }
}

/* Rows drawn by the hook: 4 rows, 10 pixels apart, from y 100, Top 0. */
static short drawn_y[4];
static short drawn_h[4];
static long drawn_top[4];

static oc_popup_rows four_rows(void)
{
    oc_popup_rows rows;
    unsigned int i;
    for (i = 0U; i < 4U; i++) {
        drawn_y[i] = (short)(100 + 10 * (int)i);
        drawn_h[i] = 10;
        drawn_top[i] = 0L;
    }
    rows.drawn_y = drawn_y;
    rows.drawn_h = drawn_h;
    rows.drawn_top = drawn_top;
    rows.count = 4UL;
    return rows;
}

/* Nodes in list order: data 1..4, none hidden. */
static int hit_at(const oc_popup_rows *rows, int x, int y, long top, long visible,
    const int *hidden, const unsigned long *data, unsigned int nodes)
{
    oc_popup_hit hit;
    unsigned int i;
    if (oc_popup_hit_begin(&hit, rows, x, y, 10, 100, 80, 150, top, visible)) {
        for (i = 0U; i < nodes; i++)
            if (!oc_popup_hit_node(&hit, hidden[i], data[i])) break;
    }
    return oc_popup_hit_row(&hit);
}

static void test_context_row(void)
{
    oc_popup_rows rows;
    int none[6] = { 0, 0, 0, 0, 0, 0 };
    unsigned long data[6] = { 1UL, 2UL, 3UL, 4UL, 0UL, 0UL };
    rows = four_rows();
    CHECK(hit_at(&rows, 20, 100, 0L, 8L, none, data, 4U) == 0);
    CHECK(hit_at(&rows, 20, 109, 0L, 8L, none, data, 4U) == 0);
    CHECK(hit_at(&rows, 20, 110, 0L, 8L, none, data, 4U) == 1);
    CHECK(hit_at(&rows, 20, 139, 0L, 8L, none, data, 4U) == 3);
    /* Below the last drawn row, still inside the tree: no row. */
    CHECK(hit_at(&rows, 20, 145, 0L, 8L, none, data, 4U) == -1);
    /* Outside the tree box or right of the drawn rows: no row. */
    CHECK(hit_at(&rows, 9, 105, 0L, 8L, none, data, 4U) == -1);
    CHECK(hit_at(&rows, 150, 105, 0L, 8L, none, data, 4U) == 0);
    CHECK(hit_at(&rows, 151, 105, 0L, 8L, none, data, 4U) == -1);
    CHECK(hit_at(&rows, 20, 99, 0L, 8L, none, data, 4U) == -1);
    CHECK(hit_at(&rows, 20, 180, 0L, 8L, none, data, 4U) == -1);
    /* An unknown Top (GetAttr failed) rules out every row. */
    CHECK(hit_at(&rows, 20, 105, -1L, 8L, none, data, 4U) == -1);
    /* Rows drawn under another Top are stale. */
    drawn_top[1] = 3L;
    CHECK(hit_at(&rows, 20, 115, 0L, 8L, none, data, 4U) == -1);
    CHECK(hit_at(&rows, 20, 125, 0L, 8L, none, data, 4U) == 2);
    rows = four_rows();
    /* A header node (data 0) between rows takes a visible slot: the rows
     * after it no longer agree with the drawn pitch. */
    {
        unsigned long with_header[5] = { 1UL, 0UL, 2UL, 3UL, 4UL };
        CHECK(hit_at(&rows, 20, 105, 0L, 8L, none, with_header, 5U) == -1);
    }
    /* Hidden children do not take a slot. */
    {
        int hidden[6] = { 0, 1, 0, 0, 0, 0 };
        unsigned long nodes[6] = { 1UL, 9UL, 2UL, 3UL, 4UL, 0UL };
        CHECK(hit_at(&rows, 20, 125, 0L, 8L, hidden, nodes, 5U) == 2);
    }
    /* "Weitere laden" (data beyond row_count) is never a target. */
    {
        unsigned long nodes[5] = { 1UL, 2UL, 3UL, 4UL, 0xFFFFUL };
        CHECK(hit_at(&rows, 20, 135, 0L, 8L, none, nodes, 5U) == 3);
    }
    /* Overlapping rows: two contain the point. */
    drawn_h[0] = 15;
    CHECK(hit_at(&rows, 20, 112, 0L, 8L, none, data, 4U) == -1);
    rows = four_rows();
    /* A row drawn off its pitch (the list moved): no target at all. */
    drawn_y[2] = 125;
    CHECK(hit_at(&rows, 20, 105, 0L, 8L, none, data, 4U) == -1);
    rows = four_rows();
    /* Scrolled: Top 2 shows nodes 3 and 4 in slots 0 and 1. */
    drawn_top[2] = 2L;
    drawn_top[3] = 2L;
    drawn_y[2] = 100;
    drawn_y[3] = 110;
    CHECK(hit_at(&rows, 20, 105, 2L, 8L, none, data, 4U) == 2);
    CHECK(hit_at(&rows, 20, 115, 2L, 8L, none, data, 4U) == 3);
    /* Slots beyond the visible count are ignored. */
    CHECK(hit_at(&rows, 20, 115, 2L, 1L, none, data, 4U) == -1);
    /* visible 0 (unknown) does not limit the slots. */
    CHECK(hit_at(&rows, 20, 115, 2L, 0L, none, data, 4U) == 3);
    rows = four_rows();
    /* A descending pitch (rows drawn bottom-up) is rejected. */
    drawn_y[0] = 130;
    drawn_y[1] = 120;
    CHECK(hit_at(&rows, 20, 125, 0L, 8L, none, data, 2U) == -1);
    /* Data 0 alone, or an empty list: nothing. */
    rows = four_rows();
    CHECK(hit_at(&rows, 20, 105, 0L, 8L, none, data + 4, 1U) == -1);
    CHECK(hit_at(&rows, 20, 105, 0L, 8L, none, data, 0U) == -1);
}

int main(void)
{
    test_place();
    test_items();
    test_input();
    test_interrupt();
    test_context_row();
    if (failures != 0U) {
        printf("test_popup: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_popup: all %u checks passed\n", checks);
    return 0;
}
