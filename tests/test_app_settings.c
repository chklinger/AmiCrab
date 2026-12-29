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

static void gateway_of(const oc_config_profile *profile, char *output)
{
    output[0] = '\0';
    (void)oc_app_profile_token_binding(profile, output, OC_TOKEN_BINDING_CAPACITY);
}

#define PIN "0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF"

static int planned(const oc_app_token_plan *plan, unsigned int slot,
    oc_app_token_action action, const char *owner)
{
    if (plan->action[slot] != (unsigned char)action) return 0;
    return action != OC_APP_TOKEN_BIND || strcmp(plan->owner[slot], owner) == 0;
}

static int plan_empty(const oc_app_token_plan *plan)
{
    unsigned int slot;
    for (slot = 0U; slot < OC_CONFIG_PROFILES_MAX; slot++)
        if (plan->action[slot] != OC_APP_TOKEN_KEEP) return 0;
    return 1;
}

/* #5: what happens to the unbound pending tokens of the slot files. Never
 * a deletion: only bindings to the Gateway they were meant for, or to
 * none. Stored pairings are never touched. */
static void test_token_plan(void)
{
    oc_app_config current;
    oc_app_config edited;
    oc_app_token_plan plan;
    oc_app_token_plan pending;
    oc_app_token_owners owners;
    char a[OC_TOKEN_BINDING_CAPACITY];
    char b[OC_TOKEN_BINDING_CAPACITY];
    char c[OC_TOKEN_BINDING_CAPACITY];
    unsigned int i;
    oc_config_defaults(&current);
    strcpy(current.profiles[0].host, "a");
    for (i = 1U; i < 3U; i++) {
        CHECK(oc_config_add_profile(&current) == (int)i);
        strcpy(current.profiles[i].host, i == 1U ? "b" : "c");
    }
    gateway_of(&current.profiles[0], a);
    gateway_of(&current.profiles[1], b);
    gateway_of(&current.profiles[2], c);
    CHECK(strcmp(a, "a:18789#ws") == 0);
    oc_app_token_owners_of(&current, &owners);
    CHECK(owners.used == 7U);
    CHECK(strcmp(owners.gateway[1], b) == 0);

    /* As loaded: each used slot's unbound token gets its Gateway, unused
     * slots' tokens get none, a profile without a Gateway keeps it. */
    strcpy(current.profiles[2].host, "");
    oc_app_token_plan_loaded(&current, &plan);
    CHECK(planned(&plan, 0U, OC_APP_TOKEN_BIND, a));
    CHECK(planned(&plan, 1U, OC_APP_TOKEN_BIND, b));
    CHECK(planned(&plan, 2U, OC_APP_TOKEN_KEEP, NULL));
    CHECK(planned(&plan, 3U, OC_APP_TOKEN_ORPHAN, NULL));
    CHECK(planned(&plan, 4U, OC_APP_TOKEN_ORPHAN, NULL));
    strcpy(current.profiles[2].host, "c");

    /* Nothing changed in the list: nothing to do. */
    edited = current;
    edited.live_updates = !current.live_updates;
    oc_app_token_plan_edit(&current, &edited, &plan);
    CHECK(plan_empty(&plan));

    /* Middle removed: its token is bound to its own Gateway (kept for a
     * reboot into the ENVARC: list), the third keeps slot 2. */
    edited = current;
    CHECK(oc_config_remove_profile(&edited, 1U) == 1);
    oc_app_token_plan_edit(&current, &edited, &plan);
    CHECK(planned(&plan, 1U, OC_APP_TOKEN_BIND, b));
    CHECK(planned(&plan, 2U, OC_APP_TOKEN_KEEP, NULL));
    CHECK(planned(&plan, 0U, OC_APP_TOKEN_KEEP, NULL));

    /* A profile added: whatever an earlier list left in its slot is no
     * one's. */
    edited = current;
    CHECK(oc_config_add_profile(&edited) == 3);
    CHECK(edited.profiles[3].file_slot == 3U);
    oc_app_token_plan_edit(&current, &edited, &plan);
    CHECK(planned(&plan, 3U, OC_APP_TOKEN_ORPHAN, NULL));

    /* Same profile, another address: the unbound token was for the old. */
    edited = current;
    strcpy(edited.profiles[0].host, "x");
    oc_app_token_plan_edit(&current, &edited, &plan);
    CHECK(planned(&plan, 0U, OC_APP_TOKEN_BIND, a));
    edited.profiles[0].port = current.profiles[0].port + 1U;
    strcpy(edited.profiles[0].host, "a");
    oc_app_token_plan_edit(&current, &edited, &plan);
    CHECK(planned(&plan, 0U, OC_APP_TOKEN_BIND, a));
    /* Review #5: TLS switched on, or another pin, is another Gateway for
     * the token too (the credential id "host:port" stays the same). */
    edited = current;
    edited.profiles[0].tls = 1;
    strcpy(edited.profiles[0].tls_fingerprint, PIN);
    oc_app_token_plan_edit(&current, &edited, &plan);
    CHECK(planned(&plan, 0U, OC_APP_TOKEN_BIND, a));
    current = edited;
    gateway_of(&current.profiles[0], a);
    CHECK(strcmp(a, "a:18789#wss:" PIN) == 0);
    edited = current;
    edited.profiles[0].tls_fingerprint[0] = '1';
    oc_app_token_plan_edit(&current, &edited, &plan);
    CHECK(planned(&plan, 0U, OC_APP_TOKEN_BIND, a));
    /* The same pin in colon form is the same binding: nothing to do. */
    strcpy(edited.profiles[0].tls_fingerprint,
        "01:23:45:67:89:ab:cd:ef:01:23:45:67:89:ab:cd:ef:01:23:45:67:89:ab:cd:ef:01:23:45:67:89:ab:cd:ef");
    oc_app_token_plan_edit(&current, &edited, &plan);
    CHECK(plan_empty(&plan));
    /* TLS without a valid pin has no binding: no token is written for it
     * and the slot's unbound token is left unbound by the loader. */
    edited.profiles[0].tls_fingerprint[0] = '\0';
    gateway_of(&edited.profiles[0], c);
    CHECK(c[0] == '\0');
    CHECK(!oc_app_settings_token_binding(&edited, c, sizeof(c)));
    oc_app_token_plan_loaded(&edited, &plan);
    CHECK(planned(&plan, 0U, OC_APP_TOKEN_KEEP, NULL));
    current.profiles[0].tls = 0;
    current.profiles[0].tls_fingerprint[0] = '\0';
    gateway_of(&current.profiles[0], a);
    gateway_of(&current.profiles[2], c);
    CHECK(oc_app_settings_token_binding(&current, b, sizeof(b)));
    CHECK(strcmp(b, a) == 0);
    gateway_of(&current.profiles[1], b);

    /* A first Gateway for a profile without one: the installer's token is
     * meant for it and stays unbound. */
    edited = current;
    strcpy(current.profiles[2].host, "");
    strcpy(edited.profiles[2].host, "c");
    oc_app_token_plan_edit(&current, &edited, &plan);
    CHECK(plan_empty(&plan));
    strcpy(current.profiles[2].host, "c");

    /* Removed and the slot taken again in the same copy (full list): the
     * old profile's token is bound to its Gateway, not handed on. */
    edited = current;
    CHECK(oc_config_add_profile(&edited) == 3);
    CHECK(oc_config_add_profile(&edited) == 4);
    current = edited;
    current.retired_files = 0U;
    CHECK(oc_config_remove_profile(&edited, 0U) == 1);
    CHECK(oc_config_add_profile(&edited) == 4);
    CHECK(edited.profiles[4].file_slot == 0U);
    strcpy(edited.profiles[4].host, "z");
    oc_app_token_plan_edit(&current, &edited, &plan);
    CHECK(planned(&plan, 0U, OC_APP_TOKEN_BIND, a));
    /* A removed profile without a Gateway: its token goes to none. */
    strcpy(current.profiles[0].host, "");
    oc_app_token_plan_edit(&current, &edited, &plan);
    CHECK(planned(&plan, 0U, OC_APP_TOKEN_ORPHAN, NULL));

    /* A failed write: the retry plans against the adopted model (nothing
     * left to see), so the pending step must survive the merge. */
    memset(&pending, 0, sizeof(pending));
    edited = current;
    strcpy(current.profiles[0].host, "a");
    CHECK(oc_config_remove_profile(&edited, 1U) == 1);
    oc_app_token_plan_edit(&current, &edited, &plan);
    oc_app_token_plan_merge(&pending, &plan);
    CHECK(planned(&pending, 1U, OC_APP_TOKEN_BIND, b));
    current = edited;
    current.retired_files = 0U;
    edited.retired_files = 0U;
    oc_app_token_plan_edit(&current, &edited, &plan);
    CHECK(plan_empty(&plan));
    oc_app_token_plan_merge(&pending, &plan);
    CHECK(planned(&pending, 1U, OC_APP_TOKEN_BIND, b));
    /* A later step for the same slot does not replace the first owner. */
    oc_app_token_plan_loaded(&current, &plan);
    CHECK(planned(&plan, 1U, OC_APP_TOKEN_ORPHAN, NULL));
    oc_app_token_plan_merge(&pending, &plan);
    CHECK(planned(&pending, 1U, OC_APP_TOKEN_BIND, b));
    /* Speichern keeps a slot's unbound token only with nothing pending. */
    CHECK(!oc_app_token_keep_unbound(&pending, 1U));
    CHECK(oc_app_token_keep_unbound(&pending, 0U) == planned(&pending, 0U, OC_APP_TOKEN_KEEP, NULL));
    CHECK(!oc_app_token_keep_unbound(&pending, OC_CONFIG_PROFILES_MAX));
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

/* #4: a failed list write keeps the typed token out of every slot file;
 * the report claims nothing that was not written. */
static void test_written_only(void)
{
    oc_app_prefs_outcome outcome;
    CHECK(oc_app_prefs_token_writable(1, "gw:18789#ws"));
    CHECK(oc_app_prefs_token_writable(1, "gw:443#wss:" PIN));
    CHECK(!oc_app_prefs_token_writable(0, "gw:18789#ws"));
    /* The credential id alone does not say transport and pin. */
    CHECK(!oc_app_prefs_token_writable(1, "gw:18789"));
    CHECK(!oc_app_prefs_token_writable(1, ""));
    CHECK(!oc_app_prefs_token_writable(1, NULL));
    CHECK(!oc_app_prefs_token_writable(1, "bad id"));
    memset(&outcome, 0, sizeof(outcome));
    outcome.have_token = 1;
    outcome.node_token = 1;
    outcome.exec_changed = 1;
    outcome.name_changed = 1;
    oc_app_prefs_settle(&outcome, 1, 1);
    CHECK(outcome.have_token && outcome.node_token && outcome.exec_changed &&
        outcome.name_changed);
    oc_app_prefs_settle(&outcome, 0, 1);
    CHECK(!outcome.have_token && !outcome.node_token && outcome.exec_changed);
    outcome.have_token = 1;
    oc_app_prefs_settle(&outcome, 1, 0);
    CHECK(outcome.have_token && !outcome.exec_changed && !outcome.name_changed);
    /* Not written: the link mode is not said to change at the restart. */
    outcome.save_envarc = 1;
    outcome.have_token = 0;
    outcome.exec_changed = 1;
    oc_app_prefs_settle(&outcome, 1, 0);
    CHECK(report_is(&outcome, MSG_PREFS_SAVED, 0UL, MSG_NODE_LINK_RESTART));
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
    /* Review #5: another transport or pin, or a record of an earlier
     * version, is never shown as paired. */
    CHECK(oc_app_pair_state(1, OC_CREDSTORE_TRANSPORT_MISMATCH, 1) == MSG_PAIR_TRANSPORT);
    CHECK(oc_app_pair_state(1, OC_CREDSTORE_TRANSPORT_UNKNOWN, 1) == MSG_PAIR_TRANSPORT);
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
    test_token_plan();
    test_written_only();
    test_report();
    test_pair_state();
    if (failures != 0U) {
        printf("app settings tests failed: %u of %u\n", failures, checks);
        return 1;
    }
    printf("app settings tests passed: %u checks\n", checks);
    return 0;
}
