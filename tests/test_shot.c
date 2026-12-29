#include <stdio.h>
#include <string.h>

#include "openclaw/oc_shot.h"
#include "openclaw/oc_text_ids.h"

/*
 * The screenshot options, geometry and the order of one capture
 * (oc_shot.h). Pinned on purpose: the hotkey never opens the options and
 * reaches the capture without any step that touches the chat window; a
 * picture is only ever attached by the review's Attach. Since 0.9.37 each
 * hotkey captures its own mode at once, whatever the saved options say,
 * and the requester's Capture uses its options once while only Apply
 * yields new defaults.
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

static void test_options(void)
{
    oc_shot_options options;
    oc_shot_mode mode;
    char copy[OC_SHOT_HOTKEY_CAPACITY];
    char long_text[OC_SHOT_HOTKEY_CAPACITY + 8U];
    memset(&options, 0x5A, sizeof(options));
    oc_shot_options_defaults(&options);
    CHECK(options.mode == OC_SHOT_MODE_SCREEN);
    CHECK(options.delay == 0U && options.hide == 0 && options.hotkey_enabled == 1);
    CHECK(strcmp(options.hotkey, "ctrl alt s") == 0);
    CHECK(strcmp(options.hotkey_screen, "ctrl alt f") == 0);
    CHECK(strcmp(options.hotkey_window, "ctrl alt w") == 0);
    CHECK(strcmp(oc_shot_options_hotkey(&options, OC_SHOT_MODE_RECT), "ctrl alt s") == 0);
    CHECK(strcmp(oc_shot_options_hotkey(&options, OC_SHOT_MODE_SCREEN), "ctrl alt f") == 0);
    CHECK(strcmp(oc_shot_options_hotkey(&options, OC_SHOT_MODE_WINDOW), "ctrl alt w") == 0);
    CHECK(strcmp(oc_shot_options_hotkey(NULL, OC_SHOT_MODE_WINDOW), "") == 0);
    CHECK(oc_shot_options_hotkey_slot(&options, OC_SHOT_MODE_SCREEN) == options.hotkey_screen);
    CHECK(oc_shot_options_hotkey_slot(NULL, OC_SHOT_MODE_SCREEN) == NULL);
    /* The rectangle's key is built and checked first. */
    CHECK(oc_shot_hotkey_order[0] == OC_SHOT_MODE_RECT && oc_shot_hotkey_order[1] == OC_SHOT_MODE_SCREEN &&
        oc_shot_hotkey_order[2] == OC_SHOT_MODE_WINDOW);
    oc_shot_options_defaults(NULL);

    CHECK(strcmp(oc_shot_mode_name(OC_SHOT_MODE_SCREEN), "SCREEN") == 0);
    CHECK(strcmp(oc_shot_mode_name(OC_SHOT_MODE_WINDOW), "WINDOW") == 0);
    CHECK(strcmp(oc_shot_mode_name(OC_SHOT_MODE_RECT), "RECT") == 0);
    CHECK(strcmp(oc_shot_mode_name((oc_shot_mode)9), "SCREEN") == 0);
    mode = OC_SHOT_MODE_SCREEN;
    CHECK(oc_shot_mode_parse("RECT", &mode) == 1 && mode == OC_SHOT_MODE_RECT);
    CHECK(oc_shot_mode_parse("WINDOW", &mode) == 1 && mode == OC_SHOT_MODE_WINDOW);
    CHECK(oc_shot_mode_parse("rect", &mode) == 0 && mode == OC_SHOT_MODE_WINDOW);
    CHECK(oc_shot_mode_parse("", &mode) == 0);
    CHECK(oc_shot_mode_parse(NULL, &mode) == 0);
    CHECK(oc_shot_mode_parse("RECT", NULL) == 0);

    CHECK(oc_shot_hotkey_plausible("ctrl alt s") == 1);
    CHECK(oc_shot_hotkey_plausible("rawkey lshift f10") == 1);
    CHECK(oc_shot_hotkey_plausible("") == 0);
    CHECK(oc_shot_hotkey_plausible("   ") == 0);
    CHECK(oc_shot_hotkey_plausible(NULL) == 0);
    CHECK(oc_shot_hotkey_plausible("ctrl\nalt s") == 0);
    CHECK(oc_shot_hotkey_plausible("ctrl \xe4") == 0);
    memset(long_text, 'a', sizeof(long_text) - 1U);
    long_text[sizeof(long_text) - 1U] = '\0';
    CHECK(oc_shot_hotkey_plausible(long_text) == 0);
    long_text[OC_SHOT_HOTKEY_CAPACITY - 1U] = '\0';
    CHECK(oc_shot_hotkey_plausible(long_text) == 1);

    CHECK(oc_shot_hotkey_copy(copy, sizeof(copy), "  ctrl alt s  ") == 1);
    CHECK(strcmp(copy, "ctrl alt s") == 0);
    CHECK(oc_shot_hotkey_copy(copy, sizeof(copy), "\t") == 0 && copy[0] == '\0');
    CHECK(oc_shot_hotkey_copy(copy, 4U, "ctrl alt s") == 0 && copy[0] == '\0');
    CHECK(oc_shot_hotkey_copy(NULL, 4U, "f1") == 0);
}

static void test_geometry(void)
{
    oc_shot_rect rect;
    unsigned long w;
    unsigned long h;

    oc_shot_rect_from_drag(10L, 20L, 30L, 25L, &rect);
    CHECK(rect.left == 10L && rect.top == 20L && rect.width == 21UL && rect.height == 6UL);
    oc_shot_rect_from_drag(30L, 25L, 10L, 20L, &rect);
    CHECK(rect.left == 10L && rect.top == 20L && rect.width == 21UL && rect.height == 6UL);
    oc_shot_rect_from_drag(5L, 5L, 5L, 5L, &rect);
    CHECK(rect.width == 1UL && rect.height == 1UL);
    CHECK(oc_shot_drag_is_click(5L, 5L, 7L, 8L) == 1);
    CHECK(oc_shot_drag_is_click(5L, 5L, 9L, 5L) == 0);
    CHECK(oc_shot_drag_is_click(5L, 9L, 5L, 5L) == 0);

    rect.left = 10L; rect.top = 10L; rect.width = 100UL; rect.height = 50UL;
    CHECK(oc_shot_rect_clip(&rect, 640UL, 256UL) == 1);
    CHECK(rect.left == 10L && rect.top == 10L && rect.width == 100UL && rect.height == 50UL);
    rect.left = -20L; rect.top = -5L; rect.width = 100UL; rect.height = 50UL;
    CHECK(oc_shot_rect_clip(&rect, 640UL, 256UL) == 1);
    CHECK(rect.left == 0L && rect.top == 0L && rect.width == 80UL && rect.height == 45UL);
    rect.left = 600L; rect.top = 250L; rect.width = 100UL; rect.height = 50UL;
    CHECK(oc_shot_rect_clip(&rect, 640UL, 256UL) == 1);
    CHECK(rect.left == 600L && rect.top == 250L && rect.width == 40UL && rect.height == 6UL);
    /* Entirely outside: refused and untouched. */
    rect.left = 640L; rect.top = 0L; rect.width = 10UL; rect.height = 10UL;
    CHECK(oc_shot_rect_clip(&rect, 640UL, 256UL) == 0 && rect.left == 640L);
    rect.left = -10L; rect.top = 0L; rect.width = 10UL; rect.height = 10UL;
    CHECK(oc_shot_rect_clip(&rect, 640UL, 256UL) == 0 && rect.left == -10L);
    rect.left = 0L; rect.top = 0L; rect.width = 0UL; rect.height = 10UL;
    CHECK(oc_shot_rect_clip(&rect, 640UL, 256UL) == 0);
    rect.left = 0L; rect.top = 0L; rect.width = 10UL; rect.height = 10UL;
    CHECK(oc_shot_rect_clip(&rect, 0UL, 256UL) == 0);
    CHECK(oc_shot_rect_clip(NULL, 640UL, 256UL) == 0);
    /* The most negative start does not overflow. */
    rect.left = (long)(~0UL >> 1) * -1L - 1L; rect.top = 0L; rect.width = 5UL; rect.height = 5UL;
    CHECK(oc_shot_rect_clip(&rect, 640UL, 256UL) == 0);

    oc_shot_fit(640UL, 512UL, 1280UL, 1024UL, &w, &h);
    CHECK(w == 640UL && h == 512UL);
    oc_shot_fit(1600UL, 1200UL, 1280UL, 1024UL, &w, &h);
    CHECK(w == 1280UL && h == 960UL);
    oc_shot_fit(1280UL, 2048UL, 1280UL, 1024UL, &w, &h);
    CHECK(w == 640UL && h == 1024UL);
    oc_shot_fit(640UL, 512UL, 160UL, 120UL, &w, &h);
    CHECK(w == 150UL && h == 120UL);
    oc_shot_fit(640UL, 2UL, 16UL, 16UL, &w, &h);
    CHECK(w == 16UL && h == 1UL);
    oc_shot_fit(640UL, 512UL, 0UL, 0UL, &w, &h);
    CHECK(w == 640UL && h == 512UL);
    oc_shot_fit(0UL, 0UL, 100UL, 100UL, &w, &h);
    CHECK(w == 1UL && h == 1UL);
    oc_shot_fit(65535UL, 65535UL, 1280UL, 1024UL, &w, &h);
    CHECK(w == 1024UL && h == 1024UL);
}

static void trigger_init(oc_shot_trigger *trigger, oc_shot_origin origin, int visible)
{
    memset(trigger, 0, sizeof(*trigger));
    trigger->origin = origin;
    trigger->session_key = "agent:main:main";
    trigger->window_visible = visible;
}

/* Same key, other spelling; and which of three keys get a filter. */
static void test_hotkey_keys(void)
{
    oc_shot_options options;
    oc_shot_options used;
    unsigned int live;
    unsigned int same;
    CHECK(oc_shot_hotkey_same("ctrl alt s", "ctrl alt s") == 1);
    CHECK(oc_shot_hotkey_same("ctrl alt s", "  alt   CTRL s ") == 1);
    CHECK(oc_shot_hotkey_same("ctrl alt s", "ctrl alt f") == 0);
    CHECK(oc_shot_hotkey_same("ctrl alt s", "ctrl s") == 0);
    CHECK(oc_shot_hotkey_same("ctrl alt s", "ctrl alt s x") == 0);
    CHECK(oc_shot_hotkey_same("", "") == 0);
    CHECK(oc_shot_hotkey_same("ctrl alt s", "") == 0);
    CHECK(oc_shot_hotkey_same(NULL, "ctrl alt s") == 0);
    /* lalt and alt are different words; ParseIX decides on the Amiga. */
    CHECK(oc_shot_hotkey_same("ctrl lalt s", "ctrl alt s") == 0);

    oc_shot_options_defaults(&options);
    oc_shot_hotkey_plan(&options, &live, &same);
    CHECK(live == 7U && same == 0U);
    /* A 0.9.36 user's own key for the old hotkey stays the rectangle's;
     * the new default that equals it stays off. */
    strcpy(options.hotkey, "Ctrl Alt F");
    oc_shot_hotkey_plan(&options, &live, &same);
    CHECK(live == ((1U << OC_SHOT_MODE_RECT) | (1U << OC_SHOT_MODE_WINDOW)));
    CHECK(same == (1U << OC_SHOT_MODE_SCREEN));
    /* An empty key is off, in neither mask. */
    oc_shot_options_defaults(&options);
    options.hotkey_window[0] = '\0';
    oc_shot_hotkey_plan(&options, &live, &same);
    CHECK(live == ((1U << OC_SHOT_MODE_RECT) | (1U << OC_SHOT_MODE_SCREEN)) && same == 0U);
    /* Not plausible: skipped. */
    strcpy(options.hotkey_screen, "   ");
    oc_shot_hotkey_plan(&options, &live, &same);
    CHECK(live == (1U << OC_SHOT_MODE_RECT) && same == 0U);
    /* Window equal to screen: screen keeps it. */
    oc_shot_options_defaults(&options);
    strcpy(options.hotkey_window, "alt ctrl f");
    oc_shot_hotkey_plan(&options, &live, &same);
    CHECK(live == ((1U << OC_SHOT_MODE_RECT) | (1U << OC_SHOT_MODE_SCREEN)));
    CHECK(same == (1U << OC_SHOT_MODE_WINDOW));
    /* The global switch: nothing at all. */
    oc_shot_options_defaults(&options);
    options.hotkey_enabled = 0;
    oc_shot_hotkey_plan(&options, &live, &same);
    CHECK(live == 0U && same == 0U);
    oc_shot_hotkey_plan(NULL, &live, &same);
    CHECK(live == 0U && same == 0U);
    oc_shot_hotkey_plan(&options, NULL, NULL);

    /* What a key captures: its mode, at once, nothing hidden; the saved
     * defaults are not used and not changed. */
    oc_shot_options_defaults(&options);
    options.mode = OC_SHOT_MODE_WINDOW;
    options.delay = 7U;
    options.hide = 1;
    oc_shot_hotkey_options(&options, OC_SHOT_MODE_RECT, &used);
    CHECK(used.mode == OC_SHOT_MODE_RECT && used.delay == 0U && used.hide == 0);
    CHECK(strcmp(used.hotkey, "ctrl alt s") == 0);
    CHECK(options.mode == OC_SHOT_MODE_WINDOW && options.delay == 7U && options.hide == 1);
    oc_shot_hotkey_options(&options, (oc_shot_mode)9, &used);
    CHECK(used.mode == OC_SHOT_MODE_SCREEN);
    oc_shot_hotkey_options(NULL, OC_SHOT_MODE_WINDOW, &used);
    CHECK(used.mode == OC_SHOT_MODE_WINDOW && used.delay == 0U && used.hotkey_enabled == 1);
    oc_shot_hotkey_options(&options, OC_SHOT_MODE_WINDOW, NULL);

    /* The requester's choice: mode, delay and hide only, bounded. */
    oc_shot_options_defaults(&used);
    strcpy(used.hotkey, "f9");
    options.mode = (oc_shot_mode)8;
    options.delay = 99U;
    options.hide = 5;
    oc_shot_options_take_choice(&used, &options);
    CHECK(used.mode == OC_SHOT_MODE_SCREEN && used.delay == OC_SHOT_DELAY_MAX && used.hide == 1);
    CHECK(strcmp(used.hotkey, "f9") == 0);
    CHECK(oc_shot_options_same_choice(&used, &used) == 1);
    options = used;
    options.delay = 1U;
    CHECK(oc_shot_options_same_choice(&used, &options) == 0);
    CHECK(oc_shot_options_same_choice(&used, NULL) == 0);
    oc_shot_options_take_choice(NULL, &options);
}

/* The hotkey with the defaults: straight to the capture, nothing else. */
static void test_hotkey_screen(void)
{
    oc_shot_flow flow;
    oc_shot_trigger trigger;
    oc_shot_options options;
    oc_shot_flow_init(&flow);
    CHECK(oc_shot_flow_active(&flow) == 0);
    oc_shot_options_defaults(&options);
    /* Iconified (not visible) and visible behave alike without "hide". */
    trigger_init(&trigger, OC_SHOT_ORIGIN_HOTKEY, 0);
    CHECK(oc_shot_flow_visible(&flow) == 0);
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_GRAB);
    CHECK(flow.phase == OC_SHOT_PHASE_GRAB && flow.target.whole == 1 && flow.hidden == 0);
    CHECK(strcmp(flow.session_key, "agent:main:main") == 0);
    CHECK(oc_shot_flow_active(&flow) == 1);
    /* Under way, but the window shows nothing of it before the review. */
    CHECK(oc_shot_flow_visible(&flow) == 0);
    /* A second trigger while it runs is ignored. */
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_NONE);
    CHECK(oc_shot_flow_grabbed(&flow, 1) == OC_SHOT_STEP_REVIEW);
    CHECK(flow.phase == OC_SHOT_PHASE_REVIEW);
    CHECK(oc_shot_flow_visible(&flow) == 1);
    /* Only Attach attaches. */
    CHECK(oc_shot_flow_reviewed(&flow, 1) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_ATTACH && oc_shot_flow_active(&flow) == 0);
    CHECK(strcmp(flow.session_key, "agent:main:main") == 0);

    trigger_init(&trigger, OC_SHOT_ORIGIN_HOTKEY, 1);
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_GRAB);
    CHECK(oc_shot_flow_grabbed(&flow, 1) == OC_SHOT_STEP_REVIEW);
    CHECK(oc_shot_flow_reviewed(&flow, 0) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_DISCARDED);

    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_GRAB);
    CHECK(oc_shot_flow_grabbed(&flow, 0) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_FAILED && flow.hidden == 0);

    /* 0.9.37: whatever the saved defaults (and a one-off before), the
     * whole screen's key takes the whole screen at once, nothing hidden. */
    options.mode = OC_SHOT_MODE_RECT;
    options.delay = 5U;
    options.hide = 1;
    trigger.mode = OC_SHOT_MODE_SCREEN;
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_GRAB);
    CHECK(flow.options.mode == OC_SHOT_MODE_SCREEN && flow.options.delay == 0U && flow.options.hide == 0);
    CHECK(flow.target.whole == 1 && flow.hidden == 0 && flow.delayed == 1);
    CHECK(oc_shot_flow_grabbed(&flow, 1) == OC_SHOT_STEP_REVIEW);
    CHECK(oc_shot_flow_reviewed(&flow, 1) == OC_SHOT_STEP_END);
    /* The defaults handed in stay as they were. */
    CHECK(options.mode == OC_SHOT_MODE_RECT && options.delay == 5U && options.hide == 1);
    /* The rectangle's key: the pick at once, no countdown, no hiding. */
    trigger.mode = OC_SHOT_MODE_RECT;
    options.mode = OC_SHOT_MODE_SCREEN;
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_SELECT);
    CHECK(flow.pick_window == 0 && flow.hidden == 0 && oc_shot_flow_visible(&flow) == 0);
    CHECK(oc_shot_flow_cancel(&flow) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_CANCELLED);
    /* The window's key: the active window at once. */
    trigger.mode = OC_SHOT_MODE_WINDOW;
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_SAMPLE);
    CHECK(flow.options.mode == OC_SHOT_MODE_WINDOW && flow.options.delay == 0U);
}

static void test_refusals(void)
{
    oc_shot_flow flow;
    oc_shot_trigger trigger;
    oc_shot_options options;
    char long_key[OC_SHOT_SESSION_CAPACITY + 4U];
    oc_shot_flow_init(&flow);
    oc_shot_options_defaults(&options);
    trigger_init(&trigger, OC_SHOT_ORIGIN_HOTKEY, 1);
    trigger.session_key = "";
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_NONE);
    trigger.session_key = NULL;
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_NONE);
    memset(long_key, 'k', sizeof(long_key) - 1U);
    long_key[sizeof(long_key) - 1U] = '\0';
    trigger.session_key = long_key;
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_NONE);
    trigger_init(&trigger, OC_SHOT_ORIGIN_BUTTON, 1);
    trigger.refused = 1;
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_NONE);
    CHECK(oc_shot_flow_active(&flow) == 0);
    CHECK(oc_shot_flow_trigger(NULL, &trigger, &options) == OC_SHOT_STEP_NONE);
    CHECK(oc_shot_flow_trigger(&flow, NULL, &options) == OC_SHOT_STEP_NONE);
    CHECK(oc_shot_flow_trigger(&flow, &trigger, NULL) == OC_SHOT_STEP_NONE);
    /* Results without a matching step change nothing. */
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_CAPTURE, &options) == OC_SHOT_STEP_NONE);
    CHECK(oc_shot_flow_waited(&flow, 1) == OC_SHOT_STEP_NONE);
    CHECK(oc_shot_flow_sampled(&flow, 0, 0, NULL, NULL) == OC_SHOT_STEP_NONE);
    CHECK(oc_shot_flow_hidden(&flow, 1) == OC_SHOT_STEP_NONE);
    CHECK(oc_shot_flow_selected(&flow, 0, NULL, NULL) == OC_SHOT_STEP_NONE);
    CHECK(oc_shot_flow_grabbed(&flow, 1) == OC_SHOT_STEP_NONE);
    CHECK(oc_shot_flow_reviewed(&flow, 1) == OC_SHOT_STEP_NONE);
    CHECK(oc_shot_flow_cancel(&flow) == OC_SHOT_STEP_NONE);
    CHECK(oc_shot_flow_active(&flow) == 0);
    CHECK(oc_shot_flow_visible(&flow) == 0);
    CHECK(oc_shot_flow_visible(NULL) == 0);
}

/* The button: options first; every option, in the fixed order. */
static void test_button_full(void)
{
    oc_shot_flow flow;
    oc_shot_trigger trigger;
    oc_shot_options options;
    oc_shot_rect rect;
    oc_shot_flow_init(&flow);
    oc_shot_options_defaults(&options);
    trigger_init(&trigger, OC_SHOT_ORIGIN_BUTTON, 1);
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_OPTIONS);
    CHECK(flow.phase == OC_SHOT_PHASE_OPTIONS);
    CHECK(oc_shot_flow_visible(&flow) == 1);
    options.mode = OC_SHOT_MODE_RECT;
    options.delay = 3U;
    options.hide = 1;
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_CAPTURE, &options) == OC_SHOT_STEP_WAIT);
    CHECK(flow.wait_ticks == 150UL && flow.counting == 1);
    /* The countdown is shown; everything after it is not. */
    CHECK(oc_shot_flow_visible(&flow) == 1);
    CHECK(oc_shot_flow_waited(&flow, 1) == OC_SHOT_STEP_HIDE);
    CHECK(oc_shot_flow_visible(&flow) == 0);
    CHECK(oc_shot_flow_hidden(&flow, 1) == OC_SHOT_STEP_WAIT);
    CHECK(flow.hidden == 1 && flow.wait_ticks == OC_SHOT_HIDE_SETTLE_TICKS && flow.counting == 0);
    CHECK(oc_shot_flow_visible(&flow) == 0);
    CHECK(oc_shot_flow_waited(&flow, 1) == OC_SHOT_STEP_SELECT);
    CHECK(flow.pick_window == 0 && flow.phase == OC_SHOT_PHASE_SELECT);
    CHECK(oc_shot_flow_visible(&flow) == 0);
    rect.left = 4L; rect.top = 5L; rect.width = 60UL; rect.height = 70UL;
    CHECK(oc_shot_flow_selected(&flow, 1, &rect, "Workbench") == OC_SHOT_STEP_WAIT);
    CHECK(flow.wait_ticks == OC_SHOT_SELECT_SETTLE_TICKS);
    CHECK(oc_shot_flow_visible(&flow) == 0);
    CHECK(oc_shot_flow_waited(&flow, 1) == OC_SHOT_STEP_GRAB);
    CHECK(oc_shot_flow_visible(&flow) == 0);
    CHECK(flow.target.whole == 0 && flow.target.rect.left == 4L && flow.target.rect.height == 70UL);
    CHECK(strcmp(flow.target.screen, "Workbench") == 0);
    CHECK(oc_shot_flow_grabbed(&flow, 1) == OC_SHOT_STEP_REVIEW);
    /* The window is still hidden: the caller brings it back for the review. */
    CHECK(flow.hidden == 1);
    CHECK(oc_shot_flow_reviewed(&flow, 1) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_ATTACH);

    /* Options cancelled. */
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_OPTIONS);
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_CANCEL, &options) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_CANCELLED && flow.hidden == 0);
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_OPTIONS);
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_CAPTURE, NULL) == OC_SHOT_STEP_END);

    /* Out-of-range options are bounded, never trusted. */
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_OPTIONS);
    options.mode = (oc_shot_mode)7;
    options.delay = 999U;
    options.hide = 0;
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_CAPTURE, &options) == OC_SHOT_STEP_WAIT);
    CHECK(flow.wait_ticks == OC_SHOT_DELAY_MAX * OC_SHOT_TICKS_PER_SECOND);
    CHECK(flow.options.mode == OC_SHOT_MODE_SCREEN);
    CHECK(oc_shot_flow_waited(&flow, 1) == OC_SHOT_STEP_GRAB);
    CHECK(oc_shot_flow_cancel(&flow) == OC_SHOT_STEP_STOP);
    CHECK(oc_shot_flow_grabbed(&flow, 1) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_CANCELLED);
}

/* The button's window is clicked; the hotkey's is the active one. */
static void test_window_modes(void)
{
    oc_shot_flow flow;
    oc_shot_trigger trigger;
    oc_shot_options options;
    oc_shot_rect rect;
    oc_shot_flow_init(&flow);
    oc_shot_options_defaults(&options);
    options.mode = OC_SHOT_MODE_WINDOW;
    rect.left = 1L; rect.top = 2L; rect.width = 300UL; rect.height = 200UL;

    trigger_init(&trigger, OC_SHOT_ORIGIN_BUTTON, 1);
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_OPTIONS);
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_CAPTURE, &options) == OC_SHOT_STEP_SELECT);
    CHECK(flow.pick_window == 1);
    CHECK(oc_shot_flow_selected(&flow, 0, NULL, NULL) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_CANCELLED);
    /* An empty box is no pick. */
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_OPTIONS);
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_CAPTURE, &options) == OC_SHOT_STEP_SELECT);
    rect.width = 0UL;
    CHECK(oc_shot_flow_selected(&flow, 1, &rect, "Workbench") == OC_SHOT_STEP_END);
    rect.width = 300UL;

    /* Hotkey: the active window is read at once. Since 0.9.37 the saved
     * "hide" (and delay) is not the hotkey's: nothing leaves the screen. */
    options.hide = 1;
    trigger_init(&trigger, OC_SHOT_ORIGIN_HOTKEY, 1);
    trigger.mode = OC_SHOT_MODE_WINDOW;
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_SAMPLE);
    CHECK(oc_shot_flow_sampled(&flow, 1, 0, &rect, "Workbench") == OC_SHOT_STEP_GRAB);
    CHECK(flow.hidden == 0);
    CHECK(flow.target.whole == 0 && flow.target.rect.width == 300UL);
    CHECK(strcmp(flow.target.screen, "Workbench") == 0);
    CHECK(oc_shot_flow_cancel(&flow) == OC_SHOT_STEP_STOP);
    CHECK(oc_shot_flow_cancel(&flow) == OC_SHOT_STEP_NONE);
    CHECK(oc_shot_flow_grabbed(&flow, 0) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_CANCELLED && flow.hidden == 0);

    /* The active window is the chat window: it is captured, not hidden. */
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_SAMPLE);
    CHECK(oc_shot_flow_sampled(&flow, 1, 1, &rect, "Workbench") == OC_SHOT_STEP_GRAB);
    CHECK(flow.hidden == 0 && flow.target_own == 1);
    CHECK(oc_shot_flow_grabbed(&flow, 1) == OC_SHOT_STEP_REVIEW);
    CHECK(oc_shot_flow_cancel(&flow) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_DISCARDED);

    /* No active window: the whole screen. */
    options.hide = 0;
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_SAMPLE);
    CHECK(oc_shot_flow_sampled(&flow, 0, 0, NULL, NULL) == OC_SHOT_STEP_GRAB);
    CHECK(flow.target.whole == 1);
    CHECK(oc_shot_flow_grabbed(&flow, 0) == OC_SHOT_STEP_END);

    /* A saved delay does not hold the hotkey back (0.9.37). */
    options.delay = 2U;
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_SAMPLE);
    CHECK(flow.counting == 0 && oc_shot_flow_visible(&flow) == 0);
    CHECK(oc_shot_flow_sampled(&flow, 1, 0, &rect, "") == OC_SHOT_STEP_GRAB);
    CHECK(oc_shot_flow_grabbed(&flow, 0) == OC_SHOT_STEP_END);
}

static void test_hide_and_cancel(void)
{
    oc_shot_flow flow;
    oc_shot_trigger trigger;
    oc_shot_options options;
    oc_shot_flow_init(&flow);
    oc_shot_options_defaults(&options);
    options.hide = 1;

    /* "Hide" comes only from the requester since 0.9.37: these run its
     * Capture. A window not on a screen has nothing to hide (the flow
     * alone; the button itself needs the window). */
    trigger_init(&trigger, OC_SHOT_ORIGIN_BUTTON, 0);
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_OPTIONS);
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_CAPTURE, &options) == OC_SHOT_STEP_GRAB);
    CHECK(flow.hidden == 0);
    CHECK(oc_shot_flow_grabbed(&flow, 0) == OC_SHOT_STEP_END);

    /* The window could not leave the screen: capture with it, once. */
    trigger_init(&trigger, OC_SHOT_ORIGIN_BUTTON, 1);
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_OPTIONS);
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_CAPTURE, &options) == OC_SHOT_STEP_HIDE);
    CHECK(oc_shot_flow_hidden(&flow, 0) == OC_SHOT_STEP_GRAB);
    CHECK(flow.hidden == 0);
    CHECK(oc_shot_flow_grabbed(&flow, 0) == OC_SHOT_STEP_END);

    /* Cancel while the redraw pause runs: the window comes back. */
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_OPTIONS);
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_CAPTURE, &options) == OC_SHOT_STEP_HIDE);
    CHECK(oc_shot_flow_hidden(&flow, 1) == OC_SHOT_STEP_WAIT);
    CHECK(oc_shot_flow_cancel(&flow) == OC_SHOT_STEP_STOP);
    CHECK(oc_shot_flow_active(&flow) == 1);
    CHECK(oc_shot_flow_waited(&flow, 1) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_CANCELLED && flow.hidden == 1);

    /* The saved "hide" is not the hotkey's: it stays on the screen. */
    trigger_init(&trigger, OC_SHOT_ORIGIN_HOTKEY, 1);
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_GRAB);
    CHECK(flow.hidden == 0);
    CHECK(oc_shot_flow_grabbed(&flow, 0) == OC_SHOT_STEP_END);

    /* A wait that could not run ends the capture. */
    options.hide = 0;
    options.delay = 1U;
    trigger_init(&trigger, OC_SHOT_ORIGIN_BUTTON, 1);
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_OPTIONS);
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_CAPTURE, &options) == OC_SHOT_STEP_WAIT);
    CHECK(oc_shot_flow_waited(&flow, 0) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_CANCELLED && flow.hidden == 0);

    /* Cancel with the options or the pick open ends at once. */
    trigger_init(&trigger, OC_SHOT_ORIGIN_BUTTON, 1);
    options.delay = 0U;
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_OPTIONS);
    CHECK(oc_shot_flow_cancel(&flow) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_CANCELLED);
    options.mode = OC_SHOT_MODE_RECT;
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_OPTIONS);
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_CAPTURE, &options) == OC_SHOT_STEP_SELECT);
    CHECK(oc_shot_flow_cancel(&flow) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_CANCELLED);
}

/* 0.9.37: Apply saves (no capture), Capture is once, Cancel nothing. */
static void test_apply_capture_cancel(void)
{
    oc_shot_flow flow;
    oc_shot_trigger trigger;
    oc_shot_options saved;
    oc_shot_options shown;
    oc_shot_flow_init(&flow);
    oc_shot_options_defaults(&saved);
    saved.mode = OC_SHOT_MODE_RECT;
    trigger_init(&trigger, OC_SHOT_ORIGIN_BUTTON, 1);

    /* The requester starts from the saved defaults. */
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &saved) == OC_SHOT_STEP_OPTIONS);
    CHECK(flow.options.mode == OC_SHOT_MODE_RECT && flow.capture_allowed == 1);
    /* Apply: the flow ends, nothing waits, picks or grabs; flow->options
     * are the new defaults (the caller saves them). */
    shown = saved;
    shown.mode = OC_SHOT_MODE_SCREEN;
    shown.delay = 4U;
    shown.hide = 1;
    strcpy(shown.hotkey, "not mine");
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_APPLY, &shown) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_APPLIED && oc_shot_flow_active(&flow) == 0);
    CHECK(flow.options.mode == OC_SHOT_MODE_SCREEN && flow.options.delay == 4U && flow.options.hide == 1);
    /* The hotkey fields are no choice of the requester. */
    CHECK(strcmp(flow.options.hotkey, "ctrl alt s") == 0);
    CHECK(flow.delayed == 0 && flow.selected == 0 && flow.hidden == 0);
    CHECK(oc_shot_end_text(OC_SHOT_END_APPLIED) == MSG_SHOT_APPLIED);
    /* Out of range: bounded. */
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &saved) == OC_SHOT_STEP_OPTIONS);
    shown.delay = 400U;
    shown.mode = (oc_shot_mode)5;
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_APPLY, &shown) == OC_SHOT_STEP_END);
    CHECK(flow.options.delay == OC_SHOT_DELAY_MAX && flow.options.mode == OC_SHOT_MODE_SCREEN);

    /* Capture once: a delayed whole screen while the defaults say
     * rectangle. The flow uses the shown options; saved stays. */
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &saved) == OC_SHOT_STEP_OPTIONS);
    shown = saved;
    shown.mode = OC_SHOT_MODE_SCREEN;
    shown.delay = 2U;
    shown.hide = 0;
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_CAPTURE, &shown) == OC_SHOT_STEP_WAIT);
    CHECK(flow.wait_ticks == 100UL && flow.counting == 1);
    CHECK(oc_shot_flow_waited(&flow, 1) == OC_SHOT_STEP_GRAB);
    CHECK(flow.target.whole == 1);
    CHECK(oc_shot_flow_grabbed(&flow, 1) == OC_SHOT_STEP_REVIEW);
    CHECK(oc_shot_flow_reviewed(&flow, 0) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_DISCARDED);
    CHECK(saved.mode == OC_SHOT_MODE_RECT && saved.delay == 0U);
    /* The next requester starts from the saved rectangle again, and the
     * next hotkey has no delay from the one-off. */
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &saved) == OC_SHOT_STEP_OPTIONS);
    CHECK(flow.options.mode == OC_SHOT_MODE_RECT && flow.options.delay == 0U);
    /* Cancel: nothing. */
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_CANCEL, &shown) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_CANCELLED);
    trigger_init(&trigger, OC_SHOT_ORIGIN_HOTKEY, 1);
    trigger.mode = OC_SHOT_MODE_SCREEN;
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &saved) == OC_SHOT_STEP_GRAB);
    CHECK(flow.options.delay == 0U && flow.counting == 0);
    CHECK(oc_shot_flow_grabbed(&flow, 0) == OC_SHOT_STEP_END);
    /* An unknown choice is no capture. */
    trigger_init(&trigger, OC_SHOT_ORIGIN_BUTTON, 1);
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &saved) == OC_SHOT_STEP_OPTIONS);
    CHECK(oc_shot_flow_options(&flow, (oc_shot_choice)9, &shown) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_CANCELLED);
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_APPLY, &shown) == OC_SHOT_STEP_NONE);
}

/* The settings item: the requester also at the limit or without a chat;
 * Capture then does nothing, Apply works. */
static void test_settings_origin(void)
{
    oc_shot_flow flow;
    oc_shot_trigger trigger;
    oc_shot_options saved;
    oc_shot_options shown;
    oc_shot_flow_init(&flow);
    oc_shot_options_defaults(&saved);
    shown = saved;
    shown.delay = 3U;

    /* Four attachments: the button is the caller's cue; the item opens. */
    trigger_init(&trigger, OC_SHOT_ORIGIN_SETTINGS, 1);
    trigger.refusal = MSG_SHOT_LIMIT;
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &saved) == OC_SHOT_STEP_OPTIONS);
    CHECK(flow.capture_allowed == 0 && flow.session_key[0] == '\0');
    CHECK(oc_shot_flow_visible(&flow) == 1);
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_CAPTURE, &shown) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_CANCELLED && flow.delayed == 0);
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &saved) == OC_SHOT_STEP_OPTIONS);
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_APPLY, &shown) == OC_SHOT_STEP_END);
    CHECK(flow.end == OC_SHOT_END_APPLIED && flow.options.delay == 3U);

    /* No identity, no chat: the same. */
    trigger_init(&trigger, OC_SHOT_ORIGIN_SETTINGS, 1);
    trigger.refused = 1;
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &saved) == OC_SHOT_STEP_OPTIONS);
    CHECK(flow.capture_allowed == 0);
    CHECK(oc_shot_flow_cancel(&flow) == OC_SHOT_STEP_END);
    trigger_init(&trigger, OC_SHOT_ORIGIN_SETTINGS, 1);
    trigger.session_key = "";
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &saved) == OC_SHOT_STEP_OPTIONS);
    CHECK(flow.capture_allowed == 0);
    CHECK(oc_shot_flow_cancel(&flow) == OC_SHOT_STEP_END);

    /* Room in the draft: Capture works as from the button (the window is
     * clicked, not the active one). */
    trigger_init(&trigger, OC_SHOT_ORIGIN_SETTINGS, 1);
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &saved) == OC_SHOT_STEP_OPTIONS);
    CHECK(flow.capture_allowed == 1 && strcmp(flow.session_key, "agent:main:main") == 0);
    shown = saved;
    shown.mode = OC_SHOT_MODE_WINDOW;
    CHECK(oc_shot_flow_options(&flow, OC_SHOT_CHOICE_CAPTURE, &shown) == OC_SHOT_STEP_SELECT);
    CHECK(flow.pick_window == 1);
    CHECK(oc_shot_flow_cancel(&flow) == OC_SHOT_STEP_END);
    /* Not while a capture runs. */
    trigger_init(&trigger, OC_SHOT_ORIGIN_HOTKEY, 1);
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &saved) == OC_SHOT_STEP_GRAB);
    trigger_init(&trigger, OC_SHOT_ORIGIN_SETTINGS, 1);
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &saved) == OC_SHOT_STEP_NONE);
    CHECK(oc_shot_flow_grabbed(&flow, 0) == OC_SHOT_STEP_END);
}

static void test_cue(void)
{
    oc_shot_rect box;
    unsigned int low;
    unsigned int high;
    unsigned int row;
    unsigned int other_low;
    unsigned int other_high;
    /* Centred, a quarter down below the bar. */
    CHECK(oc_shot_hint_box(640UL, 256UL, 272UL, 8UL, 12UL, &box) == 1);
    CHECK(box.width == 304UL && box.height == 24UL && box.left == 168L && box.top == 73L);
    CHECK(oc_shot_hint_box(800UL, 600UL, 272UL, 8UL, 12UL, &box) == 1);
    CHECK(box.left == 248L && box.top == 159L);
    /* A text wider than the screen: the box is the screen's width. */
    CHECK(oc_shot_hint_box(320UL, 200UL, 400UL, 8UL, 11UL, &box) == 1);
    CHECK(box.left == 0L && box.width == 320UL);
    /* It always lies on the screen, below the bar. */
    CHECK(oc_shot_hint_box(640UL, 40UL, 100UL, 8UL, 12UL, &box) == 1);
    CHECK(box.top >= 12L && (unsigned long)box.top + box.height <= 40UL);
    /* No room, no hint. */
    CHECK(oc_shot_hint_box(640UL, 30UL, 100UL, 8UL, 12UL, &box) == 0 && box.width == 0UL);
    CHECK(oc_shot_hint_box(20UL, 200UL, 100UL, 8UL, 12UL, &box) == 0);
    CHECK(oc_shot_hint_box(640UL, 256UL, 0UL, 8UL, 12UL, &box) == 0);
    CHECK(oc_shot_hint_box(640UL, 256UL, 100UL, 0UL, 12UL, &box) == 0);
    CHECK(oc_shot_hint_box(640UL, 256UL, 100UL, 8UL, 256UL, &box) == 0);
    CHECK(oc_shot_hint_box(640UL, 256UL, 100UL, 8UL, 12UL, NULL) == 0);

    /* The crosshair: the centre row and column are the light line. */
    oc_shot_cross_row(OC_SHOT_CROSS_CENTER, &low, &high);
    CHECK(low == 0xFFFEU && high == 0xFFFEU);
    oc_shot_cross_row(0U, &low, &high);
    CHECK(low == 0x0100U && high == 0x0380U);
    /* Beside the centre row the whole width is the dark edge. */
    oc_shot_cross_row(OC_SHOT_CROSS_CENTER - 1U, &low, &high);
    CHECK(low == 0x0100U && high == 0xFFFEU);
    /* Symmetric about the centre: the hot spot is the middle. */
    for (row = 0U; row < OC_SHOT_CROSS_SIZE; row++) {
        unsigned int x;
        oc_shot_cross_row(row, &low, &high);
        oc_shot_cross_row(OC_SHOT_CROSS_SIZE - 1U - row, &other_low, &other_high);
        CHECK(low == other_low && high == other_high);
        /* The light line always lies inside the dark shape; bit 0 is unused. */
        CHECK((low & ~high) == 0U && (high & 1U) == 0U);
        for (x = 0U; x < OC_SHOT_CROSS_SIZE; x++)
            CHECK(((high >> (15U - x)) & 1U) == ((high >> (15U - (OC_SHOT_CROSS_SIZE - 1U - x))) & 1U));
    }
    oc_shot_cross_row(OC_SHOT_CROSS_SIZE, &low, &high);
    CHECK(low == 0U && high == 0U);
    oc_shot_cross_row(0U, NULL, NULL);
}

/* The countdown notice: a number from the start, gone before the end. */
static void test_countdown(void)
{
    unsigned long left;
    unsigned int shown;
    unsigned int cleared;
    CHECK(oc_shot_countdown_seconds(150UL) == 3UL);
    CHECK(oc_shot_countdown_seconds(101UL) == 3UL);
    CHECK(oc_shot_countdown_seconds(100UL) == 2UL);
    CHECK(oc_shot_countdown_seconds(50UL) == 1UL);
    CHECK(oc_shot_countdown_seconds(1UL) == 1UL);
    CHECK(oc_shot_countdown_seconds(0UL) == 0UL);
    CHECK(oc_shot_countdown_clear_due(OC_SHOT_NOTICE_CLEAR_TICKS + 1UL) == 0);
    CHECK(oc_shot_countdown_clear_due(OC_SHOT_NOTICE_CLEAR_TICKS) == 1);
    CHECK(oc_shot_countdown_clear_due(0UL) == 1);
    /* The redraw time comes out of the delay and leaves most of a second. */
    CHECK(OC_SHOT_NOTICE_CLEAR_TICKS >= OC_SHOT_SELECT_SETTLE_TICKS);
    CHECK(OC_SHOT_NOTICE_CLEAR_TICKS * 2UL < OC_SHOT_TICKS_PER_SECOND);
    /* A one-second delay in the worker's steps of 5 ticks: "1" is shown
     * for most of it and is cleared before the end. */
    shown = 0U;
    cleared = 0U;
    for (left = OC_SHOT_TICKS_PER_SECOND; left != 0UL; left -= 5UL) {
        if (oc_shot_countdown_clear_due(left)) cleared++;
        else if (oc_shot_countdown_seconds(left) == 1UL) shown++;
    }
    CHECK(shown == 6U && cleared == 4U);
}

static void test_watchdog(void)
{
    CHECK(oc_shot_work_overdue(100UL, 100UL, 0UL) == 0);
    CHECK(oc_shot_work_overdue(100UL, 100UL + OC_SHOT_WORK_LIMIT_TICKS, 0UL) == 0);
    CHECK(oc_shot_work_overdue(100UL, 101UL + OC_SHOT_WORK_LIMIT_TICKS, 0UL) == 1);
    /* A countdown is not counted against the capture. */
    CHECK(oc_shot_work_overdue(100UL, 101UL + OC_SHOT_WORK_LIMIT_TICKS, 1500UL) == 0);
    CHECK(oc_shot_work_overdue(100UL, 1601UL + OC_SHOT_WORK_LIMIT_TICKS, 1500UL) == 1);
    /* The clock was set back meanwhile. */
    CHECK(oc_shot_work_overdue(100UL, 50UL, 0UL) == 0);
}

/* The cue of a press refused at the limit (0.9.33). */
static void test_refusal_cue(void)
{
    oc_shot_refusal r;
    oc_shot_origin origin;
    unsigned long t;
    oc_shot_refusal_init(&r);
    CHECK(oc_shot_refusal_wake(&r, 0UL) == 0UL);
    CHECK(oc_shot_refusal_step(&r, 0UL, &origin) == OC_SHOT_REFUSAL_NONE);
    /* Nothing shown: a capture goes at once. */
    CHECK(oc_shot_refusal_capture(&r, OC_SHOT_ORIGIN_HOTKEY, 0UL) == OC_SHOT_REFUSAL_GO_NOW);
    /* The fifth press: open the cue; it goes after its time. */
    t = 1000UL;
    CHECK(oc_shot_refusal_press(&r, t) == 1);
    oc_shot_refusal_opened(&r, 1);
    CHECK(r.shown == 1 && r.presses == 1UL);
    CHECK(oc_shot_refusal_wake(&r, t) == OC_SHOT_REFUSAL_CUE_TICKS);
    CHECK(oc_shot_refusal_step(&r, t + OC_SHOT_REFUSAL_CUE_TICKS - 1UL, &origin) == OC_SHOT_REFUSAL_NONE);
    CHECK(oc_shot_refusal_wake(&r, t + OC_SHOT_REFUSAL_CUE_TICKS - 1UL) == 1UL);
    /* Repeated presses: never a second cue, the time starts again. */
    CHECK(oc_shot_refusal_press(&r, t + 100UL) == 0);
    CHECK(oc_shot_refusal_press(&r, t + 110UL) == 0);
    CHECK(r.presses == 3UL);
    CHECK(oc_shot_refusal_step(&r, t + OC_SHOT_REFUSAL_CUE_TICKS, &origin) == OC_SHOT_REFUSAL_NONE);
    CHECK(oc_shot_refusal_wake(&r, t + 110UL) == OC_SHOT_REFUSAL_CUE_TICKS);
    CHECK(oc_shot_refusal_step(&r, t + 110UL + OC_SHOT_REFUSAL_CUE_TICKS, &origin) ==
        OC_SHOT_REFUSAL_CLOSE);
    CHECK(r.shown == 0 && oc_shot_refusal_wake(&r, t + 200UL) == 0UL);
    CHECK(oc_shot_refusal_step(&r, t + 9999UL, &origin) == OC_SHOT_REFUSAL_NONE);
    /* Brief: well under the stall limit, longer than the clearing pause. */
    CHECK(OC_SHOT_REFUSAL_CUE_TICKS >= 2UL * OC_SHOT_TICKS_PER_SECOND &&
        OC_SHOT_REFUSAL_CUE_TICKS <= 3UL * OC_SHOT_TICKS_PER_SECOND);
    CHECK(OC_SHOT_REFUSAL_CUE_TICKS > OC_SHOT_NOTICE_CLEAR_TICKS);

    /* A cue that could not open: the status line alone; a later press tries again. */
    CHECK(oc_shot_refusal_press(&r, 5000UL) == 1);
    oc_shot_refusal_opened(&r, 0);
    CHECK(r.shown == 0 && oc_shot_refusal_wake(&r, 5000UL) == 0UL);
    CHECK(oc_shot_refusal_capture(&r, OC_SHOT_ORIGIN_BUTTON, 5001UL) == OC_SHOT_REFUSAL_GO_NOW);
    CHECK(oc_shot_refusal_press(&r, 5002UL) == 1);

    /* A capture while the cue is up: the cue goes first, the capture
     * waits for the screen under it; presses meanwhile do nothing. */
    oc_shot_refusal_init(&r);
    t = 2000UL;
    CHECK(oc_shot_refusal_press(&r, t) == 1);
    oc_shot_refusal_opened(&r, 1);
    CHECK(oc_shot_refusal_capture(&r, OC_SHOT_ORIGIN_HOTKEY, t + 30UL) == OC_SHOT_REFUSAL_GO_CLEAR);
    CHECK(r.shown == 0 && r.pending == 1);
    CHECK(oc_shot_refusal_capture(&r, OC_SHOT_ORIGIN_BUTTON, t + 31UL) == OC_SHOT_REFUSAL_GO_IGNORE);
    CHECK(oc_shot_refusal_wake(&r, t + 30UL) == OC_SHOT_NOTICE_CLEAR_TICKS);
    CHECK(oc_shot_refusal_step(&r, t + 30UL + OC_SHOT_NOTICE_CLEAR_TICKS - 1UL, &origin) ==
        OC_SHOT_REFUSAL_NONE);
    origin = OC_SHOT_ORIGIN_BUTTON;
    CHECK(oc_shot_refusal_step(&r, t + 30UL + OC_SHOT_NOTICE_CLEAR_TICKS, &origin) ==
        OC_SHOT_REFUSAL_START);
    CHECK(origin == OC_SHOT_ORIGIN_HOTKEY);
    CHECK(r.pending == 0 && oc_shot_refusal_wake(&r, t + 100UL) == 0UL);
    CHECK(oc_shot_refusal_capture(&r, OC_SHOT_ORIGIN_HOTKEY, t + 101UL) == OC_SHOT_REFUSAL_GO_NOW);

    /* The clock went backwards: everything is due, nothing hangs. */
    oc_shot_refusal_init(&r);
    CHECK(oc_shot_refusal_press(&r, 9000UL) == 1);
    oc_shot_refusal_opened(&r, 1);
    CHECK(oc_shot_refusal_wake(&r, 10UL) == 1UL);
    CHECK(oc_shot_refusal_step(&r, 10UL, &origin) == OC_SHOT_REFUSAL_CLOSE);
    CHECK(oc_shot_refusal_press(&r, 9000UL) == 1);
    oc_shot_refusal_opened(&r, 1);
    CHECK(oc_shot_refusal_capture(&r, OC_SHOT_ORIGIN_BUTTON, 9000UL) == OC_SHOT_REFUSAL_GO_CLEAR);
    CHECK(oc_shot_refusal_step(&r, 10UL, &origin) == OC_SHOT_REFUSAL_START);
    CHECK(origin == OC_SHOT_ORIGIN_BUTTON);

    /* Exit: nothing shown, nothing waits. */
    CHECK(oc_shot_refusal_press(&r, 100UL) == 1);
    oc_shot_refusal_opened(&r, 1);
    oc_shot_refusal_reset(&r);
    CHECK(r.shown == 0 && r.pending == 0 && oc_shot_refusal_wake(&r, 100UL) == 0UL);
    /* NULL is safe. */
    CHECK(oc_shot_refusal_press(NULL, 0UL) == 0);
    CHECK(oc_shot_refusal_capture(NULL, OC_SHOT_ORIGIN_HOTKEY, 0UL) == OC_SHOT_REFUSAL_GO_NOW);
    CHECK(oc_shot_refusal_step(NULL, 0UL, NULL) == OC_SHOT_REFUSAL_NONE);
    CHECK(oc_shot_refusal_wake(NULL, 0UL) == 0UL);
}

static void test_texts(void)
{
    CHECK(oc_shot_end_text(OC_SHOT_END_ATTACH) == MSG_SHOT_ATTACHED);
    CHECK(oc_shot_end_text(OC_SHOT_END_DISCARDED) == MSG_SHOT_DISCARDED);
    CHECK(oc_shot_end_text(OC_SHOT_END_CANCELLED) == MSG_SHOT_CANCELLED);
    CHECK(oc_shot_end_text(OC_SHOT_END_FAILED) == MSG_SHOT_FAILED);
    CHECK(oc_shot_end_text(OC_SHOT_END_NONE) == 0UL);
}

/* The hotkeys window's rows (0.9.40): each key as set, and why it does
 * not work when it does not. */
static void test_key_states(void)
{
    oc_shot_options options;
    oc_shot_key_report report;
    oc_shot_options_defaults(&options);
    memset(&report, 0, sizeof(report));
    report.live = (1U << OC_SHOT_MODE_RECT) | (1U << OC_SHOT_MODE_SCREEN) |
        (1U << OC_SHOT_MODE_WINDOW);
    CHECK(strcmp(oc_shot_hotkey_default(OC_SHOT_MODE_RECT), "ctrl alt s") == 0);
    CHECK(strcmp(oc_shot_hotkey_default(OC_SHOT_MODE_SCREEN), "ctrl alt f") == 0);
    CHECK(strcmp(oc_shot_hotkey_default(OC_SHOT_MODE_WINDOW), "ctrl alt w") == 0);
    /* Defaults, live: shown as they are. */
    CHECK(oc_shot_key_state_of(&options, OC_SHOT_MODE_RECT, &report) == OC_SHOT_KEY_LIVE);
    CHECK(oc_shot_key_state_text(OC_SHOT_KEY_LIVE) == 0UL);
    /* The same key written otherwise is still the default. */
    strcpy(options.hotkey_screen, "Alt  CTRL f");
    CHECK(oc_shot_key_state_of(&options, OC_SHOT_MODE_SCREEN, &report) == OC_SHOT_KEY_LIVE);
    /* An own key. */
    strcpy(options.hotkey_window, "ctrl alt q");
    CHECK(oc_shot_key_state_of(&options, OC_SHOT_MODE_WINDOW, &report) == OC_SHOT_KEY_LIVE_CUSTOM);
    CHECK(oc_shot_key_state_text(OC_SHOT_KEY_LIVE_CUSTOM) == MSG_SHOT_KEY_CUSTOM);
    /* An emptied key. */
    options.hotkey_window[0] = '\0';
    report.live &= ~(1U << OC_SHOT_MODE_WINDOW);
    CHECK(oc_shot_key_state_of(&options, OC_SHOT_MODE_WINDOW, &report) == OC_SHOT_KEY_EMPTY);
    CHECK(oc_shot_key_state_text(OC_SHOT_KEY_EMPTY) == MSG_SHOT_KEY_EMPTY);
    /* Refused by commodities.library, or not even plausible. */
    report.invalid = 1U << OC_SHOT_MODE_SCREEN;
    CHECK(oc_shot_key_state_of(&options, OC_SHOT_MODE_SCREEN, &report) == OC_SHOT_KEY_INVALID);
    report.invalid = 0U;
    strcpy(options.hotkey_window, "   ");
    CHECK(oc_shot_key_state_of(&options, OC_SHOT_MODE_WINDOW, &report) == OC_SHOT_KEY_INVALID);
    CHECK(oc_shot_key_state_text(OC_SHOT_KEY_INVALID) == MSG_SHOT_KEY_INVALID);
    /* The same key as the rectangle's. */
    strcpy(options.hotkey_window, "ctrl alt s");
    report.same = 1U << OC_SHOT_MODE_WINDOW;
    CHECK(oc_shot_key_state_of(&options, OC_SHOT_MODE_WINDOW, &report) == OC_SHOT_KEY_SAME);
    CHECK(oc_shot_key_state_of(&options, OC_SHOT_MODE_RECT, &report) == OC_SHOT_KEY_LIVE);
    CHECK(oc_shot_key_state_text(OC_SHOT_KEY_SAME) == MSG_SHOT_KEY_SAME);
    report.same = 0U;
    /* Exchange: inactive or removed. */
    report.paused = 1;
    CHECK(oc_shot_key_state_of(&options, OC_SHOT_MODE_RECT, &report) == OC_SHOT_KEY_PAUSED);
    CHECK(oc_shot_key_state_text(OC_SHOT_KEY_PAUSED) == MSG_SHOT_KEY_PAUSED);
    report.paused = 0;
    /* No broker at all (no commodities.library, another AmiCrab). */
    report.unavailable = 1;
    CHECK(oc_shot_key_state_of(&options, OC_SHOT_MODE_RECT, &report) == OC_SHOT_KEY_UNAVAILABLE);
    CHECK(oc_shot_key_state_of(&options, OC_SHOT_MODE_RECT, NULL) == OC_SHOT_KEY_UNAVAILABLE);
    CHECK(oc_shot_key_state_text(OC_SHOT_KEY_UNAVAILABLE) == MSG_SHOT_KEY_UNAVAILABLE);
    report.unavailable = 0;
    /* Given but not live (e.g. ParseIX said no only on the Amiga). */
    report.live = 0U;
    CHECK(oc_shot_key_state_of(&options, OC_SHOT_MODE_RECT, &report) == OC_SHOT_KEY_UNAVAILABLE);
    /* Settings: all off wins over everything, also over an empty key. */
    options.hotkey_enabled = 0;
    options.hotkey_screen[0] = '\0';
    CHECK(oc_shot_key_state_of(&options, OC_SHOT_MODE_RECT, &report) == OC_SHOT_KEY_ALL_OFF);
    CHECK(oc_shot_key_state_of(&options, OC_SHOT_MODE_SCREEN, &report) == OC_SHOT_KEY_ALL_OFF);
    CHECK(oc_shot_key_state_text(OC_SHOT_KEY_ALL_OFF) == MSG_SHOT_KEY_ALL_OFF);
    CHECK(oc_shot_key_state_of(NULL, OC_SHOT_MODE_RECT, &report) == OC_SHOT_KEY_EMPTY);
    CHECK(oc_shot_key_state_of(&options, (oc_shot_mode)7, &report) == OC_SHOT_KEY_EMPTY);
}

/* B-W17 #40: HAM and EHB pens are not palette indices. */
static void test_ham_ehb(void)
{
    unsigned char palette[768];
    unsigned char pens[8];
    unsigned char rgb[8 * 3];
    unsigned int i;
    for (i = 0U; i < sizeof(palette); i++) palette[i] = (unsigned char)(i * 7U + 3U);
    oc_shot_ehb_palette(palette);
    for (i = 0U; i < 32U * 3U; i++) CHECK(palette[96U + i] == (unsigned char)(palette[i] >> 1));
    CHECK(palette[192] == (unsigned char)(192U * 7U + 3U));
    oc_shot_ehb_palette(NULL);
    /* HAM6: colour 0 = 10/20/30, colour 5 = 0x50/0x60/0x70. */
    memset(palette, 0, sizeof(palette));
    palette[0] = 10U; palette[1] = 20U; palette[2] = 30U;
    palette[15] = 0x50U; palette[16] = 0x60U; palette[17] = 0x70U;
    pens[0] = 0x10U | 0x0FU;   /* blue := 0xFF from colour 0 */
    pens[1] = 0x20U | 0x03U;   /* red := 0x33 */
    pens[2] = 0x30U | 0x0AU;   /* green := 0xAA */
    pens[3] = 0x05U;           /* base colour 5 */
    pens[4] = 0x20U;           /* red := 0 */
    CHECK(oc_shot_ham_row(pens, 5UL, 6U, palette, rgb) == 1);
    CHECK(rgb[0] == 10U && rgb[1] == 20U && rgb[2] == 0xFFU);
    CHECK(rgb[3] == 0x33U && rgb[4] == 20U && rgb[5] == 0xFFU);
    CHECK(rgb[6] == 0x33U && rgb[7] == 0xAAU && rgb[8] == 0xFFU);
    CHECK(rgb[9] == 0x50U && rgb[10] == 0x60U && rgb[11] == 0x70U);
    CHECK(rgb[12] == 0U && rgb[13] == 0x60U && rgb[14] == 0x70U);
    /* HAM8: control in the low bits, base colour pen >> 2 (up to 63), a
     * set channel keeps its low two bits. */
    palette[0] = 0x03U; palette[1] = 0x02U; palette[2] = 0x01U;
    palette[63U * 3U] = 0x11U; palette[63U * 3U + 1U] = 0x22U; palette[63U * 3U + 2U] = 0x33U;
    pens[0] = (unsigned char)((0x3FU << 2) | 1U);  /* blue := 0xFC | 1 */
    pens[1] = (unsigned char)((0x20U << 2) | 2U);  /* red := 0x80 | 3 */
    pens[2] = (unsigned char)((0x01U << 2) | 3U);  /* green := 0x04 | 2 */
    pens[3] = (unsigned char)(63U << 2);           /* base colour 63 */
    CHECK(oc_shot_ham_row(pens, 4UL, 8U, palette, rgb) == 1);
    CHECK(rgb[0] == 0x03U && rgb[1] == 0x02U && rgb[2] == 0xFDU);
    CHECK(rgb[3] == 0x83U && rgb[4] == 0x02U && rgb[5] == 0xFDU);
    CHECK(rgb[6] == 0x83U && rgb[7] == 0x06U && rgb[8] == 0xFDU);
    CHECK(rgb[9] == 0x11U && rgb[10] == 0x22U && rgb[11] == 0x33U);
    /* Other depths and missing buffers are refused; rgb stays. */
    memset(rgb, 0xEE, sizeof(rgb));
    CHECK(oc_shot_ham_row(pens, 4UL, 5U, palette, rgb) == 0 && rgb[0] == 0xEEU);
    CHECK(oc_shot_ham_row(NULL, 4UL, 6U, palette, rgb) == 0);
    CHECK(oc_shot_ham_row(pens, 4UL, 6U, NULL, rgb) == 0);
    CHECK(oc_shot_ham_row(pens, 0UL, 6U, palette, rgb) == 1 && rgb[0] == 0xEEU);
}

/* Follow-up #40: a row read that fails or stops short is never encoded. */
static void test_read_complete(void)
{
    CHECK(oc_shot_read_complete(640L, 640UL) == 1);
    CHECK(oc_shot_read_complete(656L, 640UL) == 1);   /* rounded up to 16 */
    CHECK(oc_shot_read_complete(639L, 640UL) == 0);   /* short */
    CHECK(oc_shot_read_complete(0L, 640UL) == 0);     /* nothing read */
    CHECK(oc_shot_read_complete(-1L, 640UL) == 0);    /* failure */
    CHECK(oc_shot_read_complete(-1L, 0UL) == 0);
    CHECK(oc_shot_read_complete(0L, 0UL) == 1);
}

/* B-W20 (1.0.20): a press without a device identity says so, not
 * "open a chat"; the options requester names the same reason. */
static void test_no_identity_text(void)
{
    oc_shot_flow flow;
    oc_shot_trigger trigger;
    oc_shot_options options;
    oc_shot_options_defaults(&options);
    oc_shot_flow_init(&flow);
    trigger_init(&trigger, OC_SHOT_ORIGIN_BUTTON, 1);
    trigger.refused = 1;
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_NONE);
    CHECK(oc_shot_trigger_none_text(&trigger) == MSG_SHOT_NO_IDENTITY);
    trigger_init(&trigger, OC_SHOT_ORIGIN_HOTKEY, 1);
    trigger.refused = 1;
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_NONE);
    CHECK(oc_shot_trigger_none_text(&trigger) == MSG_SHOT_NO_IDENTITY);
    /* Identity there, no chat. */
    trigger_init(&trigger, OC_SHOT_ORIGIN_BUTTON, 1);
    trigger.session_key = "";
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_NONE);
    CHECK(oc_shot_trigger_none_text(&trigger) == MSG_SHOT_NO_CHAT);
    CHECK(oc_shot_trigger_none_text(NULL) == MSG_SHOT_NO_CHAT);
    /* Settings item without identity: Capture off, said why. */
    trigger_init(&trigger, OC_SHOT_ORIGIN_SETTINGS, 1);
    trigger.refused = 1;
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_OPTIONS);
    CHECK(flow.capture_allowed == 0 && oc_shot_flow_capture_off_text(&flow) == MSG_SHOT_NO_IDENTITY);
    CHECK(oc_shot_flow_cancel(&flow) == OC_SHOT_STEP_END);
    /* Settings item with identity but no chat: the old text. */
    oc_shot_flow_init(&flow);
    trigger_init(&trigger, OC_SHOT_ORIGIN_SETTINGS, 1);
    trigger.session_key = "";
    CHECK(oc_shot_flow_trigger(&flow, &trigger, &options) == OC_SHOT_STEP_OPTIONS);
    CHECK(flow.capture_allowed == 0 && oc_shot_flow_capture_off_text(&flow) == MSG_SHOT_OPTIONS_FULL);
    CHECK(oc_shot_flow_capture_off_text(NULL) == MSG_SHOT_OPTIONS_FULL);
}

int main(void)
{
    test_ham_ehb();
    test_read_complete();
    test_key_states();
    test_options();
    test_no_identity_text();
    test_geometry();
    test_hotkey_keys();
    test_hotkey_screen();
    test_apply_capture_cancel();
    test_settings_origin();
    test_refusals();
    test_button_full();
    test_window_modes();
    test_hide_and_cancel();
    test_cue();
    test_countdown();
    test_watchdog();
    test_refusal_cue();
    test_texts();
    if (failures != 0U) {
        printf("oc_shot: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("oc_shot tests passed (%u checks)\n", checks);
    return 0;
}
