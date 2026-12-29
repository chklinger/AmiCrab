#include <stdio.h>
#include <string.h>

#include "openclaw/oc_chat_split.h"

/*
 * The chat window's movable dividers (0.9.36, oc_chat_split.h): where a
 * bar is grabbed, the guide's reversible erase/draw pairs during a drag,
 * the least sizes, one commit on release with weights that land on the
 * guide under layout.gadget's arithmetic, the double-click reset, cancel,
 * and the per-resolution store's text.
 */

/* Every 7th room and 3rd pixel on the host; fewer on an emulated 68020. */
#ifdef __VBCC__
#define SAMPLE_TOTAL_STEP 31L
#define SAMPLE_FIRST_STEP 11L
#else
#define SAMPLE_TOTAL_STEP 7L
#define SAMPLE_FIRST_STEP 3L
#endif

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

/*
 * A 760x450 window: tree group x 10..243 (234 wide), its bar zone 244..253,
 * conversation 254..749 (496 wide); transcript group y 30..329 (300 high),
 * the composer bar zone 330..341, composer 62 high.
 */
static void frame_760(oc_split_frame *frame)
{
    oc_split_axis *tree;
    oc_split_axis *composer;
    memset(frame, 0, sizeof(*frame));
    tree = &frame->bar[OC_SPLIT_TREE];
    tree->present = 1;
    tree->first_start = 10L;
    tree->first_size = 234L;
    tree->second_size = 496L;
    tree->zone_start = 244L;
    tree->zone_end = 254L;
    tree->cross_start = 12L;
    tree->cross_end = 440L;
    tree->min_first = 150L;
    tree->min_second = 270L;
    composer = &frame->bar[OC_SPLIT_COMPOSER];
    composer->present = 1;
    composer->first_start = 30L;
    composer->first_size = 300L;
    composer->second_size = 62L;
    composer->zone_start = 330L;
    composer->zone_end = 342L;
    composer->cross_start = 254L;
    composer->cross_end = 750L;
    composer->min_first = 40L;
    composer->min_second = 28L;
}

static void event_at(oc_split_event *event, oc_split_event_kind kind, long x, long y, int dbl)
{
    memset(event, 0, sizeof(*event));
    event->kind = kind;
    event->x = x;
    event->y = y;
    event->double_click = dbl;
}

static void test_hit(void)
{
    oc_split_frame frame;
    frame_760(&frame);
    CHECK(oc_split_hit(&frame, 244L, 100L) == OC_SPLIT_TREE);
    CHECK(oc_split_hit(&frame, 253L, 12L) == OC_SPLIT_TREE);
    CHECK(oc_split_hit(&frame, 254L, 100L) == OC_SPLIT_NONE);
    CHECK(oc_split_hit(&frame, 243L, 100L) == OC_SPLIT_NONE);
    CHECK(oc_split_hit(&frame, 248L, 11L) == OC_SPLIT_NONE);
    CHECK(oc_split_hit(&frame, 248L, 440L) == OC_SPLIT_NONE);
    CHECK(oc_split_hit(&frame, 400L, 330L) == OC_SPLIT_COMPOSER);
    CHECK(oc_split_hit(&frame, 400L, 341L) == OC_SPLIT_COMPOSER);
    CHECK(oc_split_hit(&frame, 400L, 342L) == OC_SPLIT_NONE);
    CHECK(oc_split_hit(&frame, 253L, 335L) == OC_SPLIT_TREE);
    CHECK(oc_split_hit(&frame, 750L, 335L) == OC_SPLIT_NONE);
    frame.bar[OC_SPLIT_TREE].present = 0;
    CHECK(oc_split_hit(&frame, 248L, 100L) == OC_SPLIT_NONE);
    CHECK(oc_split_hit(NULL, 248L, 100L) == OC_SPLIT_NONE);
}

static oc_split_weights pair(unsigned int first, unsigned int second)
{
    oc_split_weights w;
    w.first = first;
    w.second = second;
    return w;
}

static void test_weights(void)
{
    oc_split_weights w;
    long first;
    long total;
    int exact;
    int worst;
    /* layout.gadget 47.32 natively (layout_weight_probe_amiga.c, room 586):
     * floor for the first child, weights above 100 count as 100. */
    w = pair(32U, 68U);
    CHECK(oc_split_first_of(&w, 586L) == 187L);
    w = pair(99U, 100U);
    CHECK(oc_split_first_of(&w, 586L) == 291L);
    w = pair(1U, 2U);
    CHECK(oc_split_first_of(&w, 586L) == 195L);
    w = pair(13U, 7U);
    CHECK(oc_split_first_of(&w, 586L) == 380L);
    w = pair(5219U, 4781U);
    CHECK(oc_split_first_of(&w, 586L) == 293L);
    w = pair(101U, 50U);
    CHECK(oc_split_first_of(&w, 586L) == 390L);
    w = pair(1000U, 1U);
    CHECK(oc_split_first_of(&w, 586L) == 580L);
    w = pair(0U, 0U);
    CHECK(!oc_split_weights_set(&w) && oc_split_first_of(&w, 586L) == 0L);
    w = pair(0U, 5U);
    CHECK(!oc_split_weights_set(&w));
    w = pair(3U, 4U);
    CHECK(oc_split_first_of(&w, 0L) == 0L);
    CHECK(oc_split_permille(&w) == 429UL);
    /* The chosen pair lands where the guide was, at every pixel of usual
     * rooms, and keeps the guide's proportion. */
    exact = 1;
    worst = 0;
    for (total = 100L; total <= 800L; total += SAMPLE_TOTAL_STEP) {
        for (first = 20L; first < total - 20L; first += SAMPLE_FIRST_STEP) {
            long got;
            oc_split_weights_for(first, total, &w);
            got = oc_split_first_of(&w, total);
            if (w.first < 1U || w.first > 100U || w.second < 1U || w.second > 100U) exact = 0;
            if (got != first && (got - first > 1L || first - got > 1L)) exact = 0;
            if (got != first) worst++;
        }
    }
    CHECK(exact);
    printf("test_chat_split: %d of the sampled guide positions are 1 pixel off\n", worst);
    /* The candidates per sum find what a search of all 10000 pairs finds. */
    {
        int same;
        same = 1;
        for (total = 60L; total <= 1900L; total += 211L) {
            for (first = 0L; first <= total; first += 29L) {
                unsigned long best_miss;
                unsigned long a;
                oc_split_weights_for(first, total, &w);
                best_miss = 0xffffffffUL;
                for (a = 1UL; a <= 100UL; a++) {
                    unsigned long b;
                    for (b = 1UL; b <= 100UL; b++) {
                        long got;
                        unsigned long miss;
                        got = (long)((unsigned long)total * a / (a + b));
                        miss = (unsigned long)(got > first ? got - first : first - got);
                        if (miss < best_miss) best_miss = miss;
                    }
                }
                {
                    long got;
                    unsigned long miss;
                    got = oc_split_first_of(&w, total);
                    miss = (unsigned long)(got > first ? got - first : first - got);
                    if (miss != best_miss) same = 0;
                }
            }
        }
        CHECK(same);
    }
    /* Wide RTG rooms: within 2 pixels. */
    exact = 1;
    for (total = 1000L; total <= 1900L; total += 113L) {
        for (first = 100L; first < total - 100L; first += 17L) {
            long got;
            oc_split_weights_for(first, total, &w);
            got = oc_split_first_of(&w, total);
            if (got - first > 2L || first - got > 2L) exact = 0;
        }
    }
    CHECK(exact);
    /* The default proportion is found again. */
    oc_split_weights_for(187L, 586L, &w);
    CHECK(oc_split_first_of(&w, 586L) == 187L);
    oc_split_weights_for(293L, 586L, &w);
    CHECK(w.first == w.second);
    oc_split_weights_for(10L, 0L, &w);
    CHECK(w.first == 1U && w.second == 1U);
    oc_split_weights_for(-10L, 300L, &w);
    CHECK(oc_split_first_of(&w, 300L) <= 3L);
    oc_split_weights_for(900L, 300L, &w);
    CHECK(oc_split_first_of(&w, 300L) >= 297L);
    CHECK(oc_split_clamp(10L, 730L, 150L, 270L) == 150L);
    CHECK(oc_split_clamp(600L, 730L, 150L, 270L) == 460L);
    CHECK(oc_split_clamp(300L, 730L, 150L, 270L) == 300L);
    /* No room for both minimums: the first one wins, never past total. */
    CHECK(oc_split_clamp(300L, 200L, 150L, 270L) == 150L);
    CHECK(oc_split_clamp(300L, 100L, 150L, 270L) == 100L);
    CHECK(oc_split_clamp(300L, 0L, 150L, 270L) == 0L);
    CHECK(oc_split_clamp(-4L, 730L, -1L, -1L) == 0L);
}

static void test_hover(void)
{
    oc_split_ctl ctl;
    oc_split_frame frame;
    oc_split_event event;
    oc_split_plan plan;
    frame_760(&frame);
    oc_split_ctl_init(&ctl);
    event_at(&event, OC_SPLIT_EVENT_MOVE, 100L, 100L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(!plan.consumed && !plan.pointer_change);
    event_at(&event, OC_SPLIT_EVENT_MOVE, 248L, 100L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    /* Hover is not consumed: the window still sees the move. */
    CHECK(!plan.consumed && plan.pointer_change && plan.pointer == OC_SPLIT_TREE);
    event_at(&event, OC_SPLIT_EVENT_MOVE, 249L, 120L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(!plan.pointer_change);
    event_at(&event, OC_SPLIT_EVENT_MOVE, 400L, 335L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(plan.pointer_change && plan.pointer == OC_SPLIT_COMPOSER);
    event_at(&event, OC_SPLIT_EVENT_MOVE, 400L, 200L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(plan.pointer_change && plan.pointer == OC_SPLIT_NONE);
    CHECK(!plan.draw && !plan.erase && !plan.commit);
}

static void test_drag_tree(void)
{
    oc_split_ctl ctl;
    oc_split_frame frame;
    oc_split_event event;
    oc_split_plan plan;
    long shown;
    frame_760(&frame);
    oc_split_ctl_init(&ctl);
    /* Pressed 2 pixels into the zone (the tree ends at 243). */
    event_at(&event, OC_SPLIT_EVENT_PRESS, 246L, 200L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(plan.consumed && plan.trap_begin && plan.bar == OC_SPLIT_TREE);
    CHECK(plan.pointer_change && plan.pointer == OC_SPLIT_TREE);
    /* The guide in the zone's middle, no erase before the first draw. */
    CHECK(plan.draw && !plan.erase && plan.draw_at == 248L);
    CHECK(!plan.commit);
    shown = plan.draw_at;
    /* 60 pixels right: guide follows, the old one is erased first. */
    event_at(&event, OC_SPLIT_EVENT_MOVE, 306L, 200L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(plan.consumed && plan.erase && plan.erase_at == shown);
    CHECK(plan.draw && plan.draw_at == 308L && ctl.first == 294L);
    CHECK(!plan.pointer_change);
    shown = plan.draw_at;
    /* Up and down along the bar: same column, nothing drawn. */
    event_at(&event, OC_SPLIT_EVENT_MOVE, 306L, 20L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(plan.consumed && !plan.erase && !plan.draw);
    /* Far right: the conversation keeps its least width (730 - 270). */
    event_at(&event, OC_SPLIT_EVENT_MOVE, 740L, 200L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(plan.erase && plan.erase_at == shown && ctl.first == 460L);
    CHECK(plan.draw_at == 10L + 460L + 4L);
    /* Far left: the tree keeps 150. */
    event_at(&event, OC_SPLIT_EVENT_MOVE, -50L, 200L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(ctl.first == 150L && plan.draw_at == 10L + 150L + 4L);
    event_at(&event, OC_SPLIT_EVENT_MOVE, 346L, 200L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(ctl.first == 334L);
    shown = plan.draw_at;
    /* Release outside the zone: erase, one commit, pointer back. */
    event_at(&event, OC_SPLIT_EVENT_RELEASE, 346L, 200L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(plan.consumed && plan.erase && plan.erase_at == shown && !plan.draw);
    CHECK(plan.trap_end && plan.commit && !plan.reset && plan.bar == OC_SPLIT_TREE);
    CHECK(oc_split_first_of(&plan.weights, 730L) == 334L);
    CHECK(plan.pointer_change && plan.pointer == OC_SPLIT_NONE);
    CHECK(ctl.drag == OC_SPLIT_NONE && !ctl.guide_shown);
    /* A release without a drag is the window's. */
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(!plan.consumed && !plan.commit);
    /* After a drag the next press is no double click. */
    event_at(&event, OC_SPLIT_EVENT_PRESS, 248L, 200L, 1);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(plan.consumed && !plan.reset && plan.trap_begin);
}

static void test_drag_composer(void)
{
    oc_split_ctl ctl;
    oc_split_frame frame;
    oc_split_event event;
    oc_split_plan plan;
    frame_760(&frame);
    oc_split_ctl_init(&ctl);
    event_at(&event, OC_SPLIT_EVENT_PRESS, 500L, 331L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(plan.consumed && plan.bar == OC_SPLIT_COMPOSER && plan.pointer == OC_SPLIT_COMPOSER);
    CHECK(plan.draw && plan.draw_at == 335L);
    /* 100 up: the composer grows from 62 to 162. */
    event_at(&event, OC_SPLIT_EVENT_MOVE, 520L, 231L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(ctl.first == 200L && plan.draw_at == 235L);
    /* Sideways does not matter for a horizontal bar. */
    event_at(&event, OC_SPLIT_EVENT_MOVE, 100L, 231L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(!plan.draw && !plan.erase);
    /* Top: four transcript lines stay (min 40); bottom: composer min 28. */
    event_at(&event, OC_SPLIT_EVENT_MOVE, 520L, 0L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(ctl.first == 40L);
    event_at(&event, OC_SPLIT_EVENT_MOVE, 520L, 900L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(ctl.first == 362L - 28L);
    event_at(&event, OC_SPLIT_EVENT_MOVE, 520L, 231L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    event_at(&event, OC_SPLIT_EVENT_RELEASE, 520L, 231L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(plan.commit && plan.bar == OC_SPLIT_COMPOSER &&
        oc_split_first_of(&plan.weights, 362L) == 200L);
    CHECK(plan.erase && plan.erase_at == 235L);
}

static void test_click_double_cancel(void)
{
    oc_split_ctl ctl;
    oc_split_frame frame;
    oc_split_event event;
    oc_split_plan plan;
    frame_760(&frame);
    oc_split_ctl_init(&ctl);
    /* A click without a move: erased again, nothing committed. */
    event_at(&event, OC_SPLIT_EVENT_PRESS, 248L, 200L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(plan.draw);
    event_at(&event, OC_SPLIT_EVENT_RELEASE, 248L, 200L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(plan.consumed && plan.erase && plan.erase_at == 248L && !plan.commit);
    CHECK(!plan.pointer_change);
    /* Its second press within the double-click time: reset, no drag. */
    event_at(&event, OC_SPLIT_EVENT_PRESS, 249L, 200L, 1);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(plan.consumed && plan.commit && plan.reset && !oc_split_weights_set(&plan.weights));
    CHECK(plan.bar == OC_SPLIT_TREE && !plan.draw && !plan.trap_begin);
    CHECK(ctl.drag == OC_SPLIT_NONE);
    event_at(&event, OC_SPLIT_EVENT_RELEASE, 249L, 200L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(!plan.consumed && !plan.commit);
    /* A third quick press starts a new click, not another reset. */
    event_at(&event, OC_SPLIT_EVENT_PRESS, 249L, 200L, 1);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(!plan.reset && plan.trap_begin);
    event_at(&event, OC_SPLIT_EVENT_RELEASE, 249L, 200L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    /* A double click across both bars is two single clicks. */
    event_at(&event, OC_SPLIT_EVENT_PRESS, 400L, 335L, 1);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(!plan.reset && plan.bar == OC_SPLIT_COMPOSER);
    event_at(&event, OC_SPLIT_EVENT_RELEASE, 400L, 335L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    /* A press elsewhere in between breaks the pair. */
    event_at(&event, OC_SPLIT_EVENT_PRESS, 600L, 100L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(!plan.consumed);
    event_at(&event, OC_SPLIT_EVENT_PRESS, 400L, 335L, 1);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(!plan.reset && plan.trap_begin);
    /* Cancel during a drag: erased, trap restored, nothing kept. */
    event_at(&event, OC_SPLIT_EVENT_MOVE, 400L, 300L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(plan.draw && plan.draw_at == 300L);
    event_at(&event, OC_SPLIT_EVENT_CANCEL, 400L, 300L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(plan.consumed && plan.erase && plan.erase_at == 300L && plan.trap_end && !plan.commit);
    CHECK(plan.pointer_change && plan.pointer == OC_SPLIT_NONE);
    event_at(&event, OC_SPLIT_EVENT_RELEASE, 400L, 300L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(!plan.consumed && !plan.commit);
    /* A cancel without a drag is not the divider's (Esc, the menus). */
    event_at(&event, OC_SPLIT_EVENT_CANCEL, 400L, 300L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(!plan.consumed);
    /* After a cancel the next quick press is no double click. */
    event_at(&event, OC_SPLIT_EVENT_PRESS, 400L, 335L, 1);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(!plan.reset);
}

static void test_lost_and_room(void)
{
    oc_split_ctl ctl;
    oc_split_frame frame;
    oc_split_event event;
    oc_split_plan plan;
    frame_760(&frame);
    oc_split_ctl_init(&ctl);
    event_at(&event, OC_SPLIT_EVENT_PRESS, 248L, 200L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    event_at(&event, OC_SPLIT_EVENT_MOVE, 300L, 200L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    /* The window was resized under the drag: everything is dropped. */
    event_at(&event, OC_SPLIT_EVENT_LOST, 0L, 0L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(plan.erase && plan.erase_at == 300L && plan.trap_end && !plan.commit);
    CHECK(plan.pointer_change && plan.pointer == OC_SPLIT_NONE);
    CHECK(ctl.drag == OC_SPLIT_NONE && ctl.pointer == OC_SPLIT_NONE);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(!plan.erase && !plan.pointer_change && !plan.trap_end);
    /* No room for both minimums: the bar does not move. */
    frame.bar[OC_SPLIT_TREE].second_size = 100L;
    event_at(&event, OC_SPLIT_EVENT_PRESS, 248L, 200L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    event_at(&event, OC_SPLIT_EVENT_MOVE, 100L, 200L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(ctl.first == 234L && !plan.draw);
    event_at(&event, OC_SPLIT_EVENT_RELEASE, 100L, 200L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(!plan.commit && plan.erase);
    /* Nothing measured: a press is taken but starts no drag. */
    frame.bar[OC_SPLIT_TREE].first_size = 0L;
    frame.bar[OC_SPLIT_TREE].second_size = 0L;
    event_at(&event, OC_SPLIT_EVENT_PRESS, 248L, 200L, 0);
    oc_split_step(&ctl, &frame, &event, &plan);
    CHECK(plan.consumed && !plan.draw && ctl.drag == OC_SPLIT_NONE);
}

static void test_limits(void)
{
    oc_split_metrics metrics;
    oc_split_limits limits;
    /* 0.9.35 on a 800x600 Workbench with topaz 8: 760x450, composer 62. */
    metrics.window_width = 760UL;
    metrics.window_height = 450UL;
    metrics.screen_width = 800UL;
    metrics.screen_height = 600UL;
    metrics.font_height = 8U;
    metrics.transcript_min_width = 380UL;
    metrics.transcript_min_height = 250UL;
    metrics.composer_height = 62UL;
    oc_split_limits_for(&metrics, &limits);
    CHECK(limits.sidebar_min_width == 150UL);
    CHECK(limits.transcript_min_width == 253UL);
    CHECK(limits.drag_min_transcript_height == 40UL);
    CHECK(limits.transcript_min_height == 40UL);
    CHECK(limits.composer_min_height == 28UL);
    CHECK(limits.tree_bar_width == 6UL && limits.composer_bar_height == 6UL);
    CHECK(limits.guide == 2UL);
    /* Helvetica 13 on RTG. */
    metrics.font_height = 13U;
    metrics.composer_height = 67UL;
    oc_split_limits_for(&metrics, &limits);
    CHECK(limits.drag_min_transcript_height == 60UL && limits.composer_min_height == 38UL);
    /* A lores PAL AGA screen (320x256): 296x224, 0.9.35 minimums 200/24. */
    metrics.window_width = 296UL;
    metrics.window_height = 224UL;
    metrics.screen_width = 320UL;
    metrics.screen_height = 256UL;
    metrics.font_height = 8U;
    metrics.transcript_min_width = 200UL;
    metrics.transcript_min_height = 24UL;
    metrics.composer_height = 62UL;
    oc_split_limits_for(&metrics, &limits);
    CHECK(limits.sidebar_min_width == 74UL);
    CHECK(limits.transcript_min_width == 120UL);
    /* Never above 0.9.35: the window shrinks at least as far as before. */
    CHECK(limits.transcript_min_height == 24UL);
    CHECK(limits.drag_min_transcript_height == 40UL);
    CHECK(limits.tree_bar_width == 4UL && limits.composer_bar_height == 4UL);
    CHECK(limits.sidebar_min_width + limits.transcript_min_width + limits.tree_bar_width < 296UL);
    /* Hires non-interlaced 640x256. */
    metrics.window_width = 616UL;
    metrics.screen_width = 640UL;
    metrics.transcript_min_width = 308UL;
    oc_split_limits_for(&metrics, &limits);
    CHECK(limits.sidebar_min_width == 150UL && limits.transcript_min_width == 205UL);
    CHECK(limits.tree_bar_width == 6UL && limits.composer_bar_height == 4UL);
    /* A very narrow window and no font. */
    metrics.window_width = 200UL;
    metrics.font_height = 0U;
    metrics.composer_height = 20UL;
    oc_split_limits_for(&metrics, &limits);
    CHECK(limits.sidebar_min_width == 72UL);
    CHECK(limits.composer_min_height == 20UL);
}

static void test_store(void)
{
    oc_split_store store;
    oc_split_pos pos;
    char text[OC_SPLIT_STORE_TEXT_CAPACITY];
    size_t length;
    unsigned int i;
    oc_split_store_init(&store);
    oc_split_store_get(&store, 800UL, 600UL, &pos);
    CHECK(!oc_split_weights_set(&pos.tree) && !oc_split_weights_set(&pos.composer));
    memset(&pos, 0, sizeof(pos));
    pos.tree = pair(41U, 59U);
    CHECK(oc_split_store_put(&store, 800UL, 600UL, &pos));
    CHECK(!oc_split_store_put(&store, 800UL, 600UL, &pos));
    memset(&pos, 0, sizeof(pos));
    pos.composer = pair(65U, 35U);
    CHECK(oc_split_store_put(&store, 640UL, 256UL, &pos));
    CHECK(store.count == 2U && store.entries[0].width == 640UL);
    length = oc_split_store_format(&store, text, sizeof(text));
    CHECK(length == strlen(text));
    CHECK(strcmp(text, "AMICRAB-LAYOUT 1\n640x256 tree=0 chat=65:35\n800x600 tree=41:59 chat=0\n") == 0);
    {
        char small[20];
        CHECK(oc_split_store_format(&store, small, sizeof(small)) == 0U);
    }
    CHECK(oc_split_store_parse(&store, text, length) == 2U);
    oc_split_store_get(&store, 800UL, 600UL, &pos);
    CHECK(pos.tree.first == 41U && pos.tree.second == 59U && !oc_split_weights_set(&pos.composer));
    oc_split_store_get(&store, 640UL, 256UL, &pos);
    CHECK(!oc_split_weights_set(&pos.tree) && pos.composer.first == 65U && pos.composer.second == 35U);
    oc_split_store_get(&store, 640UL, 512UL, &pos);
    CHECK(!oc_split_weights_set(&pos.tree) && !oc_split_weights_set(&pos.composer));
    /* A changed resolution moves to the front; default removes it. */
    pos.tree = pair(30U, 70U);
    pos.composer = pair(50U, 50U);
    CHECK(oc_split_store_put(&store, 800UL, 600UL, &pos));
    CHECK(store.count == 2U && store.entries[0].width == 800UL && store.entries[1].width == 640UL);
    memset(&pos, 0, sizeof(pos));
    CHECK(oc_split_store_put(&store, 800UL, 600UL, &pos));
    CHECK(store.count == 1U && store.entries[0].width == 640UL);
    CHECK(!oc_split_store_put(&store, 800UL, 600UL, &pos));
    CHECK(!oc_split_store_put(&store, 0UL, 600UL, &pos));
    /* Nine resolutions: the oldest one goes. */
    oc_split_store_init(&store);
    memset(&pos, 0, sizeof(pos));
    pos.tree = pair(100U, 100U);
    pos.composer = pair(100U, 1U);
    for (i = 0U; i < 9U; i++) CHECK(oc_split_store_put(&store, 10000U + i, 10000UL, &pos));
    CHECK(store.count == OC_SPLIT_STORE_MAX);
    CHECK(store.entries[0].width == 10008UL && store.entries[OC_SPLIT_STORE_MAX - 1U].width == 10001UL);
    length = oc_split_store_format(&store, text, sizeof(text));
    CHECK(length > 0U && length < sizeof(text));
    CHECK(oc_split_store_parse(&store, text, length) == OC_SPLIT_STORE_MAX);
}

static void test_store_text(void)
{
    static const char tolerant[] =
        "AMICRAB-LAYOUT 1\r\n"
        "800x600 tree=41:59 chat=60:40 grid=3 future\r\n"
        "\n"
        "garbage line\n"
        "1024x768 tree=101:5 chat=70:30\n"
        "1024x0 tree=1:1\n"
        "x600 tree=1:1\n"
        "640x480 tree=0 chat=0\n"
        "800x600 tree=1:1 chat=1:1\n"
        "1280x1024 chat=25:75 tree=4100\n"
        "70000x600 tree=1:1\n"
        "320x256 tree=-4 chat=30:0 x=1:2:3\n"
        "320x200 tree=3:4x chat=5:6";
    oc_split_store store;
    oc_split_pos pos;
    CHECK(oc_split_store_parse(&store, tolerant, strlen(tolerant)) == 4U);
    oc_split_store_get(&store, 800UL, 600UL, &pos);
    /* The first line of a resolution wins; unknown keys are skipped. */
    CHECK(pos.tree.first == 41U && pos.tree.second == 59U && pos.composer.first == 60U);
    /* An out-of-range value is dropped, the rest of its line kept. */
    oc_split_store_get(&store, 1024UL, 768UL, &pos);
    CHECK(!oc_split_weights_set(&pos.tree) && pos.composer.first == 70U);
    oc_split_store_get(&store, 1280UL, 1024UL, &pos);
    CHECK(!oc_split_weights_set(&pos.tree) && pos.composer.second == 75U);
    oc_split_store_get(&store, 320UL, 256UL, &pos);
    CHECK(!oc_split_weights_set(&pos.tree) && !oc_split_weights_set(&pos.composer));
    oc_split_store_get(&store, 320UL, 200UL, &pos);
    CHECK(!oc_split_weights_set(&pos.tree) && pos.composer.first == 5U && pos.composer.second == 6U);
    oc_split_store_get(&store, 640UL, 480UL, &pos);
    CHECK(!oc_split_weights_set(&pos.tree) && !oc_split_weights_set(&pos.composer));
    CHECK(oc_split_store_parse(&store, "AMICRAB-LAYOUT 2\n800x600 tree=1:1\n", 34U) == 0U);
    CHECK(oc_split_store_parse(&store, "AMICRAB-LAYOUT 10\n", 18U) == 0U);
    CHECK(oc_split_store_parse(&store, "AMICRAB", 7U) == 0U);
    CHECK(oc_split_store_parse(&store, NULL, 0U) == 0U);
    CHECK(oc_split_store_parse(&store, "AMICRAB-LAYOUT 1", 16U) == 0U && store.count == 0U);
    /* Not NUL-terminated: only length bytes are read. */
    CHECK(oc_split_store_parse(&store, "AMICRAB-LAYOUT 1\n800x600 tree=41:59XXXX", 35U) == 1U);
    oc_split_store_get(&store, 800UL, 600UL, &pos);
    CHECK(pos.tree.first == 41U && pos.tree.second == 59U);
}

int main(void)
{
    test_hit();
    test_weights();
    test_hover();
    test_drag_tree();
    test_drag_composer();
    test_click_double_cancel();
    test_lost_and_room();
    test_limits();
    test_store();
    test_store_text();
    printf("test_chat_split: %u checks, %u failures\n", checks, failures);
    return failures == 0U ? 0 : 1;
}
