#include <stdio.h>
#include <string.h>

#include "openclaw/oc_chat_window.h"
#include "openclaw/oc_text_ids.h"

/*
 * Characterization of the chat window's input as idcmp_hook,
 * update_rmb_trap, copy_marked_text and paste_into_composer in
 * src/openclaw_app.c decided inline up to 0.9.18, now oc_chat_input.c,
 * with the edge cases (tree edges, iconified window, missing identity,
 * key-up codes, the order of trap and context press).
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

static oc_chat_input_state state_of(int window_open, int trapped)
{
    oc_chat_input_state state;
    memset(&state, 0, sizeof(state));
    state.window_open = window_open;
    state.rmb_trapped = trapped;
    state.entropy_open = 1;
    state.tree.present = 1;
    state.tree.left = 10;
    state.tree.top = 20;
    state.tree.width = 100;
    state.tree.height = 50;
    return state;
}

static oc_chat_input_event event_of(oc_chat_input_class kind, int x, int y)
{
    oc_chat_input_event event;
    memset(&event, 0, sizeof(event));
    event.kind = kind;
    event.x = x;
    event.y = y;
    return event;
}

static oc_chat_input_plan plan_of(const oc_chat_input_event *event, const oc_chat_input_state *state)
{
    oc_chat_input_plan plan;
    memset(&plan, 0x5A, sizeof(plan));
    oc_chat_input_plan_message(event, state, &plan);
    return plan;
}

static void test_tree_box(void)
{
    oc_chat_input_state state;
    state = state_of(1, 0);
    /* Left/top edges are inside, right/bottom edges outside. */
    CHECK(oc_chat_input_over_tree(&state, 10, 20));
    CHECK(oc_chat_input_over_tree(&state, 109, 69));
    CHECK(!oc_chat_input_over_tree(&state, 110, 69));
    CHECK(!oc_chat_input_over_tree(&state, 109, 70));
    CHECK(!oc_chat_input_over_tree(&state, 9, 30));
    CHECK(!oc_chat_input_over_tree(&state, 30, 19));
    /* Without an identity the tree takes no right clicks. */
    state.need_identity = 1;
    CHECK(!oc_chat_input_over_tree(&state, 50, 30));
    state.need_identity = 0;
    state.tree.present = 0;
    CHECK(!oc_chat_input_over_tree(&state, 50, 30));
}

static void test_trap_and_context(void)
{
    oc_chat_input_state state;
    oc_chat_input_event event;
    oc_chat_input_plan plan;
    /* Entering the tree sets the trap; moving inside keeps it. */
    state = state_of(1, 0);
    event = event_of(OC_CHAT_INPUT_MOUSEMOVE, 50, 30);
    plan = plan_of(&event, &state);
    CHECK(plan.trap == OC_CHAT_INPUT_TRAP_SET && !plan.context && plan.transcript);
    CHECK(plan.update == OC_CHAT_INPUT_UPDATE_NONE && plan.entropy == OC_CHAT_INPUT_ENTROPY_MOVE);
    state.rmb_trapped = 1;
    plan = plan_of(&event, &state);
    CHECK(plan.trap == OC_CHAT_INPUT_TRAP_KEEP);
    /* Leaving clears it. */
    event = event_of(OC_CHAT_INPUT_MOUSEMOVE, 200, 30);
    plan = plan_of(&event, &state);
    CHECK(plan.trap == OC_CHAT_INPUT_TRAP_CLEAR);
    /* A right press over the tree: the context menu, nothing else. */
    event = event_of(OC_CHAT_INPUT_MOUSEBUTTONS, 50, 30);
    event.menu_down = 1;
    plan = plan_of(&event, &state);
    CHECK(plan.context && plan.trap == OC_CHAT_INPUT_TRAP_KEEP && !plan.transcript);
    CHECK(plan.entropy == OC_CHAT_INPUT_ENTROPY_NONE && !plan.scroll_key);
    /* The trap follows the press's own position first: a press that
     * arrives over the tree before any move still opens the menu. */
    state.rmb_trapped = 0;
    plan = plan_of(&event, &state);
    CHECK(plan.trap == OC_CHAT_INPUT_TRAP_SET && plan.context);
    /* A right press outside (stale trap) clears it and is no context press. */
    state.rmb_trapped = 1;
    event.x = 300;
    plan = plan_of(&event, &state);
    CHECK(plan.trap == OC_CHAT_INPUT_TRAP_CLEAR && !plan.context && plan.transcript);
    /* Other buttons over the tree go to the transcript as before. */
    event = event_of(OC_CHAT_INPUT_MOUSEBUTTONS, 50, 30);
    state.rmb_trapped = 1;
    plan = plan_of(&event, &state);
    CHECK(!plan.context && plan.transcript && plan.entropy == OC_CHAT_INPUT_ENTROPY_NONE);
    /* Without identity: the trap goes, no context menu. */
    state.need_identity = 1;
    event.menu_down = 1;
    plan = plan_of(&event, &state);
    CHECK(plan.trap == OC_CHAT_INPUT_TRAP_CLEAR && !plan.context);
    /* Iconified: no trap, no context, no transcript; entropy still counts. */
    state = state_of(0, 1);
    event = event_of(OC_CHAT_INPUT_MOUSEBUTTONS, 50, 30);
    event.menu_down = 1;
    plan = plan_of(&event, &state);
    CHECK(plan.trap == OC_CHAT_INPUT_TRAP_KEEP && !plan.context && !plan.transcript);
    event = event_of(OC_CHAT_INPUT_MOUSEMOVE, 50, 30);
    plan = plan_of(&event, &state);
    CHECK(plan.trap == OC_CHAT_INPUT_TRAP_KEEP && plan.entropy == OC_CHAT_INPUT_ENTROPY_MOVE);
    /* Keys never change the trap. */
    state = state_of(1, 1);
    event = event_of(OC_CHAT_INPUT_RAWKEY, 300, 300);
    plan = plan_of(&event, &state);
    CHECK(plan.trap == OC_CHAT_INPUT_TRAP_KEEP);
}

static void test_updates(void)
{
    oc_chat_input_state state;
    oc_chat_input_event event;
    oc_chat_input_plan plan;
    state = state_of(1, 0);
    event = event_of(OC_CHAT_INPUT_UPDATE, 0, 0);
    event.refresh_request = 1;
    event.layout_request = 1;
    plan = plan_of(&event, &state);
    /* Refresh wins when both are present; nothing after it. */
    CHECK(plan.update == OC_CHAT_INPUT_UPDATE_REFRESH && plan.transcript);
    CHECK(plan.entropy == OC_CHAT_INPUT_ENTROPY_NONE && !plan.scroll_key);
    event.refresh_request = 0;
    plan = plan_of(&event, &state);
    CHECK(plan.update == OC_CHAT_INPUT_UPDATE_LAYOUT);
    event.layout_request = 0;
    plan = plan_of(&event, &state);
    CHECK(plan.update == OC_CHAT_INPUT_UPDATE_OTHER && plan.entropy == OC_CHAT_INPUT_ENTROPY_NONE);
    /* Iconified: no relayout. */
    state.window_open = 0;
    event.layout_request = 1;
    plan = plan_of(&event, &state);
    CHECK(plan.update == OC_CHAT_INPUT_UPDATE_NONE && !plan.transcript);
}

static void test_keys_and_entropy(void)
{
    static const unsigned int scroll[] = { 0x7AU, 0x7BU, 0x7CU, 0x7DU, 0x4CU, 0x4DU, 0x4EU, 0x4FU,
        0x48U, 0x49U };
    oc_chat_input_state state;
    oc_chat_input_event event;
    oc_chat_input_plan plan;
    unsigned int i;
    for (i = 0U; i < sizeof(scroll) / sizeof(scroll[0]); i++) {
        CHECK(oc_chat_input_scroll_key(scroll[i]));
        CHECK(oc_chat_input_scroll_key(scroll[i] | 0x80U));
    }
    CHECK(!oc_chat_input_scroll_key(0x79U));
    CHECK(!oc_chat_input_scroll_key(0x7EU));
    CHECK(!oc_chat_input_scroll_key(0x4BU));
    CHECK(!oc_chat_input_scroll_key(0x50U));
    CHECK(!oc_chat_input_scroll_key(0x47U));
    CHECK(!oc_chat_input_scroll_key(0x4AU));
    CHECK(!oc_chat_input_scroll_key(0x20U));
    state = state_of(1, 0);
    event = event_of(OC_CHAT_INPUT_RAWKEY, 0, 0);
    event.code = 0x4CU | 0x80U;
    plan = plan_of(&event, &state);
    CHECK(plan.scroll_key && plan.entropy == OC_CHAT_INPUT_ENTROPY_KEY && plan.transcript);
    event.code = 0x20U;
    plan = plan_of(&event, &state);
    CHECK(!plan.scroll_key && plan.entropy == OC_CHAT_INPUT_ENTROPY_KEY);
    /* Scroll keys count while iconified; entropy only while open. */
    state.window_open = 0;
    event.code = 0x7AU;
    plan = plan_of(&event, &state);
    CHECK(plan.scroll_key && !plan.transcript);
    state.entropy_open = 0;
    plan = plan_of(&event, &state);
    CHECK(plan.scroll_key && plan.entropy == OC_CHAT_INPUT_ENTROPY_NONE);
    /* Buttons and other classes feed nothing. */
    state = state_of(1, 0);
    event = event_of(OC_CHAT_INPUT_MOUSEBUTTONS, 300, 300);
    plan = plan_of(&event, &state);
    CHECK(plan.entropy == OC_CHAT_INPUT_ENTROPY_NONE && plan.transcript);
    event = event_of(OC_CHAT_INPUT_OTHER, 50, 30);
    plan = plan_of(&event, &state);
    CHECK(plan.trap == OC_CHAT_INPUT_TRAP_KEEP && plan.transcript && !plan.context);
    CHECK(plan.entropy == OC_CHAT_INPUT_ENTROPY_NONE && plan.update == OC_CHAT_INPUT_UPDATE_NONE);
}

static void test_copy_paste(void)
{
    CHECK(oc_chat_copy_from(0, 1, 1) == OC_CHAT_COPY_NONE);
    /* The marked transcript wins over a marked composer. */
    CHECK(oc_chat_copy_from(1, 1, 1) == OC_CHAT_COPY_TRANSCRIPT);
    CHECK(oc_chat_copy_from(1, 0, 1) == OC_CHAT_COPY_COMPOSER);
    CHECK(oc_chat_copy_from(1, 0, 0) == OC_CHAT_COPY_NOTHING);
    CHECK(oc_chat_copy_text(OC_CHAT_COPY_TRANSCRIPT, 1) == MSG_COPIED);
    CHECK(oc_chat_copy_text(OC_CHAT_COPY_TRANSCRIPT, 0) == MSG_COPY_FAILED);
    CHECK(oc_chat_copy_text(OC_CHAT_COPY_COMPOSER, 1) == MSG_COPIED);
    CHECK(oc_chat_copy_text(OC_CHAT_COPY_COMPOSER, 0) == MSG_COPY_FAILED);
    CHECK(oc_chat_copy_text(OC_CHAT_COPY_NOTHING, 1) == MSG_NOTHING_SELECTED);
    CHECK(oc_chat_copy_text(OC_CHAT_COPY_NONE, 1) == 0UL);
    CHECK(oc_chat_paste_plan(0, 0) == OC_CHAT_PASTE_NONE);
    CHECK(oc_chat_paste_plan(0, 1) == OC_CHAT_PASTE_NONE);
    CHECK(oc_chat_paste_plan(1, 1) == OC_CHAT_PASTE_LATER);
    CHECK(oc_chat_paste_plan(1, 0) == OC_CHAT_PASTE_NOW);
    CHECK(oc_chat_paste_text(1) == MSG_PASTED && oc_chat_paste_text(0) == MSG_PASTE_FAILED);
}

int main(void)
{
    test_tree_box();
    test_trap_and_context();
    test_updates();
    test_keys_and_entropy();
    test_copy_paste();
    if (failures != 0U) {
        printf("test_chat_input: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_chat_input: all %u checks passed\n", checks);
    return 0;
}
