#include <stdio.h>
#include <string.h>

#include "openclaw/oc_app_settings.h"
#include "openclaw/oc_text.h"

/*
 * Characterization of Benutzen/Speichern and the pairing summary as
 * apply_prefs and pair_state_text in src/openclaw_app.c decided them
 * inline up to 0.9.18. Pinned on purpose: pending messages block only a
 * profile or Gateway switch (an unconfigured edited profile counts by its
 * slot alone); the open chat stays only when neither the start session
 * nor the Gateway changed; a node gets the token only when the chat's copy
 * was written and the node has no credentials; the first failed write
 * wins; a started node outranks every restart hint.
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

static void configured(oc_app_config *config, const char *host, unsigned int port)
{
    oc_config_defaults(config);
    strcpy(config->profiles[0].host, host);
    config->profiles[0].port = port;
}

static void test_gate(void)
{
    oc_app_config current;
    oc_app_config edited;
    configured(&current, "nas", 18789U);
    edited = current;
    CHECK(oc_app_prefs_check(1, 0, &current, &edited, "nas:18789") == OC_APP_PREFS_BUSY);
    CHECK(oc_app_prefs_check(1, 1, &current, &edited, "nas:18789") == OC_APP_PREFS_BUSY);
    CHECK(oc_app_prefs_check(0, 0, &current, &edited, "nas:18789") == OC_APP_PREFS_APPLY);
    CHECK(oc_app_prefs_check(0, 1, &current, &edited, "nas:18789") == OC_APP_PREFS_APPLY);
    /* Another address with messages pending: later. Without: now. */
    strcpy(edited.profiles[0].host, "other");
    CHECK(oc_app_prefs_check(0, 1, &current, &edited, "nas:18789") ==
        OC_APP_PREFS_SWITCH_LATER);
    CHECK(oc_app_prefs_check(0, 0, &current, &edited, "nas:18789") == OC_APP_PREFS_APPLY);
    /* Another port is another Gateway. */
    edited = current;
    edited.profiles[0].port = 18790U;
    CHECK(oc_app_prefs_check(0, 1, &current, &edited, "nas:18789") ==
        OC_APP_PREFS_SWITCH_LATER);
    /* Another slot, even with the same address. */
    edited = current;
    CHECK(oc_config_add_profile(&edited) == 1);
    edited.active = 1U;
    strcpy(edited.profiles[1].host, "nas");
    edited.profiles[1].port = 18789U;
    CHECK(oc_app_prefs_check(0, 1, &current, &edited, "nas:18789") ==
        OC_APP_PREFS_SWITCH_LATER);
    /* The same slot without an address has no Gateway id: it may apply. */
    edited = current;
    edited.profiles[0].host[0] = '\0';
    CHECK(oc_app_prefs_check(0, 1, &current, &edited, "nas:18789") == OC_APP_PREFS_APPLY);
    /* Other edits (colours, session, live view) never wait. */
    edited = current;
    edited.live_updates = !current.live_updates;
    strcpy(edited.session_key, "agent:main:other");
    CHECK(oc_app_prefs_check(0, 1, &current, &edited, "nas:18789") == OC_APP_PREFS_APPLY);
}

static void test_edit_and_follow(void)
{
    oc_app_config current;
    oc_app_config edited;
    oc_app_prefs_edit edit;
    oc_app_prefs_follow follow;
    configured(&current, "nas", 18789U);
    edited = current;
    oc_app_prefs_edit_of(&current, &edited, &edit);
    CHECK(edit.session_edited == 0 && edit.name_changed == 0);
    strcpy(edited.session_key, "agent:main:x");
    strcpy(edited.device_name, "A4000");
    oc_app_prefs_edit_of(&current, &edited, &edit);
    CHECK(edit.session_edited == 1 && edit.name_changed == 1);

    edit.session_edited = 0;
    CHECK(oc_app_prefs_keep_session(&edit, "nas:18789", "nas:18789") == 1);
    CHECK(oc_app_prefs_keep_session(&edit, "nas:18789", "other:18789") == 0);
    CHECK(oc_app_prefs_keep_session(&edit, "", "") == 1);
    edit.session_edited = 1;
    CHECK(oc_app_prefs_keep_session(&edit, "nas:18789", "nas:18789") == 0);

    /* Same chat, same Gateway: nothing to reload. */
    oc_app_prefs_follow_of("agent:main:a", "g:1", "agent:main:a", "g:1", 0, &follow);
    CHECK(follow.gateway_changed == 0 && follow.reload == 0);
    /* Another chat: reload, the lists stay. */
    oc_app_prefs_follow_of("agent:main:a", "g:1", "agent:main:b", "g:1", 0, &follow);
    CHECK(follow.gateway_changed == 0 && follow.reload == 1);
    /* Another Gateway: forget and reload, even for the same key. */
    oc_app_prefs_follow_of("agent:main:a", "g:1", "agent:main:a", "g:2", 0, &follow);
    CHECK(follow.gateway_changed == 1 && follow.reload == 1);
    /* Without an identity nothing loads; the Gateway's lists still go. */
    oc_app_prefs_follow_of("agent:main:a", "g:1", "agent:main:b", "g:2", 1, &follow);
    CHECK(follow.gateway_changed == 1 && follow.reload == 0);
    /* A first Gateway (none before) is a change. */
    oc_app_prefs_follow_of("agent:main:main", "", "agent:main:main", "g:1", 0, &follow);
    CHECK(follow.gateway_changed == 1 && follow.reload == 1);
}

static void test_node_token_and_failures(void)
{
    CHECK(oc_app_prefs_node_token_wanted(1, 1, "S:gateway-token", 0) == 1);
    CHECK(oc_app_prefs_node_token_wanted(0, 1, "S:gateway-token", 0) == 0);
    CHECK(oc_app_prefs_node_token_wanted(1, 0, "S:gateway-token", 0) == 0);
    CHECK(oc_app_prefs_node_token_wanted(1, 1, "", 0) == 0);
    CHECK(oc_app_prefs_node_token_wanted(1, 1, NULL, 0) == 0);
    CHECK(oc_app_prefs_node_token_wanted(1, 1, "S:gateway-token", 1) == 0);

    CHECK(oc_app_prefs_write_failure(1, 1, 1) == 0UL);
    CHECK(oc_app_prefs_write_failure(0, 0, 0) == MSG_PREFS_WRITE_FAILED);
    CHECK(oc_app_prefs_write_failure(0, 1, 1) == MSG_PREFS_WRITE_FAILED);
    CHECK(oc_app_prefs_write_failure(1, 0, 0) == MSG_PREFS_SAVED_TOKEN_FAILED);
    CHECK(oc_app_prefs_write_failure(1, 1, 0) == MSG_PREFS_SAVED_NODE_FAILED);
}

static int report_is(const oc_app_prefs_outcome *outcome, unsigned long first,
    unsigned long token, unsigned long node)
{
    char text[256];
    char expected[256];
    oc_app_prefs_report(text, sizeof(text), outcome);
    strcpy(expected, oc_text(first));
    if (token != 0UL) {
        strcat(expected, "; ");
        strcat(expected, oc_text(token));
    }
    strcat(expected, "; ");
    strcat(expected, oc_text(node));
    if (strcmp(text, expected) != 0) printf("  got \"%s\"\n  want \"%s\"\n", text, expected);
    return strcmp(text, expected) == 0;
}

static void test_report(void)
{
    oc_app_prefs_outcome outcome;
    memset(&outcome, 0, sizeof(outcome));
    CHECK(report_is(&outcome, MSG_PREFS_USED, 0UL, MSG_NODE_LINK_RESTART));
    outcome.save_envarc = 1;
    CHECK(report_is(&outcome, MSG_PREFS_SAVED, 0UL, MSG_NODE_LINK_RESTART));
    outcome.name_changed = 1;
    CHECK(report_is(&outcome, MSG_PREFS_SAVED, 0UL, MSG_NODE_NAME_RESTART));
    outcome.name_followed = 1;
    CHECK(report_is(&outcome, MSG_PREFS_SAVED, 0UL, MSG_NODE_RENAMED_RELOGIN));
    /* A changed link mode needs a node restart whatever the name did. */
    outcome.exec_changed = 1;
    CHECK(report_is(&outcome, MSG_PREFS_SAVED, 0UL, MSG_NODE_LINK_MODE_RESTART));
    outcome.have_token = 1;
    CHECK(report_is(&outcome, MSG_PREFS_SAVED, MSG_TOKEN_STORED, MSG_NODE_LINK_MODE_RESTART));
    outcome.node_token = 1;
    CHECK(report_is(&outcome, MSG_PREFS_SAVED, MSG_TOKEN_BOTH, MSG_NODE_LINK_MODE_RESTART));
    /* A started node outranks every restart hint. */
    outcome.node_started = 1;
    CHECK(report_is(&outcome, MSG_PREFS_SAVED, MSG_TOKEN_BOTH, MSG_NODE_STARTED_APPROVE));
    /* A short buffer is cut, never overrun. */
    {
        char small[6];
        oc_app_prefs_report(small, sizeof(small), &outcome);
        CHECK(strlen(small) == 5U);
    }
}

static void test_pair_state(void)
{
    CHECK(oc_app_pair_state(0, OC_CREDSTORE_OK, 1) == MSG_PAIR_NO_GATEWAY);
    CHECK(oc_app_pair_state(1, OC_CREDSTORE_OK, 1) == MSG_PAIR_PAIRED);
    CHECK(oc_app_pair_state(1, OC_CREDSTORE_OK, 0) == MSG_PAIR_PENDING);
    CHECK(oc_app_pair_state(1, OC_CREDSTORE_NOT_FOUND, 0) == MSG_PAIR_NONE);
    CHECK(oc_app_pair_state(1, OC_CREDSTORE_GATEWAY_MISMATCH, 0) == MSG_PAIR_OTHER);
    CHECK(oc_app_pair_state(1, OC_CREDSTORE_CORRUPT, 0) == MSG_PAIR_UNREADABLE);
    CHECK(oc_app_pair_state(1, OC_CREDSTORE_IO_ERROR, 1) == MSG_PAIR_UNREADABLE);
    CHECK(oc_app_pair_state(1, OC_CREDSTORE_STATE_INVALID, 1) == MSG_PAIR_UNREADABLE);
}

int main(void)
{
    test_gate();
    test_edit_and_follow();
    test_node_token_and_failures();
    test_report();
    test_pair_state();
    if (failures != 0U) {
        printf("app settings tests failed: %u of %u\n", failures, checks);
        return 1;
    }
    printf("app settings tests passed: %u checks\n", checks);
    return 0;
}
