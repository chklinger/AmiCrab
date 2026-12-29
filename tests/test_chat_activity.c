#include <stdio.h>
#include <string.h>

#include "openclaw/oc_chat.h"
#include "openclaw/oc_chat_activity.h"
#include "openclaw/oc_chat_outbox.h"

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

#define CHAT_MAIN "agent:main:main"
#define CHAT_A "agent:main:amiga-a"
#define CHAT_B "agent:main:amiga-b"
#define CHAT_C "agent:main:telegram-c"

#define TOKENS 512U
static oc_json_token tokens[TOKENS];

static char frame[2048];

static const char *chat_frame(const char *key, const char *run, const char *state)
{
    snprintf(frame, sizeof(frame),
        "{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"%s\",\"sessionKey\":\"%s\","
        "\"seq\":3,\"state\":\"%s\"%s},\"seq\":41}",
        run, key, state,
        strcmp(state, "final") == 0
            ? ",\"message\":{\"role\":\"assistant\",\"content\":[{\"type\":\"text\",\"text\":\"Hi\"}]}"
            : (strcmp(state, "delta") == 0 ? ",\"deltaText\":\"Hi\"" : ""));
    return frame;
}

static const char *agent_frame(const char *key, const char *run, const char *stream, const char *data)
{
    snprintf(frame, sizeof(frame),
        "{\"type\":\"event\",\"event\":\"agent\",\"payload\":{\"runId\":\"%s\",\"stream\":\"%s\","
        "\"ts\":1,\"seq\":2,\"data\":%s,\"sessionKey\":\"%s\"},\"seq\":42}",
        run, stream, data, key);
    return frame;
}

static oc_chat_run_signal_kind decode_kind(const char *json, oc_chat_run_signal *signal)
{
    if (oc_chat_decode_run_signal(json, strlen(json), tokens, TOKENS, signal) != OC_OK)
        return (oc_chat_run_signal_kind)99;
    return signal->kind;
}

static void test_decoder(void)
{
    oc_chat_run_signal signal;
    const char *json;
    CHECK(decode_kind(chat_frame(CHAT_B, "r1", "delta"), &signal) == OC_CHAT_RUN_SIGNAL_ACTIVE);
    CHECK(strcmp(signal.session_key, CHAT_B) == 0 && strcmp(signal.run_id, "r1") == 0);
    CHECK(signal.chat_event == 1);
    CHECK(decode_kind(chat_frame(CHAT_B, "r1", "final"), &signal) == OC_CHAT_RUN_SIGNAL_END);
    CHECK(decode_kind(chat_frame(CHAT_B, "r1", "aborted"), &signal) == OC_CHAT_RUN_SIGNAL_END);
    CHECK(decode_kind(chat_frame(CHAT_B, "r1", "error"), &signal) == OC_CHAT_RUN_SIGNAL_END);
    /* A silent final (no message) still ends the run. */
    json = "{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"r2\",\"sessionKey\":\""
        CHAT_A "\",\"seq\":9,\"state\":\"final\"},\"seq\":43}";
    CHECK(decode_kind(json, &signal) == OC_CHAT_RUN_SIGNAL_END);
    CHECK(decode_kind(agent_frame(CHAT_C, "r3", "lifecycle", "{\"phase\":\"start\"}"), &signal) ==
        OC_CHAT_RUN_SIGNAL_ACTIVE);
    CHECK(strcmp(signal.session_key, CHAT_C) == 0 && strcmp(signal.run_id, "r3") == 0);
    CHECK(signal.chat_event == 0);
    CHECK(decode_kind(agent_frame(CHAT_C, "r3", "lifecycle", "{\"phase\":\"end\"}"), &signal) ==
        OC_CHAT_RUN_SIGNAL_END);
    CHECK(decode_kind(agent_frame(CHAT_C, "r3", "lifecycle",
        "{\"phase\":\"end\",\"aborted\":true}"), &signal) == OC_CHAT_RUN_SIGNAL_END);
    /* A lifecycle error may be retried: no decision. */
    CHECK(decode_kind(agent_frame(CHAT_C, "r3", "lifecycle", "{\"phase\":\"error\"}"), &signal) ==
        OC_CHAT_RUN_SIGNAL_NONE);
    CHECK(signal.session_key[0] == '\0' && signal.run_id[0] == '\0');
    CHECK(decode_kind(agent_frame(CHAT_C, "r3", "item",
        "{\"kind\":\"tool\",\"phase\":\"start\"}"), &signal) == OC_CHAT_RUN_SIGNAL_ACTIVE);
    CHECK(decode_kind(agent_frame(CHAT_C, "r3", "assistant", "{\"text\":\"x\"}"), &signal) ==
        OC_CHAT_RUN_SIGNAL_ACTIVE);
    CHECK(decode_kind(agent_frame(CHAT_C, "r3", "thinking", "{}"), &signal) ==
        OC_CHAT_RUN_SIGNAL_ACTIVE);
    /* The Gateway's seq-gap notice and unknown streams decide nothing. */
    CHECK(decode_kind(agent_frame(CHAT_C, "r3", "error", "{\"reason\":\"seq gap\"}"), &signal) ==
        OC_CHAT_RUN_SIGNAL_NONE);
    CHECK(decode_kind(agent_frame(CHAT_C, "r3", "compaction", "{}"), &signal) ==
        OC_CHAT_RUN_SIGNAL_NONE);
    /* Without a session key or run id there is nothing to attribute. */
    json = "{\"type\":\"event\",\"event\":\"agent\",\"payload\":{\"runId\":\"r4\",\"stream\":"
        "\"lifecycle\",\"data\":{\"phase\":\"start\"}},\"seq\":44}";
    CHECK(decode_kind(json, &signal) == OC_CHAT_RUN_SIGNAL_NONE);
    json = "{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"\",\"sessionKey\":\""
        CHAT_A "\",\"seq\":1,\"state\":\"delta\"},\"seq\":45}";
    CHECK(decode_kind(json, &signal) == OC_CHAT_RUN_SIGNAL_NONE);
    /* Unknown chat states and other events are no signal. */
    CHECK(decode_kind(chat_frame(CHAT_A, "r5", "status"), &signal) == OC_CHAT_RUN_SIGNAL_NONE);
    json = "{\"type\":\"event\",\"event\":\"tick\",\"payload\":{\"ts\":1},\"seq\":46}";
    CHECK(decode_kind(json, &signal) == OC_CHAT_RUN_SIGNAL_NONE);
    json = "{\"type\":\"event\",\"event\":\"sessions.changed\",\"payload\":{\"sessionKey\":\""
        CHAT_A "\",\"phase\":\"start\",\"runId\":\"r6\"},\"seq\":47}";
    CHECK(decode_kind(json, &signal) == OC_CHAT_RUN_SIGNAL_NONE);
    /* Responses are not events. */
    json = "{\"type\":\"res\",\"id\":\"7\",\"ok\":true,\"payload\":{}}";
    CHECK(oc_chat_decode_run_signal(json, strlen(json), tokens, TOKENS, &signal) ==
        OC_INVALID_ARGUMENT);
    /* A chat frame beyond the token workspace is reported, not guessed. */
    json = chat_frame(CHAT_B, "r1", "final");
    CHECK(oc_chat_decode_run_signal(json, strlen(json), tokens, 4U, &signal) == OC_BUFFER_TOO_SMALL);
    CHECK(signal.kind == OC_CHAT_RUN_SIGNAL_NONE);
    CHECK(oc_chat_decode_run_signal(NULL, 0U, tokens, TOKENS, &signal) == OC_INVALID_ARGUMENT);
}

static void test_roster_flag(void)
{
    static const char json[] =
        "{\"type\":\"res\",\"id\":\"s1\",\"ok\":true,\"payload\":{\"sessions\":["
        "{\"key\":\"" CHAT_MAIN "\",\"hasActiveRun\":true,\"status\":\"running\"},"
        "{\"key\":\"" CHAT_A "\",\"hasActiveRun\":true,\"status\":\"queued\"},"
        "{\"key\":\"" CHAT_B "\",\"status\":\"running\"},"
        "{\"key\":\"" CHAT_C "\",\"hasActiveSubagentRun\":true,\"status\":\"done\"},"
        "{\"key\":\"agent:main:amiga-d\",\"hasActiveRun\":false,\"status\":\"running\"},"
        "{\"key\":\"agent:main:amiga-e\",\"status\":\"done\"},"
        "{\"key\":\"agent:main:amiga-f\"}"
        "]}}";
    static oc_json_token roster_tokens[1024];
    oc_chat_session_entry entries[8];
    unsigned int count;
    count = 0U;
    CHECK(oc_chat_decode_sessions(json, strlen(json), "s1", roster_tokens, 1024U, entries, 8U,
        &count) == OC_OK);
    CHECK(count == 7U);
    if (count != 7U) return;
    /* Idle only when the Gateway says so; queued or a persisted running
     * without live owner is not idle either. */
    CHECK((entries[0].flags & OC_CHAT_SESSION_IDLE) == 0U);
    CHECK((entries[1].flags & OC_CHAT_SESSION_IDLE) == 0U);
    CHECK((entries[2].flags & OC_CHAT_SESSION_IDLE) == 0U);
    CHECK((entries[3].flags & OC_CHAT_SESSION_IDLE) != 0U);
    CHECK((entries[4].flags & OC_CHAT_SESSION_IDLE) != 0U);
    CHECK((entries[5].flags & OC_CHAT_SESSION_IDLE) != 0U);
    CHECK((entries[6].flags & OC_CHAT_SESSION_IDLE) != 0U);
    CHECK((entries[5].flags & OC_CHAT_SESSION_RUNNING) == 0U);
    CHECK((entries[0].flags & OC_CHAT_SESSION_RUNNING) != 0U);
    CHECK((entries[0].flags & OC_CHAT_SESSION_ACTIVE) != 0U);
    /* Queued, a persisted status without live owner, only a subagent, or
     * an owner that says no: active for the archive guard, not running. */
    CHECK((entries[1].flags & OC_CHAT_SESSION_RUNNING) == 0U);
    CHECK((entries[1].flags & OC_CHAT_SESSION_ACTIVE) != 0U);
    CHECK((entries[2].flags & OC_CHAT_SESSION_RUNNING) == 0U);
    CHECK((entries[3].flags & OC_CHAT_SESSION_RUNNING) == 0U);
    CHECK((entries[3].flags & OC_CHAT_SESSION_ACTIVE) != 0U);
    CHECK((entries[4].flags & OC_CHAT_SESSION_RUNNING) == 0U);
    /* Working linked children are their own flag, beside the chat's own
     * (idle) run state; nothing else carries it. */
    CHECK((entries[3].flags & OC_CHAT_SESSION_CHILDREN_ACTIVE) != 0U);
    CHECK((entries[0].flags & OC_CHAT_SESSION_CHILDREN_ACTIVE) == 0U);
    CHECK((entries[1].flags & OC_CHAT_SESSION_CHILDREN_ACTIVE) == 0U);
    CHECK((entries[2].flags & OC_CHAT_SESSION_CHILDREN_ACTIVE) == 0U);
    CHECK((entries[6].flags & OC_CHAT_SESSION_CHILDREN_ACTIVE) == 0U);
}

/*
 * Christian's case: the parent hands work to linked helpers and yields or
 * finishes its own turn. Gateway-shaped compact rows (hasActiveRun false,
 * hasActiveSubagentRun true while helpers work, omitted afterwards).
 */
static void decode_roster(const char *json, oc_chat_session_entry *entries, unsigned int *count)
{
    static oc_json_token roster_tokens[1024];
    *count = 0U;
    CHECK(oc_chat_decode_sessions(json, strlen(json), "s9", roster_tokens, 1024U, entries, 8U,
        count) == OC_OK);
}

static void test_children(void)
{
    static const char working[] =
        "{\"type\":\"res\",\"id\":\"s9\",\"ok\":true,\"payload\":{\"sessions\":["
        "{\"key\":\"" CHAT_A "\",\"rowMode\":\"compact\",\"hasActiveRun\":false,\"status\":\"done\","
        "\"hasActiveSubagentRun\":true,\"childSessions\":[\"agent:main:subagent:h1\","
        "\"agent:main:subagent:h2\"]},"
        "{\"key\":\"" CHAT_B "\",\"rowMode\":\"compact\",\"hasActiveRun\":true,\"status\":\"queued\"},"
        "{\"key\":\"agent:main:subagent:h1\",\"hasActiveRun\":true,\"status\":\"running\","
        "\"hasActiveSubagentRun\":true,\"spawnedBy\":\"" CHAT_A "\"}"
        "]}}";
    static const char done[] =
        "{\"type\":\"res\",\"id\":\"s9\",\"ok\":true,\"payload\":{\"sessions\":["
        "{\"key\":\"" CHAT_A "\",\"rowMode\":\"compact\",\"hasActiveRun\":false,\"status\":\"done\","
        "\"childSessions\":[\"agent:main:subagent:h1\",\"agent:main:subagent:h2\"]},"
        "{\"key\":\"" CHAT_B "\",\"rowMode\":\"compact\",\"hasActiveRun\":true,\"status\":\"queued\"}"
        "]}}";
    oc_chat_activity activity;
    oc_chat_activity_gate gate;
    oc_chat_session_entry rows[8];
    unsigned int count;
    unsigned long report;
    unsigned long now;
    report = 0UL;
    now = 1000UL;
    oc_chat_activity_init(&activity);
    oc_chat_activity_gate_reset(&gate);

    /* Nothing known yet: the parent's own run starts and ends quickly
     * (yields) after spawning a helper. The helper's start (gated to once)
     * asks for a roster check, which finds the working child. */
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "p0", OC_CHAT_RUN_SIGNAL_ACTIVE, ++report, now));
    CHECK(oc_chat_activity_gate_pass(&gate, "agent:main:subagent:h0", "c0",
        OC_CHAT_RUN_SIGNAL_ACTIVE, now));
    CHECK(!oc_chat_activity_gate_pass(&gate, "agent:main:subagent:h0", "c0",
        OC_CHAT_RUN_SIGNAL_ACTIVE, now + 10UL * OC_CHAT_RUN_ACTIVITY_INTERVAL_S));
    CHECK(!oc_chat_activity_signal(&activity, "agent:main:subagent:h0", "c0",
        OC_CHAT_RUN_SIGNAL_ACTIVE, ++report, now));
    CHECK(oc_chat_activity_check_wanted(&activity));
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "p0", OC_CHAT_RUN_SIGNAL_END, ++report, ++now));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_A));
    CHECK(oc_chat_activity_check_due(&activity, now));
    oc_chat_activity_check_started(&activity, now);
    decode_roster(working, rows, &count);
    CHECK(oc_chat_activity_roster(&activity, rows, count, report, ++now));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_A));
    /* Further helper starts while a children fact is known: no extra list. */
    CHECK(!oc_chat_activity_signal(&activity, "agent:main:subagent:h9", "c9",
        OC_CHAT_RUN_SIGNAL_ACTIVE, ++report, now));
    CHECK(!oc_chat_activity_check_wanted(&activity));
    oc_chat_activity_init(&activity);

    /* The parent's own run starts, helpers are spawned, then it yields. */
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "p1", OC_CHAT_RUN_SIGNAL_ACTIVE, ++report, now));
    decode_roster(working, rows, &count);
    CHECK(count == 3U);
    /* (A roster requested just before p1 started.) */
    CHECK(oc_chat_activity_roster(&activity, rows, count, report - 1UL, ++now));
    CHECK(oc_chat_activity_count(&activity) == 2U);
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "p1", OC_CHAT_RUN_SIGNAL_END, ++report, ++now));
    /* The parent's own END does not take the helpers' symbol along. */
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_A));
    /* ... nor does a roster that says the parent itself is idle while the
     * helpers still work. */
    CHECK(!oc_chat_activity_roster(&activity, rows, count, report, ++now));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_A));
    /* A queued-only chat never shows it; a subagent row is never stored. */
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_B));
    CHECK(!oc_chat_activity_running(&activity, NULL, "agent:main:subagent:h1"));
    CHECK(oc_chat_activity_count(&activity) == 1U);
    /* A new own run of the parent and its end keep the children fact. */
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "p2", OC_CHAT_RUN_SIGNAL_ACTIVE, ++report, ++now));
    CHECK(oc_chat_activity_count(&activity) == 2U);
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "p2", OC_CHAT_RUN_SIGNAL_END, ++report, ++now));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_A));
    CHECK(oc_chat_activity_check_wanted(&activity));
    oc_chat_activity_check_started(&activity, now);

    /* Long silent helper work: the regular quiet check confirms it. */
    CHECK(!oc_chat_activity_check_due(&activity, now + OC_CHAT_ACTIVITY_CHECK_S - 1UL));
    now += OC_CHAT_ACTIVITY_CHECK_S;
    CHECK(oc_chat_activity_check_due(&activity, now));
    oc_chat_activity_check_started(&activity, now);
    CHECK(!oc_chat_activity_roster(&activity, rows, count, report, now));
    CHECK(!oc_chat_activity_tick(&activity, now + OC_CHAT_ACTIVITY_STALE_S - 1UL));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_A));

    /* The first helper ends: its END (a subagent key) passes the worker's
     * gate as a hint, is never stored, and asks for a roster check soon. */
    CHECK(oc_chat_activity_gate_pass(&gate, "agent:main:subagent:h1", "c1",
        OC_CHAT_RUN_SIGNAL_END, now));
    CHECK(!oc_chat_activity_check_wanted(&activity));
    CHECK(!oc_chat_activity_signal(&activity, "agent:main:subagent:h1", "c1",
        OC_CHAT_RUN_SIGNAL_END, ++report, ++now));
    CHECK(oc_chat_activity_check_wanted(&activity));
    CHECK(oc_chat_activity_check_due(&activity, now));
    oc_chat_activity_check_started(&activity, now);
    /* The second helper still works: the symbol stays. */
    CHECK(!oc_chat_activity_roster(&activity, rows, count, report, ++now));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_A));
    /* The last helper ends: the check right after it clears the symbol. */
    CHECK(!oc_chat_activity_signal(&activity, "agent:main:subagent:h2", "c2",
        OC_CHAT_RUN_SIGNAL_END, ++report, ++now));
    CHECK(oc_chat_activity_check_due(&activity, now));
    oc_chat_activity_check_started(&activity, now);
    decode_roster(done, rows, &count);
    CHECK(count == 2U);
    CHECK(oc_chat_activity_roster(&activity, rows, count, report, ++now));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_A));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_B));
    CHECK(oc_chat_activity_count(&activity) == 0U);
    /* Nothing left: further ends request no checks, nothing needs a clock. */
    CHECK(!oc_chat_activity_signal(&activity, "agent:main:subagent:h3", "c3",
        OC_CHAT_RUN_SIGNAL_END, ++report, ++now));
    CHECK(!oc_chat_activity_check_wanted(&activity));
    CHECK(!oc_chat_activity_check_due(&activity, now + 10UL * OC_CHAT_ACTIVITY_CHECK_S));

    /* Report order: a roster requested before a newer confirmation, and
     * answered after it, cannot clear that newer children fact. */
    oc_chat_activity_init(&activity);
    decode_roster(working, rows, &count);
    CHECK(oc_chat_activity_roster(&activity, rows, count, 10UL, 2000UL));
    decode_roster(done, rows, &count);
    CHECK(!oc_chat_activity_roster(&activity, rows, count, 9UL, 2001UL));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_A));
    CHECK(oc_chat_activity_roster(&activity, rows, count, 10UL, 2002UL));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_A));

    /* A lost connection hides it like every foreign fact; the reconnect
     * check restores it while helpers still work. Without confirmation it
     * expires after the last-resort limit, never sticks. */
    decode_roster(working, rows, &count);
    CHECK(oc_chat_activity_roster(&activity, rows, count, 11UL, 3000UL));
    CHECK(oc_chat_activity_link_lost(&activity));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_A));
    CHECK(oc_chat_activity_roster(&activity, rows, count, 12UL, 3001UL));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_A));
    CHECK(oc_chat_activity_tick(&activity, 3001UL + OC_CHAT_ACTIVITY_STALE_S));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_A));
}

static void make_entry(oc_chat_session_entry *entry, const char *key, int running)
{
    memset(entry, 0, sizeof(*entry));
    strcpy(entry->key, key);
    if (running) entry->flags = OC_CHAT_SESSION_RUNNING | OC_CHAT_SESSION_ACTIVE;
    else entry->flags = OC_CHAT_SESSION_IDLE;
}

static void test_foreign_runs(void)
{
    oc_chat_activity activity;
    unsigned long report;
    report = 0UL;
    oc_chat_activity_init(&activity);
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_B));
    /* Start in another chat: shown there only, whichever chat is open. */
    CHECK(oc_chat_activity_signal(&activity, CHAT_B, "r1", OC_CHAT_RUN_SIGNAL_ACTIVE, ++report, 100UL));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_B));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_A));
    /* Repeated activity refreshes, no change. */
    CHECK(!oc_chat_activity_signal(&activity, CHAT_B, "r1", OC_CHAT_RUN_SIGNAL_ACTIVE, ++report, 105UL));
    CHECK(oc_chat_activity_count(&activity) == 1U);
    /* Two runs in one chat: the symbol stays until the last ended. */
    CHECK(oc_chat_activity_signal(&activity, CHAT_B, "r2", OC_CHAT_RUN_SIGNAL_ACTIVE, ++report, 106UL));
    CHECK(oc_chat_activity_signal(&activity, CHAT_B, "r1", OC_CHAT_RUN_SIGNAL_END, ++report, 107UL));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_B));
    CHECK(oc_chat_activity_signal(&activity, CHAT_B, "r2", OC_CHAT_RUN_SIGNAL_END, ++report, 108UL));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_B));
    CHECK(activity.started == 2UL && activity.finished == 2UL);
    /* A duplicate end, or a late frame of an ended run, changes nothing. */
    CHECK(!oc_chat_activity_signal(&activity, CHAT_B, "r2", OC_CHAT_RUN_SIGNAL_END, ++report, 109UL));
    CHECK(!oc_chat_activity_signal(&activity, CHAT_B, "r1", OC_CHAT_RUN_SIGNAL_ACTIVE, ++report, 109UL));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_B));
    CHECK(activity.ignored == 1UL);
    /* The same run id in another chat is another run. */
    CHECK(oc_chat_activity_signal(&activity, CHAT_C, "r1", OC_CHAT_RUN_SIGNAL_ACTIVE, ++report, 110UL));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_C));
    /* Keys compare like the sidebar: "main" is agent:main:main. */
    CHECK(oc_chat_activity_signal(&activity, CHAT_MAIN, "h1", OC_CHAT_RUN_SIGNAL_ACTIVE, ++report, 110UL));
    CHECK(oc_chat_activity_running(&activity, NULL, "main"));
    CHECK(oc_chat_activity_signal(&activity, "main", "h1", OC_CHAT_RUN_SIGNAL_END, ++report, 111UL));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_MAIN));
    /* Subagent runs are never sidebar rows. */
    CHECK(!oc_chat_activity_signal(&activity, "agent:main:subagent:x", "s1",
        OC_CHAT_RUN_SIGNAL_ACTIVE, ++report, 111UL));
    CHECK(!oc_chat_activity_signal(&activity, "subagent:x", "s1", OC_CHAT_RUN_SIGNAL_ACTIVE,
        ++report, 111UL));
    CHECK(!oc_chat_activity_signal(&activity, CHAT_A, "", OC_CHAT_RUN_SIGNAL_ACTIVE, ++report, 111UL));
    CHECK(!oc_chat_activity_signal(&activity, CHAT_A, "r9", OC_CHAT_RUN_SIGNAL_NONE, ++report, 111UL));
    CHECK(oc_chat_activity_count(&activity) == 1U);
}

static void test_stale_and_link(void)
{
    oc_chat_activity activity;
    oc_chat_activity_init(&activity);
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "r1", OC_CHAT_RUN_SIGNAL_ACTIVE, 1UL, 1000UL));
    CHECK(oc_chat_activity_signal(&activity, CHAT_B, "r2", OC_CHAT_RUN_SIGNAL_ACTIVE, 2UL, 1100UL));
    /* A lost terminal frame cannot keep the symbol forever. */
    CHECK(!oc_chat_activity_tick(&activity, 1000UL + OC_CHAT_ACTIVITY_STALE_S - 1UL));
    CHECK(oc_chat_activity_tick(&activity, 1000UL + OC_CHAT_ACTIVITY_STALE_S));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_A));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_B));
    CHECK(activity.expired == 1UL);
    /* Fresh evidence restarts the wait. */
    CHECK(!oc_chat_activity_signal(&activity, CHAT_B, "r2", OC_CHAT_RUN_SIGNAL_ACTIVE, 3UL, 1250UL));
    CHECK(!oc_chat_activity_tick(&activity, 1100UL + OC_CHAT_ACTIVITY_STALE_S));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_B));
    /* A clock that went backwards restarts the wait. */
    CHECK(!oc_chat_activity_tick(&activity, 10UL));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_B));
    CHECK(oc_chat_activity_tick(&activity, 10UL + OC_CHAT_ACTIVITY_STALE_S));
    /* Lost connection: everything foreign is unknown. */
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "r3", OC_CHAT_RUN_SIGNAL_ACTIVE, 4UL, 2000UL));
    CHECK(oc_chat_activity_signal(&activity, CHAT_C, "r4", OC_CHAT_RUN_SIGNAL_ACTIVE, 5UL, 2000UL));
    CHECK(oc_chat_activity_link_lost(&activity));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_A));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_C));
    CHECK(activity.dropped == 2UL);
    CHECK(!oc_chat_activity_link_lost(&activity));
    CHECK(oc_chat_activity_count(&activity) == 0U);
    /* Reset forgets the ends too. */
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "r3", OC_CHAT_RUN_SIGNAL_END, 6UL, 2001UL) == 0);
    oc_chat_activity_reset(&activity);
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "r3", OC_CHAT_RUN_SIGNAL_ACTIVE, 1UL, 1UL));
}

static void test_roster(void)
{
    oc_chat_activity activity;
    oc_chat_session_entry rows[3];
    oc_chat_activity_init(&activity);
    /* A run that started before this connection is shown from the roster. */
    make_entry(&rows[0], CHAT_A, 1);
    make_entry(&rows[1], CHAT_B, 0);
    make_entry(&rows[2], CHAT_C, 0);
    CHECK(oc_chat_activity_roster(&activity, rows, 3U, 0UL, 50UL));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_A));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_B));
    /* The same snapshot again changes nothing. */
    CHECK(!oc_chat_activity_roster(&activity, rows, 3U, 0UL, 51UL));
    CHECK(oc_chat_activity_count(&activity) == 1U);
    /* Its end (any run of the chat, after that request) clears it. */
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "x1", OC_CHAT_RUN_SIGNAL_END, 1UL, 60UL));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_A));
    /* A roster requested before that end still says running: stale. */
    CHECK(!oc_chat_activity_roster(&activity, rows, 1U, 0UL, 61UL));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_A));
    /* A later roster (requested after the end) that says running wins. */
    CHECK(oc_chat_activity_roster(&activity, rows, 1U, 1UL, 62UL));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_A));
    /* A concrete run replaces the run-less fact. #116: the Gateway's
     * aggregate behind that fact may count another owner, so its end keeps
     * the chat (unidentified) until a check requested after the end says
     * idle. */
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "x2", OC_CHAT_RUN_SIGNAL_ACTIVE, 2UL, 63UL));
    CHECK(oc_chat_activity_count(&activity) == 1U);
    CHECK(oc_chat_activity_state(&activity, NULL, CHAT_A) == OC_CHAT_ACTIVITY_KNOWN);
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "x2", OC_CHAT_RUN_SIGNAL_END, 3UL, 64UL));
    CHECK(oc_chat_activity_state(&activity, NULL, CHAT_A) == OC_CHAT_ACTIVITY_UNIDENTIFIED);
    CHECK(oc_chat_activity_check_due(&activity, 65UL) && activity.held == 1UL);
    make_entry(&rows[0], CHAT_A, 0);
    CHECK(oc_chat_activity_roster(&activity, rows, 1U, 3UL, 66UL));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_A));
    make_entry(&rows[0], CHAT_A, 1);

    /* Not running at the snapshot: evidence seen before its request ends,
     * evidence seen after it stays. */
    oc_chat_activity_init(&activity);
    CHECK(oc_chat_activity_signal(&activity, CHAT_B, "y1", OC_CHAT_RUN_SIGNAL_ACTIVE, 4UL, 70UL));
    CHECK(oc_chat_activity_signal(&activity, CHAT_C, "y2", OC_CHAT_RUN_SIGNAL_ACTIVE, 6UL, 71UL));
    CHECK(oc_chat_activity_roster(&activity, rows, 3U, 5UL, 72UL));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_B));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_C));
    /* Rows outside the page are not touched. */
    CHECK(oc_chat_activity_signal(&activity, CHAT_MAIN, "y3", OC_CHAT_RUN_SIGNAL_ACTIVE, 7UL, 73UL));
    CHECK(!oc_chat_activity_roster(&activity, rows, 2U, 9UL, 74UL));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_MAIN));
    /* A roster that confirms a running chat restarts its stale clock. */
    make_entry(&rows[0], CHAT_C, 1);
    CHECK(!oc_chat_activity_roster(&activity, rows, 1U, 9UL, 74UL + OC_CHAT_ACTIVITY_STALE_S - 5UL));
    CHECK(oc_chat_activity_tick(&activity, 74UL + OC_CHAT_ACTIVITY_STALE_S));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_C));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_MAIN));
}

/* 1.0.22 #116: a background owner of the chat (counted by the Gateway's
 * hasActiveRun aggregate, no events of its own) outlives the chat's turn;
 * the symbol stays, ends with the Gateway's IDLE, and other chats or
 * processes never light it. */
static void test_background_owner(void)
{
    oc_chat_activity activity;
    oc_chat_session_entry rows[2];
    oc_chat_activity_init(&activity);
    make_entry(&rows[0], CHAT_A, 1);
    make_entry(&rows[1], CHAT_B, 0);
    /* B1: the background job runs, a turn starts and ends: still shown. */
    CHECK(oc_chat_activity_roster(&activity, rows, 2U, 0UL, 10UL));
    CHECK(oc_chat_activity_state(&activity, NULL, CHAT_A) == OC_CHAT_ACTIVITY_UNIDENTIFIED);
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "t1", OC_CHAT_RUN_SIGNAL_ACTIVE, 1UL, 11UL));
    CHECK(oc_chat_activity_state(&activity, NULL, CHAT_A) == OC_CHAT_ACTIVITY_KNOWN);
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "t1", OC_CHAT_RUN_SIGNAL_END, 2UL, 20UL));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_A));
    CHECK(oc_chat_activity_check_due(&activity, 21UL));
    oc_chat_activity_check_started(&activity, 21UL);
    /* The check (after the end) still says running: kept, confirmed. */
    CHECK(!oc_chat_activity_roster(&activity, rows, 2U, 2UL, 22UL));
    CHECK(oc_chat_activity_state(&activity, NULL, CHAT_A) == OC_CHAT_ACTIVITY_UNIDENTIFIED);
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_B));
    /* A roster requested before the end that says idle changes nothing. */
    make_entry(&rows[0], CHAT_A, 0);
    CHECK(!oc_chat_activity_roster(&activity, rows, 1U, 1UL, 23UL));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_A));
    /* The job ends: the next roster says idle and the symbol goes. */
    CHECK(oc_chat_activity_roster(&activity, rows, 1U, 3UL, 30UL));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_A));
    CHECK(oc_chat_activity_count(&activity) == 0U);

    /* B2: a turn confirmed by a RUNNING row (the job started during the
     * turn) hands the aggregate on as well; an abort is an end too. */
    oc_chat_activity_init(&activity);
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "t2", OC_CHAT_RUN_SIGNAL_ACTIVE, 1UL, 40UL));
    make_entry(&rows[0], CHAT_A, 1);
    CHECK(!oc_chat_activity_roster(&activity, rows, 1U, 1UL, 50UL));
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "t2", OC_CHAT_RUN_SIGNAL_END, 2UL, 60UL));
    CHECK(oc_chat_activity_state(&activity, NULL, CHAT_A) == OC_CHAT_ACTIVITY_UNIDENTIFIED);
    make_entry(&rows[0], CHAT_A, 0);
    CHECK(oc_chat_activity_roster(&activity, rows, 1U, 2UL, 61UL));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_A));

    /* B3: an ordinary turn the roster never counted ends as before:
     * nothing held, no extra check. */
    oc_chat_activity_init(&activity);
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "t3", OC_CHAT_RUN_SIGNAL_ACTIVE, 1UL, 70UL));
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "t3", OC_CHAT_RUN_SIGNAL_END, 2UL, 71UL));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_A));
    CHECK(!oc_chat_activity_check_wanted(&activity) && activity.held == 0UL);

    /* B4: two known runs; the backed one ends first: the other one takes
     * the aggregate, so its own end still waits for the Gateway. */
    oc_chat_activity_init(&activity);
    make_entry(&rows[0], CHAT_A, 1);
    CHECK(oc_chat_activity_roster(&activity, rows, 1U, 0UL, 80UL));
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "u1", OC_CHAT_RUN_SIGNAL_ACTIVE, 1UL, 81UL));
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "u2", OC_CHAT_RUN_SIGNAL_ACTIVE, 2UL, 82UL));
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "u1", OC_CHAT_RUN_SIGNAL_END, 3UL, 83UL));
    CHECK(oc_chat_activity_state(&activity, NULL, CHAT_A) == OC_CHAT_ACTIVITY_KNOWN);
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "u2", OC_CHAT_RUN_SIGNAL_END, 4UL, 84UL));
    CHECK(oc_chat_activity_state(&activity, NULL, CHAT_A) == OC_CHAT_ACTIVITY_UNIDENTIFIED);
    CHECK(activity.held == 1UL);

    /* B5: foreign work never lights a chat: other chats' rows and ends,
     * a subagent run key, and a held fact for B only. */
    oc_chat_activity_init(&activity);
    make_entry(&rows[0], CHAT_B, 1);
    CHECK(oc_chat_activity_roster(&activity, rows, 1U, 0UL, 90UL));
    CHECK(oc_chat_activity_signal(&activity, CHAT_B, "v1", OC_CHAT_RUN_SIGNAL_ACTIVE, 1UL, 91UL));
    CHECK(oc_chat_activity_signal(&activity, CHAT_B, "v1", OC_CHAT_RUN_SIGNAL_END, 2UL, 92UL));
    CHECK(!oc_chat_activity_signal(&activity, "agent:main:subagent:x", "s1",
        OC_CHAT_RUN_SIGNAL_ACTIVE, 3UL, 93UL));
    CHECK(oc_chat_activity_state(&activity, NULL, CHAT_A) == OC_CHAT_ACTIVITY_NONE);
    CHECK(oc_chat_activity_state(&activity, NULL, CHAT_MAIN) == OC_CHAT_ACTIVITY_NONE);
    CHECK(oc_chat_activity_state(&activity, NULL, CHAT_B) == OC_CHAT_ACTIVITY_UNIDENTIFIED);
    /* A lost link drops the held fact too (unknown, not running). */
    CHECK(oc_chat_activity_link_lost(&activity));
    CHECK(oc_chat_activity_state(&activity, NULL, CHAT_B) == OC_CHAT_ACTIVITY_NONE);
    /* A held fact the Gateway never confirms ends at the stale limit. */
    CHECK(oc_chat_activity_roster(&activity, rows, 1U, 3UL, 100UL));
    CHECK(oc_chat_activity_tick(&activity, 100UL + OC_CHAT_ACTIVITY_STALE_S));
    CHECK(oc_chat_activity_state(&activity, NULL, CHAT_B) == OC_CHAT_ACTIVITY_NONE);
    CHECK(oc_chat_activity_state(NULL, NULL, CHAT_B) == OC_CHAT_ACTIVITY_NONE);
}

/* A long tool call: no event for minutes must not end the run; the roster
 * check decides, queued or ambiguous rows change nothing. */
static void test_silence_and_checks(void)
{
    oc_chat_activity activity;
    oc_chat_session_entry row;
    unsigned long t;
    oc_chat_activity_init(&activity);
    t = 1000UL;
    /* Started with a tool item, no text. */
    CHECK(oc_chat_activity_signal(&activity, CHAT_B, "tool-1", OC_CHAT_RUN_SIGNAL_ACTIVE, 1UL, t));
    CHECK(!oc_chat_activity_check_due(&activity, t + OC_CHAT_ACTIVITY_CHECK_S - 1UL));
    CHECK(oc_chat_activity_check_due(&activity, t + OC_CHAT_ACTIVITY_CHECK_S));
    /* Silent far beyond the old 180 s: still shown. */
    CHECK(!oc_chat_activity_tick(&activity, t + 300UL));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_B));
    /* A check is posted; the next one waits a full interval. */
    oc_chat_activity_check_started(&activity, t + 300UL);
    CHECK(activity.checks == 1UL);
    CHECK(!oc_chat_activity_check_due(&activity, t + 300UL + OC_CHAT_ACTIVITY_CHECK_S - 1UL));
    /* The roster says queued (active, not running): nothing changes. */
    memset(&row, 0, sizeof(row));
    strcpy(row.key, CHAT_B);
    row.flags = OC_CHAT_SESSION_ACTIVE;
    CHECK(!oc_chat_activity_roster(&activity, &row, 1U, 1UL, t + 301UL));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_B));
    /* Running: confirmed, the clock restarts. */
    make_entry(&row, CHAT_B, 1);
    CHECK(!oc_chat_activity_roster(&activity, &row, 1U, 1UL, t + 302UL));
    CHECK(!oc_chat_activity_check_due(&activity, t + 302UL + OC_CHAT_ACTIVITY_CHECK_S - 1UL));
    CHECK(!oc_chat_activity_tick(&activity, t + 302UL + OC_CHAT_ACTIVITY_STALE_S - 1UL));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_B));
    /* Idle in a later check: ended (its end frame was lost). */
    make_entry(&row, CHAT_B, 0);
    CHECK(oc_chat_activity_roster(&activity, &row, 1U, 1UL, t + 400UL));
    CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_B));
    CHECK(!oc_chat_activity_check_due(&activity, t + 2000UL));
    /* Last resort: unconfirmed for OC_CHAT_ACTIVITY_STALE_S. */
    CHECK(oc_chat_activity_signal(&activity, CHAT_C, "x", OC_CHAT_RUN_SIGNAL_ACTIVE, 2UL, 3000UL));
    CHECK(!oc_chat_activity_tick(&activity, 3000UL + OC_CHAT_ACTIVITY_STALE_S - 1UL));
    CHECK(oc_chat_activity_tick(&activity, 3000UL + OC_CHAT_ACTIVITY_STALE_S));
    /* After a reconnect a check is wanted at once, even without facts. */
    CHECK(!oc_chat_activity_check_wanted(&activity));
    oc_chat_activity_check_soon(&activity);
    CHECK(oc_chat_activity_check_wanted(&activity));
    CHECK(oc_chat_activity_check_due(&activity, 3000UL + OC_CHAT_ACTIVITY_STALE_S + 1UL));
    oc_chat_activity_check_started(&activity, 4000UL);
    CHECK(!oc_chat_activity_check_wanted(&activity));
    /* The reconnect roster restores a run that is still active. */
    make_entry(&row, CHAT_A, 1);
    CHECK(oc_chat_activity_roster(&activity, &row, 1U, 9UL, 4001UL));
    CHECK(oc_chat_activity_running(&activity, NULL, CHAT_A));
}

static void test_own_runs(void)
{
    oc_chat_outbox box;
    oc_chat_activity activity;
    unsigned int slot;
    unsigned int second;
    unsigned int index;
    oc_chat_outbox_init(&box);
    oc_chat_activity_init(&activity);
    CHECK(oc_chat_outbox_enqueue(&box, CHAT_A, "Hallo", 10UL, &slot) == OC_CHAT_OUTBOX_OK);
    /* Typed and waiting locally: not running. */
    CHECK(!oc_chat_activity_running(&activity, &box, CHAT_A));
    CHECK(oc_chat_outbox_next(&box, &index) && index == slot);
    CHECK(oc_chat_outbox_begin_send(&box, slot, "own-1", 11UL));
    /* Written, not acknowledged: not confirmed. */
    CHECK(!oc_chat_activity_running(&activity, &box, CHAT_A));
    (void)oc_chat_outbox_send_result(&box, slot, OC_CHAT_SEND_RESULT_ACCEPTED, "own-1", 12UL);
    CHECK(box.entries[slot].state == OC_CHAT_OUTBOX_WAITING);
    CHECK(oc_chat_activity_running(&activity, &box, CHAT_A));
    CHECK(oc_chat_activity_own(&box, "agent:main:AMIGA-A"));
    CHECK(!oc_chat_activity_running(&activity, &box, CHAT_B));
    /* A second message of the chat waits behind it: still one symbol. */
    CHECK(oc_chat_outbox_enqueue(&box, CHAT_A, "Noch was", 13UL, &second) == OC_CHAT_OUTBOX_OK);
    CHECK(oc_chat_activity_running(&activity, &box, CHAT_A));
    /* Lost connection: the run is in doubt, no longer shown. */
    CHECK(oc_chat_outbox_link_lost(&box, 14UL) == 1U);
    CHECK(box.entries[slot].state == OC_CHAT_OUTBOX_UNCERTAIN);
    CHECK(!oc_chat_activity_running(&activity, &box, CHAT_A));
    /* Its own activity resolves the doubt: shown again. */
    CHECK(oc_chat_outbox_run_event(&box, CHAT_A, "own-1", OC_CHAT_RUN_EVENT_ACTIVITY, 15UL, &index) ==
        OC_CHAT_OUTBOX_ACTIVE);
    CHECK(oc_chat_activity_running(&activity, &box, CHAT_A));
    /* Silent beyond the reply timeout: uncertain, hidden. */
    CHECK(oc_chat_outbox_tick(&box, 15UL + OC_CHAT_OUTBOX_REPLY_TIMEOUT_S + 1UL) == 1U);
    CHECK(!oc_chat_activity_running(&activity, &box, CHAT_A));
    CHECK(oc_chat_outbox_run_event(&box, CHAT_A, "own-1", OC_CHAT_RUN_EVENT_ACTIVITY, 700UL, &index) ==
        OC_CHAT_OUTBOX_ACTIVE);
    /* The end removes it; the queued second message is not running yet. */
    CHECK(oc_chat_outbox_run_event(&box, CHAT_A, "own-1", OC_CHAT_RUN_EVENT_FINAL, 701UL, &index) ==
        OC_CHAT_OUTBOX_ENDED);
    oc_chat_activity_own_end(&activity, CHAT_A, "own-1", 1UL);
    CHECK(!oc_chat_activity_running(&activity, &box, CHAT_A));
    /* A roster requested before that end (stamp 0) still says running:
     * the ended own run is not shown again; a later roster may. */
    {
        oc_chat_session_entry row;
        make_entry(&row, CHAT_A, 1);
        CHECK(!oc_chat_activity_roster(&activity, &row, 1U, 0UL, 701UL));
        CHECK(!oc_chat_activity_running(&activity, &box, CHAT_A));
        CHECK(oc_chat_activity_roster(&activity, &row, 1U, 1UL, 701UL));
        CHECK(oc_chat_activity_running(&activity, &box, CHAT_A));
        make_entry(&row, CHAT_A, 0);
        CHECK(oc_chat_activity_roster(&activity, &row, 1U, 1UL, 701UL));
        CHECK(!oc_chat_activity_running(&activity, &box, CHAT_A));
    }
    /* A late frame of the ended own run is not taken for a foreign run. */
    CHECK(!oc_chat_activity_signal(&activity, CHAT_A, "own-1", OC_CHAT_RUN_SIGNAL_ACTIVE, 2UL, 702UL));
    CHECK(!oc_chat_activity_running(&activity, &box, CHAT_A));
    /* Own and foreign together: either keeps the symbol. */
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "web-1", OC_CHAT_RUN_SIGNAL_ACTIVE, 3UL, 703UL));
    CHECK(oc_chat_outbox_next(&box, &index) && index == second);
    CHECK(oc_chat_outbox_begin_send(&box, second, "own-2", 704UL));
    (void)oc_chat_outbox_send_result(&box, second, OC_CHAT_SEND_RESULT_ACCEPTED, "own-2", 705UL);
    CHECK(oc_chat_activity_signal(&activity, CHAT_A, "web-1", OC_CHAT_RUN_SIGNAL_END, 4UL, 706UL));
    CHECK(oc_chat_activity_running(&activity, &box, CHAT_A));
    CHECK(oc_chat_outbox_run_event(&box, CHAT_A, "own-2", OC_CHAT_RUN_EVENT_ABORTED, 707UL, &index) ==
        OC_CHAT_OUTBOX_ENDED);
    CHECK(!oc_chat_activity_running(&activity, &box, CHAT_A));
}

static void test_bounds(void)
{
    oc_chat_activity activity;
    char key[64];
    char run[16];
    unsigned int i;
    oc_chat_activity_init(&activity);
    for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS + 2U; i++) {
        snprintf(key, sizeof(key), "agent:main:amiga-%u", i);
        snprintf(run, sizeof(run), "r%u", i);
        CHECK(oc_chat_activity_signal(&activity, key, run, OC_CHAT_RUN_SIGNAL_ACTIVE, i + 1UL,
            100UL + i));
    }
    CHECK(oc_chat_activity_count(&activity) == OC_CHAT_ACTIVITY_RUNS);
    CHECK(activity.evicted == 2UL);
    /* The oldest evidence gave way. */
    CHECK(!oc_chat_activity_running(&activity, NULL, "agent:main:amiga-0"));
    CHECK(!oc_chat_activity_running(&activity, NULL, "agent:main:amiga-1"));
    CHECK(oc_chat_activity_running(&activity, NULL, "agent:main:amiga-2"));
    /* Oversized values are refused, not cut into another chat's key. */
    memset(key, 'k', sizeof(key));
    {
        char long_key[OC_CHAT_OUTBOX_KEY_CAPACITY + 8U];
        memset(long_key, 'k', sizeof(long_key));
        long_key[sizeof(long_key) - 1U] = '\0';
        CHECK(!oc_chat_activity_signal(&activity, long_key, "r", OC_CHAT_RUN_SIGNAL_ACTIVE, 99UL, 200UL));
    }
    /* More ends than the ring holds: the oldest is forgotten, never more. */
    oc_chat_activity_init(&activity);
    for (i = 0U; i < OC_CHAT_ACTIVITY_ENDED + 1U; i++) {
        snprintf(run, sizeof(run), "e%u", i);
        (void)oc_chat_activity_signal(&activity, CHAT_B, run, OC_CHAT_RUN_SIGNAL_END, i + 1UL, 300UL);
    }
    CHECK(oc_chat_activity_signal(&activity, CHAT_B, "e0", OC_CHAT_RUN_SIGNAL_ACTIVE, 50UL, 301UL));
    CHECK(!oc_chat_activity_signal(&activity, CHAT_B, "e1", OC_CHAT_RUN_SIGNAL_ACTIVE, 51UL, 301UL));
}

static void test_gate(void)
{
    oc_chat_activity_gate gate;
    oc_chat_activity_gate_reset(&gate);
    CHECK(oc_chat_activity_gate_pass(&gate, CHAT_B, "r1", OC_CHAT_RUN_SIGNAL_ACTIVE, 100UL));
    /* Deltas of the same run within the interval are not reported. */
    CHECK(!oc_chat_activity_gate_pass(&gate, CHAT_B, "r1", OC_CHAT_RUN_SIGNAL_ACTIVE, 101UL));
    CHECK(!oc_chat_activity_gate_pass(&gate, "agent:main:AMIGA-B", "r1", OC_CHAT_RUN_SIGNAL_ACTIVE,
        100UL + OC_CHAT_RUN_ACTIVITY_INTERVAL_S - 1UL));
    CHECK(oc_chat_activity_gate_pass(&gate, CHAT_B, "r1", OC_CHAT_RUN_SIGNAL_ACTIVE,
        100UL + OC_CHAT_RUN_ACTIVITY_INTERVAL_S));
    /* Another run, or another chat, is reported at once. */
    CHECK(oc_chat_activity_gate_pass(&gate, CHAT_B, "r2", OC_CHAT_RUN_SIGNAL_ACTIVE, 101UL));
    CHECK(oc_chat_activity_gate_pass(&gate, CHAT_C, "r1", OC_CHAT_RUN_SIGNAL_ACTIVE, 101UL));
    /* Ends always pass, also for runs the gate never saw. */
    CHECK(oc_chat_activity_gate_pass(&gate, CHAT_B, "r1", OC_CHAT_RUN_SIGNAL_END, 102UL));
    CHECK(oc_chat_activity_gate_pass(&gate, CHAT_B, "r1", OC_CHAT_RUN_SIGNAL_END, 102UL));
    CHECK(oc_chat_activity_gate_pass(&gate, CHAT_A, "zz", OC_CHAT_RUN_SIGNAL_END, 102UL));
    /* After the end, a restart of the id is new again. */
    CHECK(oc_chat_activity_gate_pass(&gate, CHAT_B, "r1", OC_CHAT_RUN_SIGNAL_ACTIVE, 103UL));
    /* A new connection reports everything again. */
    oc_chat_activity_gate_reset(&gate);
    CHECK(oc_chat_activity_gate_pass(&gate, CHAT_B, "r2", OC_CHAT_RUN_SIGNAL_ACTIVE, 104UL));
    CHECK(!oc_chat_activity_gate_pass(&gate, CHAT_B, "r2", OC_CHAT_RUN_SIGNAL_NONE, 200UL));
    /* A subagent run: its start once and its end pass (roster hints only),
     * its ongoing activity never, nothing without a run id. */
    CHECK(oc_chat_activity_gate_pass(&gate, "agent:main:subagent:q", "r", OC_CHAT_RUN_SIGNAL_ACTIVE,
        200UL));
    CHECK(!oc_chat_activity_gate_pass(&gate, "agent:main:subagent:q", "r", OC_CHAT_RUN_SIGNAL_ACTIVE,
        200UL + 10UL * OC_CHAT_RUN_ACTIVITY_INTERVAL_S));
    CHECK(oc_chat_activity_gate_pass(&gate, "agent:main:subagent:q", "r", OC_CHAT_RUN_SIGNAL_END,
        200UL));
    CHECK(oc_chat_activity_gate_pass(&gate, "agent:main:subagent:q", "r", OC_CHAT_RUN_SIGNAL_ACTIVE,
        201UL));
    CHECK(!oc_chat_activity_gate_pass(&gate, "agent:main:subagent:q", "", OC_CHAT_RUN_SIGNAL_END,
        200UL));
}

/*
 * The worker + window pair over a scripted frame sequence, mirroring
 * oc_chat_amiga.c observe_activity (decode, own-run exclusion, gate, report
 * number) and openclaw_app.c activity_event / merge_sessions.
 */
static void test_pipeline(void)
{
    static const char *frames[] = {
        /* Mac app starts a run in B while A is open. */
        "{\"type\":\"event\",\"event\":\"agent\",\"payload\":{\"runId\":\"mac-1\",\"stream\":\"lifecycle\","
            "\"data\":{\"phase\":\"start\"},\"sessionKey\":\"" CHAT_B "\"},\"seq\":1}",
        "{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"mac-1\",\"sessionKey\":\""
            CHAT_B "\",\"seq\":1,\"state\":\"delta\",\"deltaText\":\"a\"},\"seq\":2}",
        /* The Amiga's own run in A: routed by the run table, not here. */
        "{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"own-1\",\"sessionKey\":\""
            CHAT_A "\",\"seq\":1,\"state\":\"delta\",\"deltaText\":\"b\"},\"seq\":3}",
        "{\"type\":\"event\",\"event\":\"tick\",\"payload\":{\"ts\":5},\"seq\":4}",
        "{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"mac-1\",\"sessionKey\":\""
            CHAT_B "\",\"seq\":2,\"state\":\"final\",\"message\":{\"role\":\"assistant\",\"content\":"
            "[{\"type\":\"text\",\"text\":\"Fertig\"}]}},\"seq\":5}",
        /* Its lifecycle end arrives after the final: nothing resurrects. */
        "{\"type\":\"event\",\"event\":\"agent\",\"payload\":{\"runId\":\"mac-1\",\"stream\":\"lifecycle\","
            "\"data\":{\"phase\":\"end\"},\"sessionKey\":\"" CHAT_B "\"},\"seq\":6}",
        /* A late assistant frame of the ended run. */
        "{\"type\":\"event\",\"event\":\"agent\",\"payload\":{\"runId\":\"mac-1\",\"stream\":\"assistant\","
            "\"data\":{\"text\":\"x\"},\"sessionKey\":\"" CHAT_B "\"},\"seq\":7}"
    };
    static const int expect_b[] = { 1, 1, 1, 1, 0, 0, 0 };
    oc_chat_activity_gate gate;
    oc_chat_activity activity;
    oc_chat_run_signal signal;
    unsigned long reports;
    unsigned int i;
    oc_chat_activity_gate_reset(&gate);
    oc_chat_activity_init(&activity);
    reports = 0UL;
    for (i = 0U; i < sizeof(frames) / sizeof(frames[0]); i++) {
        if (oc_chat_decode_run_signal(frames[i], strlen(frames[i]), tokens, TOKENS, &signal) == OC_OK &&
            signal.kind != OC_CHAT_RUN_SIGNAL_NONE &&
            !(oc_chat_session_keys_match(signal.session_key, CHAT_A) &&
                strcmp(signal.run_id, "own-1") == 0) &&
            oc_chat_activity_gate_pass(&gate, signal.session_key, signal.run_id, signal.kind, 10UL)) {
            reports++;
            (void)oc_chat_activity_signal(&activity, signal.session_key, signal.run_id, signal.kind,
                reports, 10UL);
        }
        CHECK(oc_chat_activity_running(&activity, NULL, CHAT_B) == expect_b[i]);
        CHECK(!oc_chat_activity_running(&activity, NULL, CHAT_A));
    }
    /* start, final, lifecycle end, late assistant (new to the reset gate
     * entry, ignored by the window's end ring). */
    CHECK(reports == 4UL);
    CHECK(activity.ignored == 1UL);
}

/*
 * Replay mode (scripts/sidebar-activity-fixture-selftest.mjs): a recorded
 * fixture conversation, one line each, through the real decoders and the
 * tracker, with the worker's own-run exclusion and the window's outbox
 * rule modelled:
 *   #roster <sessions.list response>   roster snapshot (stamp = reports)
 *   #ack <run>                          own chat.send acknowledged
 *   #drop                               the connection was lost
 *   #gap                                print the running chats
 *   <event frame>                       a Gateway event
 * Prints "state key,key,..." (sorted as recorded) at each #gap and at the end.
 */
static char replay_line[65536];
static oc_json_token replay_tokens[4096];
static oc_chat_session_entry replay_rows[64];

static void replay_state(const oc_chat_activity *activity, const char *own_key, int own_active)
{
    unsigned int i;
    unsigned int j;
    const char *keys[OC_CHAT_ACTIVITY_RUNS + 1U];
    unsigned int count;
    count = 0U;
    if (own_active) keys[count++] = own_key;
    for (i = 0U; i < OC_CHAT_ACTIVITY_RUNS; i++) {
        int seen;
        if (!activity->runs[i].used) continue;
        seen = 0;
        for (j = 0U; j < count; j++)
            if (oc_chat_session_keys_match(keys[j], activity->runs[i].key)) seen = 1;
        if (!seen) keys[count++] = activity->runs[i].key;
    }
    /* Sorted, so the self-test compares sets. */
    for (i = 1U; i < count; i++)
        for (j = i; j > 0U && strcmp(keys[j - 1U], keys[j]) > 0; j--) {
            const char *swap;
            swap = keys[j];
            keys[j] = keys[j - 1U];
            keys[j - 1U] = swap;
        }
    printf("state ");
    for (i = 0U; i < count; i++) printf("%s%s", i ? "," : "", keys[i]);
    printf(" ignored=%lu\n", activity->ignored);
}

static int replay(const char *path)
{
    FILE *file;
    oc_chat_activity activity;
    oc_chat_activity_gate gate;
    oc_chat_run_signal signal;
    char own_key[OC_CHAT_SESSION_CAPACITY];
    char own_run[OC_CHAT_ID_CAPACITY];
    unsigned long reports;
    unsigned long now;
    int own_active;
    file = fopen(path, "rb");
    if (file == NULL) return 2;
    oc_chat_activity_init(&activity);
    oc_chat_activity_gate_reset(&gate);
    own_key[0] = '\0';
    own_run[0] = '\0';
    own_active = 0;
    reports = 0UL;
    now = 1000UL;
    while (fgets(replay_line, sizeof(replay_line), file) != NULL) {
        size_t length;
        length = strlen(replay_line);
        while (length != 0U && (replay_line[length - 1U] == '\n' || replay_line[length - 1U] == '\r'))
            replay_line[--length] = '\0';
        now++;
        if (strcmp(replay_line, "#gap") == 0) {
            replay_state(&activity, own_key, own_active);
        } else if (strcmp(replay_line, "#drop") == 0) {
            oc_chat_activity_gate_reset(&gate);
            (void)oc_chat_activity_link_lost(&activity);
            reports++;
        } else if (strncmp(replay_line, "#ack ", 5U) == 0) {
            char *space;
            space = strchr(replay_line + 5, ' ');
            if (space == NULL) continue;
            *space = '\0';
            snprintf(own_run, sizeof(own_run), "%s", replay_line + 5);
            snprintf(own_key, sizeof(own_key), "%s", space + 1);
            own_active = 1;
        } else if (strncmp(replay_line, "#roster ", 8U) == 0) {
            unsigned int count;
            const char *json;
            char id[16];
            const char *at;
            json = replay_line + 8;
            at = strstr(json, "\"id\":\"");
            if (at == NULL) continue;
            snprintf(id, sizeof(id), "%.*s", (int)strcspn(at + 6, "\""), at + 6);
            count = 0U;
            if (oc_chat_decode_sessions(json, strlen(json), id, replay_tokens, 4096U, replay_rows, 64U,
                    &count) == OC_OK)
                (void)oc_chat_activity_roster(&activity, replay_rows, count, reports, now);
        } else if (oc_chat_decode_run_signal(replay_line, length, replay_tokens, 4096U, &signal) == OC_OK &&
                signal.kind != OC_CHAT_RUN_SIGNAL_NONE) {
            if (own_run[0] != '\0' && strcmp(signal.run_id, own_run) == 0 &&
                oc_chat_session_keys_match(signal.session_key, own_key)) {
                /* Routed as the worker's own run; its chat end leaves the
                 * outbox (STAGE_RUN), its lifecycle end is a foreign end
                 * once the run table forgot it. */
                if (own_active && signal.kind == OC_CHAT_RUN_SIGNAL_END &&
                    strstr(replay_line, "\"event\":\"chat\"") != NULL) {
                    own_active = 0;
                    oc_chat_activity_own_end(&activity, own_key, own_run, reports);
                }
                if (own_active) continue;
            }
            if (!oc_chat_activity_gate_pass(&gate, signal.session_key, signal.run_id, signal.kind, now))
                continue;
            reports++;
            (void)oc_chat_activity_signal(&activity, signal.session_key, signal.run_id, signal.kind,
                reports, now);
        }
    }
    fclose(file);
    replay_state(&activity, own_key, own_active);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2) return replay(argv[1]);
    test_decoder();
    test_roster_flag();
    test_children();
    test_foreign_runs();
    test_stale_and_link();
    test_roster();
    test_background_owner();
    test_silence_and_checks();
    test_own_runs();
    test_bounds();
    test_gate();
    test_pipeline();
    if (failures != 0U) {
        printf("test_chat_activity: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_chat_activity: %u checks passed\n", checks);
    return 0;
}
