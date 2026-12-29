#include <stdio.h>
#include <string.h>

#include "openclaw/oc_app_start.h"

/*
 * Characterization of the chat window's start, menu and exit decisions as
 * run() in src/openclaw_app.c made them inline up to 0.9.18. Every case
 * names the earlier branch it pins, including the less obvious orders
 * (NEWTHREAD without an identity falls through to MESSAGE=; a missing
 * Gateway wins over every argument).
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

static oc_app_start_input base_input(void)
{
    oc_app_start_input input;
    memset(&input, 0, sizeof(input));
    input.history_limit = 50U;
    input.default_history = 200U;
    return input;
}

static oc_app_start_plan decide(const oc_app_start_input *input)
{
    oc_app_start_plan plan;
    memset(&plan, 0xA5, sizeof(plan));
    oc_app_start_decide(input, &plan);
    return plan;
}

static void test_start_normal(void)
{
    oc_app_start_input input;
    oc_app_start_plan plan;
    input = base_input();
    plan = decide(&input);
    CHECK(plan.action == OC_APP_START_NAVIGATE);
    CHECK(plan.history_limit == 50U);
    CHECK(plan.show_no_gateway_status == 0);
    CHECK(plan.open_connection_prefs == 0);

    /* HISTORY=0: roster only, the page size falls back to the default. */
    input.history_limit = 0U;
    plan = decide(&input);
    CHECK(plan.action == OC_APP_START_SESSIONS);
    CHECK(plan.history_limit == 200U);

    /* HISTORY=0 but a restored chat must be checked: navigate anyway. */
    input.check_restored_chat = 1;
    plan = decide(&input);
    CHECK(plan.action == OC_APP_START_NAVIGATE);
    CHECK(plan.history_limit == 200U);

    /* Extremes of the configured page size pass through unchanged. */
    input = base_input();
    input.history_limit = 1U;
    CHECK(decide(&input).history_limit == 1U);
    input.history_limit = 0xFFFFFFFFU;
    CHECK(decide(&input).history_limit == 0xFFFFFFFFU);
    CHECK(decide(&input).action == OC_APP_START_NAVIGATE);
}

static void test_start_no_gateway(void)
{
    oc_app_start_input input;
    oc_app_start_plan plan;
    input = base_input();
    input.gateway_missing = 1;
    plan = decide(&input);
    CHECK(plan.action == OC_APP_START_NO_GATEWAY);
    CHECK(plan.show_no_gateway_status == 1);
    CHECK(plan.open_connection_prefs == 1);
    CHECK(plan.history_limit == 50U);

    /* The entropy/identity status is kept while an identity is missing. */
    input.need_identity = 1;
    plan = decide(&input);
    CHECK(plan.action == OC_APP_START_NO_GATEWAY);
    CHECK(plan.show_no_gateway_status == 0);
    CHECK(plan.open_connection_prefs == 1);

    /* AUTOPREFS already opened a page: do not replace it. */
    input.auto_prefs = 1;
    plan = decide(&input);
    CHECK(plan.open_connection_prefs == 0);

    /* A missing Gateway wins over every start argument. */
    input = base_input();
    input.gateway_missing = 1;
    input.auto_new_thread = 1;
    input.has_auto_message = 1;
    input.history_limit = 0U;
    plan = decide(&input);
    CHECK(plan.action == OC_APP_START_NO_GATEWAY);
    CHECK(plan.history_limit == 200U);
}

static void test_start_arguments(void)
{
    oc_app_start_input input;
    oc_app_start_plan plan;
    input = base_input();
    input.auto_new_thread = 1;
    input.has_auto_message = 1;
    plan = decide(&input);
    CHECK(plan.action == OC_APP_START_NEW_THREAD);
    CHECK(plan.show_no_gateway_status == 0);
    CHECK(plan.open_connection_prefs == 0);

    /* NEWTHREAD needs an identity; MESSAGE= is still tried (it reports
     * the missing identity itself). */
    input.need_identity = 1;
    CHECK(decide(&input).action == OC_APP_START_AUTO_MESSAGE);
    input.has_auto_message = 0;
    CHECK(decide(&input).action == OC_APP_START_WAIT);

    input = base_input();
    input.has_auto_message = 1;
    input.need_identity = 1;
    CHECK(decide(&input).action == OC_APP_START_AUTO_MESSAGE);

    /* Without arguments and without an identity: wait for it. */
    input = base_input();
    input.need_identity = 1;
    plan = decide(&input);
    CHECK(plan.action == OC_APP_START_WAIT);
    CHECK(plan.history_limit == 50U);
    input.history_limit = 0U;
    CHECK(decide(&input).history_limit == 200U);
}

static void test_menu(void)
{
    CHECK(oc_app_menu_pick(0U, 0U) == OC_APP_MENU_SETTINGS);
    /* 0.9.37: Screenshot options between Settings and About. */
    CHECK(oc_app_menu_pick(0U, 1U) == OC_APP_MENU_SHOT_OPTIONS);
    CHECK(oc_app_menu_pick(0U, 2U) == OC_APP_MENU_TERMINAL);
    CHECK(oc_app_menu_pick(0U, 3U) == OC_APP_MENU_UPDATE_CHECK);
    CHECK(oc_app_menu_pick(0U, 4U) == OC_APP_MENU_UPDATE_OPTIONS);
    CHECK(oc_app_menu_pick(0U, 5U) == OC_APP_MENU_ABOUT);
    /* 0.9.38: Check for updates and Update options before About; item 6 is the bar (1.0.17: Gateway terminal is item 2). */
    CHECK(oc_app_menu_pick(0U, 6U) == OC_APP_MENU_NONE);
    CHECK(oc_app_menu_pick(0U, 7U) == OC_APP_MENU_QUIT);
    CHECK(oc_app_menu_pick(0U, 8U) == OC_APP_MENU_NONE);
    CHECK(oc_app_menu_pick(1U, 0U) == OC_APP_MENU_COPY);
    CHECK(oc_app_menu_pick(1U, 1U) == OC_APP_MENU_PASTE);
    /* #122: Edit > Unsent message to input after Paste. */
    CHECK(oc_app_menu_pick(1U, 2U) == OC_APP_MENU_UNSENT_TO_INPUT);
    CHECK(oc_app_menu_pick(1U, 3U) == OC_APP_MENU_NONE);
    CHECK(oc_app_menu_pick(2U, 0U) == OC_APP_MENU_NONE);
    /* NOMENU (0x1F) and NOITEM (0x3F) select nothing. */
    CHECK(oc_app_menu_pick(0x1FU, 0x3FU) == OC_APP_MENU_NONE);
    CHECK(oc_app_menu_pick(0U, 0x3FU) == OC_APP_MENU_NONE);
    CHECK(oc_app_menu_pick(1U, 0x3FU) == OC_APP_MENU_NONE);
}

static void test_screen_choice(void)
{
    CHECK(oc_app_want_own_screen(0, 0) == 0);
    CHECK(oc_app_want_own_screen(0, 1) == 1);
    CHECK(oc_app_want_own_screen(1, 1) == 0);
    CHECK(oc_app_want_own_screen(1, 0) == 0);
    CHECK(oc_app_want_own_screen(2, 0) == 1);
    CHECK(oc_app_want_own_screen(2, 1) == 1);
    /* Any other override value counts as "not the own screen". */
    CHECK(oc_app_want_own_screen(3, 1) == 0);
    CHECK(oc_app_want_own_screen(-1, 1) == 0);
}

static void test_window_box(void)
{
    oc_app_window_box saved;
    oc_app_window_box current;
    saved.left = 10L;
    saved.top = 20L;
    saved.width = 640UL;
    saved.height = 400UL;
    current = saved;
    CHECK(oc_app_window_box_save(1, 1, 0, 1, &saved, &current) == 0);
    current.left = 11L;
    CHECK(oc_app_window_box_save(1, 1, 0, 1, &saved, &current) == 1);
    current = saved;
    current.top = -1L;
    CHECK(oc_app_window_box_save(1, 1, 0, 1, &saved, &current) == 1);
    current = saved;
    current.width = 641UL;
    CHECK(oc_app_window_box_save(1, 1, 0, 1, &saved, &current) == 1);
    current = saved;
    current.height = 0UL;
    CHECK(oc_app_window_box_save(1, 1, 0, 1, &saved, &current) == 1);
    /* Nothing saved yet (win_width 0) differs from any open window. */
    saved.width = 0UL;
    current.height = 400UL;
    current.width = 640UL;
    CHECK(oc_app_window_box_save(1, 1, 0, 1, &saved, &current) == 1);
    saved.width = 640UL;
    current.left = 0L;
    /* Each guard alone prevents the write. */
    CHECK(oc_app_window_box_save(0, 1, 0, 1, &saved, &current) == 0);
    CHECK(oc_app_window_box_save(1, 0, 0, 1, &saved, &current) == 0);
    CHECK(oc_app_window_box_save(1, 1, 1, 1, &saved, &current) == 0);
    CHECK(oc_app_window_box_save(1, 1, 0, 0, &saved, &current) == 0);
}

static void test_path_append(void)
{
    char path[12];
    strcpy(path, "PROGDIR:a");
    oc_app_path_append(path, sizeof(path), ".2");
    CHECK(strcmp(path, "PROGDIR:a.2") == 0);
    /* Exactly full: nothing more is appended. */
    oc_app_path_append(path, sizeof(path), ".3");
    CHECK(strcmp(path, "PROGDIR:a.2") == 0);
    /* Truncated to what fits. */
    strcpy(path, "PROGDIR:");
    oc_app_path_append(path, sizeof(path), ".12345");
    CHECK(strcmp(path, "PROGDIR:.12") == 0);
    CHECK(strlen(path) == sizeof(path) - 1U);
    /* Empty suffix and empty path. */
    strcpy(path, "x");
    oc_app_path_append(path, sizeof(path), "");
    CHECK(strcmp(path, "x") == 0);
    path[0] = '\0';
    oc_app_path_append(path, sizeof(path), ".9");
    CHECK(strcmp(path, ".9") == 0);
    /* The byte after the buffer is never written. */
    {
        char guarded[6];
        memset(guarded, 'Z', sizeof(guarded));
        strcpy(guarded, "abc");
        oc_app_path_append(guarded, 5U, "defg");
        CHECK(strcmp(guarded, "abcd") == 0);
        CHECK(guarded[5] == 'Z');
    }
}

int main(void)
{
    test_start_normal();
    test_start_no_gateway();
    test_start_arguments();
    test_menu();
    test_screen_choice();
    test_window_box();
    test_path_append();
    if (failures != 0U) {
        printf("test_app_start: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_app_start: all %u checks passed\n", checks);
    return 0;
}
