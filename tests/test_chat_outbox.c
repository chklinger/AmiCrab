#include <stdio.h>
#include <string.h>

#include "openclaw/oc_chat.h"
#include "openclaw/oc_chat_outbox.h"

static unsigned int failures;
static unsigned int checks;

#define CHECK(condition) check((condition) != 0, #condition, __LINE__)

/* C89 has no snprintf; the values here are short and bounded. */
static void format_name(char *output, const char *prefix, unsigned long value)
{
    char digits[24];
    unsigned int length;
    length = 0U;
    do {
        digits[length++] = (char)('0' + (int)(value % 10UL));
        value /= 10UL;
    } while (value != 0UL && length < sizeof(digits));
    strcpy(output, prefix);
    output += strlen(prefix);
    while (length != 0U) *output++ = digits[--length];
    *output = '\0';
}

static void check(int ok, const char *text, int line)
{
    checks++;
    if (ok) return;
    failures++;
    printf("FAIL line %d: %s\n", line, text);
}

#define CHAT_A "agent:main:amiga-a"
#define CHAT_B "agent:main:amiga-b"

/*
 * A model of the window + worker pair over scripted Gateway frames: the
 * window dispatches like openclaw_app.c (one SEND command at a time, from
 * oc_chat_outbox_next), and every chat frame is routed like the worker's
 * route_run_frame: decoded for any session, matched by session key + run id
 * in the run table, and applied to the outbox.
 */
typedef struct model {
    oc_chat_outbox box;
    oc_chat_run_table runs;
    unsigned long now;
    /* Slot whose SEND command runs (-1 = worker free). */
    int sending;
    unsigned long writes;
    char written[8][OC_CHAT_OUTBOX_TEXT_CAPACITY];
    unsigned long request;
    /* Last effect per routed frame, and what the visible chat displayed. */
    oc_chat_outbox_effect effect;
    char visible[OC_CHAT_OUTBOX_KEY_CAPACITY];
    unsigned long shown_finals;
    unsigned long hidden_finals;
} model;

static void model_init(model *m)
{
    memset(m, 0, sizeof(*m));
    oc_chat_outbox_init(&m->box);
    oc_chat_run_table_init(&m->runs);
    m->now = 1000UL;
    m->sending = -1;
    strcpy(m->visible, CHAT_A);
}

static int model_type(model *m, const char *key, const char *text)
{
    unsigned int slot;
    return oc_chat_outbox_enqueue(&m->box, key, text, m->now, &slot) == OC_CHAT_OUTBOX_OK;
}

/* The window posts the next SEND when the worker is free; the worker
 * writes it exactly once and remembers it in its run table. */
static int model_dispatch(model *m, const char *run_id)
{
    unsigned int slot;
    char request_id[12];
    if (m->sending >= 0 || !oc_chat_outbox_next(&m->box, &slot)) return 0;
    if (!oc_chat_outbox_begin_send(&m->box, slot, run_id, m->now)) return 0;
    format_name(request_id, "", ++m->request + 1UL);
    CHECK(oc_chat_run_table_add(&m->runs, m->box.entries[slot].session_key, run_id, request_id));
    if (m->writes < 8UL) strcpy(m->written[m->writes], m->box.entries[slot].text);
    m->writes++;
    m->sending = (int)slot;
    return 1;
}

static void model_ack(model *m, oc_chat_send_result result)
{
    int slot;
    unsigned int index;
    CHECK(m->sending >= 0);
    if (m->sending < 0) return;
    index = (unsigned int)m->sending;
    slot = oc_chat_run_table_find(&m->runs, m->box.entries[index].session_key,
        m->box.entries[index].run_id);
    if (result == OC_CHAT_SEND_RESULT_ACCEPTED) {
        oc_chat_run_table_answered(&m->runs, slot, "");
    } else if (result != OC_CHAT_SEND_RESULT_UNCERTAIN) {
        oc_chat_run_table_remove(&m->runs, slot);
    }
    m->effect = oc_chat_outbox_send_result(&m->box, index, result, "", m->now);
    m->sending = -1;
}

/* A Gateway frame reaches the worker. */
static void model_frame(model *m, const char *json)
{
    oc_chat_event event;
    oc_chat_progress_event progress;
    oc_chat_run_event_kind kind;
    int slot;
    m->effect = OC_CHAT_OUTBOX_IGNORED;
    if (oc_chat_decode_event_any(json, strlen(json), &event) == OC_OK) {
        slot = oc_chat_run_table_find(&m->runs, event.session_key, event.run_id);
        if (slot < 0) return;
        if (event.state == OC_CHAT_STATE_DELTA) kind = OC_CHAT_RUN_EVENT_ACTIVITY;
        else if (event.state == OC_CHAT_STATE_FINAL) kind = OC_CHAT_RUN_EVENT_FINAL;
        else if (event.state == OC_CHAT_STATE_ABORTED) kind = OC_CHAT_RUN_EVENT_ABORTED;
        else if (event.state == OC_CHAT_STATE_ERROR) kind = OC_CHAT_RUN_EVENT_ERROR;
        else return;
        if (kind != OC_CHAT_RUN_EVENT_ACTIVITY) oc_chat_run_table_remove(&m->runs, slot);
        m->effect = oc_chat_outbox_run_event(&m->box, event.session_key, event.run_id, kind, m->now, NULL);
        if (kind == OC_CHAT_RUN_EVENT_FINAL) {
            /* Only the open chat's reply is drawn. */
            if (oc_chat_session_keys_match(event.session_key, m->visible)) m->shown_finals++;
            else m->hidden_finals++;
        }
        return;
    }
    if (oc_chat_decode_progress_event_any(json, strlen(json), &progress) == OC_OK) {
        slot = oc_chat_run_table_find(&m->runs, progress.session_key, progress.run_id);
        if (slot < 0) return;
        m->effect = oc_chat_outbox_run_event(&m->box, progress.session_key, progress.run_id,
            OC_CHAT_RUN_EVENT_ACTIVITY, m->now, NULL);
    }
}

static const char *chat_frame(char *buffer, const char *run, const char *key, const char *state)
{
    strcpy(buffer, "{\"type\":\"event\",\"event\":\"chat\",\"payload\":{\"runId\":\"");
    strcat(buffer, run);
    strcat(buffer, "\",\"sessionKey\":\"");
    strcat(buffer, key);
    strcat(buffer, "\",\"seq\":2,\"state\":\"");
    strcat(buffer, state);
    strcat(buffer, strcmp(state, "delta") == 0 ? "\",\"deltaText\":\"x\"}}" : "\"}}");
    return buffer;
}

static unsigned int state_of(const model *m, const char *key, const char *run)
{
    unsigned int slot;
    if (!oc_chat_outbox_find_run(&m->box, key, run, &slot)) return OC_CHAT_OUTBOX_FREE;
    return (unsigned int)m->box.entries[slot].state;
}

static void test_decode_any(void)
{
    char frame[512];
    oc_chat_event event;
    oc_chat_progress_event progress;
    const char *agent;
    chat_frame(frame, "r-b", CHAT_B, "final");
    CHECK(oc_chat_decode_event(frame, strlen(frame), CHAT_A, &event) != OC_OK);
    CHECK(oc_chat_decode_event(frame, strlen(frame), CHAT_B, &event) == OC_OK);
    CHECK(oc_chat_decode_event_any(frame, strlen(frame), &event) == OC_OK);
    CHECK(strcmp(event.session_key, CHAT_B) == 0 && strcmp(event.run_id, "r-b") == 0);
    CHECK(event.state == OC_CHAT_STATE_FINAL);
    /* The keyed decoder still refuses a missing key. */
    CHECK(oc_chat_decode_event(frame, strlen(frame), "", &event) == OC_INVALID_ARGUMENT);
    agent = "{\"type\":\"event\",\"event\":\"agent\",\"payload\":{\"runId\":\"r-a\","
        "\"sessionKey\":\"agent:main:amiga-a\",\"stream\":\"item\",\"seq\":4,"
        "\"data\":{\"kind\":\"preamble\",\"itemId\":\"i1\",\"progressText\":\"Plan\"}}}";
    CHECK(oc_chat_decode_progress_event(agent, strlen(agent), CHAT_B, &progress) != OC_OK);
    CHECK(oc_chat_decode_progress_event_any(agent, strlen(agent), &progress) == OC_OK);
    CHECK(strcmp(progress.session_key, CHAT_A) == 0 && strcmp(progress.run_id, "r-a") == 0);
    /* Other frames are not chat events of any session. */
    CHECK(oc_chat_decode_event_any("{\"type\":\"event\",\"event\":\"tick\",\"payload\":{}}", 44U,
        &event) != OC_OK);
}

static void test_two_chats_interleaved(void)
{
    model m;
    char frame[512];
    model_init(&m);
    CHECK(model_type(&m, CHAT_A, "Frage A"));
    CHECK(model_dispatch(&m, "run-a"));
    CHECK(state_of(&m, CHAT_A, "run-a") == OC_CHAT_OUTBOX_SENDING);
    /* The SEND command ends at the ACK: the worker is free again. */
    model_ack(&m, OC_CHAT_SEND_RESULT_ACCEPTED);
    CHECK(m.effect == OC_CHAT_OUTBOX_ACTIVE);
    CHECK(state_of(&m, CHAT_A, "run-a") == OC_CHAT_OUTBOX_WAITING);
    /* The user opens chat B and sends there while A still waits. */
    strcpy(m.visible, CHAT_B);
    CHECK(model_type(&m, CHAT_B, "Frage B"));
    CHECK(model_dispatch(&m, "run-b"));
    /* A's delta arrives before B's ACK; B's delta before A's final. */
    m.now += 3UL;
    model_frame(&m, chat_frame(frame, "run-a", CHAT_A, "delta"));
    CHECK(m.effect == OC_CHAT_OUTBOX_ACTIVE);
    CHECK(m.box.entries[0].activity == m.now);
    model_ack(&m, OC_CHAT_SEND_RESULT_ACCEPTED);
    model_frame(&m, chat_frame(frame, "run-b", CHAT_B, "delta"));
    CHECK(m.effect == OC_CHAT_OUTBOX_ACTIVE);
    /* B finishes first although A was sent first. */
    model_frame(&m, chat_frame(frame, "run-b", CHAT_B, "final"));
    CHECK(m.effect == OC_CHAT_OUTBOX_ENDED);
    CHECK(state_of(&m, CHAT_B, "run-b") == OC_CHAT_OUTBOX_FREE);
    CHECK(state_of(&m, CHAT_A, "run-a") == OC_CHAT_OUTBOX_WAITING);
    CHECK(m.shown_finals == 1UL && m.hidden_finals == 0UL);
    /* A's final lands while B is open: not shown there. */
    model_frame(&m, chat_frame(frame, "run-a", CHAT_A, "final"));
    CHECK(m.effect == OC_CHAT_OUTBOX_ENDED);
    CHECK(m.hidden_finals == 1UL);
    CHECK(oc_chat_outbox_used(&m.box) == 0U);
    CHECK(oc_chat_run_table_count(&m.runs) == 0U);
    /* The same run id in another chat is a different run. */
    CHECK(model_type(&m, CHAT_A, "Noch eine"));
    CHECK(model_dispatch(&m, "run-x"));
    model_ack(&m, OC_CHAT_SEND_RESULT_ACCEPTED);
    model_frame(&m, chat_frame(frame, "run-x", CHAT_B, "final"));
    CHECK(m.effect == OC_CHAT_OUTBOX_IGNORED);
    CHECK(state_of(&m, CHAT_A, "run-x") == OC_CHAT_OUTBOX_WAITING);
    CHECK(m.writes == 3UL);
}

static void test_final_before_ack(void)
{
    model m;
    char frame[512];
    model_init(&m);
    CHECK(model_type(&m, CHAT_A, "Schnell"));
    CHECK(model_dispatch(&m, "run-fast"));
    model_frame(&m, chat_frame(frame, "run-fast", CHAT_A, "delta"));
    CHECK(m.effect == OC_CHAT_OUTBOX_ACTIVE);
    model_frame(&m, chat_frame(frame, "run-fast", CHAT_A, "final"));
    CHECK(m.effect == OC_CHAT_OUTBOX_DEFERRED);
    CHECK(state_of(&m, CHAT_A, "run-fast") == OC_CHAT_OUTBOX_SENDING);
    model_ack(&m, OC_CHAT_SEND_RESULT_ACCEPTED);
    CHECK(m.effect == OC_CHAT_OUTBOX_ENDED);
    CHECK(oc_chat_outbox_used(&m.box) == 0U);
    /* The end before an ACK timeout also proves delivery. */
    CHECK(model_type(&m, CHAT_A, "Zweite"));
    CHECK(model_dispatch(&m, "run-late-ack"));
    model_frame(&m, chat_frame(frame, "run-late-ack", CHAT_A, "final"));
    CHECK(m.effect == OC_CHAT_OUTBOX_DEFERRED);
    model_ack(&m, OC_CHAT_SEND_RESULT_UNCERTAIN);
    CHECK(m.effect == OC_CHAT_OUTBOX_ENDED);
    CHECK(oc_chat_outbox_used(&m.box) == 0U);
}

static void test_same_chat_fifo(void)
{
    model m;
    char frame[512];
    unsigned int list[OC_CHAT_OUTBOX_CAPACITY];
    unsigned int count;
    model_init(&m);
    CHECK(model_type(&m, CHAT_A, "eins"));
    CHECK(model_dispatch(&m, "run-1"));
    /* Typed while "eins" is still being written: it waits for that write
     * only (one write at a time, in order). */
    CHECK(model_type(&m, CHAT_A, "zwei"));
    CHECK(!model_dispatch(&m, "run-2"));
    model_ack(&m, OC_CHAT_SEND_RESULT_ACCEPTED);
    CHECK(model_type(&m, CHAT_A, "drei"));
    count = oc_chat_outbox_list(&m.box, CHAT_A, list, OC_CHAT_OUTBOX_CAPACITY);
    CHECK(count == 3U);
    CHECK(strcmp(m.box.entries[list[0]].text, "eins") == 0);
    CHECK(m.box.entries[list[0]].state == OC_CHAT_OUTBOX_WAITING);
    CHECK(strcmp(m.box.entries[list[1]].text, "zwei") == 0);
    CHECK(strcmp(m.box.entries[list[2]].text, "drei") == 0);
    CHECK(m.box.entries[list[2]].state == OC_CHAT_OUTBOX_QUEUED);
    /* #122: "eins"'s reply still runs, yet "zwei" goes out now, exactly
     * once and before "drei". */
    CHECK(model_dispatch(&m, "run-2"));
    CHECK(strcmp(m.written[1], "zwei") == 0);
    CHECK(!model_dispatch(&m, "run-3"));
    model_ack(&m, OC_CHAT_SEND_RESULT_ACCEPTED);
    CHECK(model_dispatch(&m, "run-3"));
    CHECK(strcmp(m.written[2], "drei") == 0);
    model_ack(&m, OC_CHAT_SEND_RESULT_ACCEPTED);
    CHECK(oc_chat_outbox_queued(&m.box, CHAT_A) == 0U);
    CHECK(state_of(&m, CHAT_A, "run-1") == OC_CHAT_OUTBOX_WAITING);
    CHECK(state_of(&m, CHAT_A, "run-2") == OC_CHAT_OUTBOX_WAITING);
    CHECK(state_of(&m, CHAT_A, "run-3") == OC_CHAT_OUTBOX_WAITING);
    /* Another chat is never held up by A. */
    CHECK(model_type(&m, CHAT_B, "B eins"));
    CHECK(model_dispatch(&m, "run-b1"));
    CHECK(strcmp(m.written[3], "B eins") == 0);
    model_ack(&m, OC_CHAT_SEND_RESULT_ACCEPTED);
    /* Each run ends on its own; nothing is written again. */
    model_frame(&m, chat_frame(frame, "run-1", CHAT_A, "final"));
    CHECK(m.effect == OC_CHAT_OUTBOX_ENDED);
    model_frame(&m, chat_frame(frame, "run-3", CHAT_A, "error"));
    CHECK(m.effect == OC_CHAT_OUTBOX_ENDED);
    CHECK(state_of(&m, CHAT_A, "run-2") == OC_CHAT_OUTBOX_WAITING);
    model_frame(&m, chat_frame(frame, "run-2", CHAT_A, "final"));
    CHECK(m.effect == OC_CHAT_OUTBOX_ENDED);
    CHECK(!model_dispatch(&m, "run-again"));
    /* A rejected message leaves; the queue goes on. */
    CHECK(model_type(&m, CHAT_A, "vier"));
    CHECK(model_type(&m, CHAT_A, "fuenf"));
    CHECK(model_dispatch(&m, "run-4"));
    model_ack(&m, OC_CHAT_SEND_RESULT_REJECTED);
    CHECK(m.effect == OC_CHAT_OUTBOX_ENDED);
    CHECK(model_dispatch(&m, "run-5"));
    CHECK(strcmp(m.written[5], "fuenf") == 0);
    CHECK(m.writes == 6UL);
}

static void test_missing_final_with_unrelated_activity(void)
{
    model m;
    char frame[512];
    unsigned int slot;
    model_init(&m);
    CHECK(model_type(&m, CHAT_A, "lange Frage"));
    CHECK(model_dispatch(&m, "run-slow"));
    model_ack(&m, OC_CHAT_SEND_RESULT_ACCEPTED);
    CHECK(model_type(&m, CHAT_B, "B"));
    CHECK(model_dispatch(&m, "run-b"));
    model_ack(&m, OC_CHAT_SEND_RESULT_ACCEPTED);
    /* B and foreign runs stay busy; none of it is activity of run-slow. */
    for (m.now = 1010UL; m.now < 1000UL + OC_CHAT_OUTBOX_REPLY_TIMEOUT_S; m.now += 50UL) {
        model_frame(&m, chat_frame(frame, "run-b", CHAT_B, "delta"));
        model_frame(&m, chat_frame(frame, "foreign", CHAT_A, "delta"));
        CHECK(m.effect == OC_CHAT_OUTBOX_IGNORED);
        CHECK(oc_chat_outbox_tick(&m.box, m.now) == 0U);
    }
    m.now = 1000UL + OC_CHAT_OUTBOX_REPLY_TIMEOUT_S;
    CHECK(oc_chat_outbox_tick(&m.box, m.now) == 1U);
    CHECK(state_of(&m, CHAT_A, "run-slow") == OC_CHAT_OUTBOX_UNCERTAIN);
    CHECK(oc_chat_outbox_find_run(&m.box, CHAT_A, "run-slow", &slot));
    CHECK(m.box.entries[slot].reason == OC_CHAT_OUTBOX_REASON_NO_REPLY);
    /* B kept its own activity and is not affected. */
    CHECK(state_of(&m, CHAT_B, "run-b") == OC_CHAT_OUTBOX_WAITING);
    /* Missing completion is not a failure: never resent. Since #122 it
     * does not hold the chat's next message back either. */
    CHECK(!model_dispatch(&m, "run-again"));
    CHECK(model_type(&m, CHAT_A, "danach"));
    CHECK(model_dispatch(&m, "run-next"));
    CHECK(strcmp(m.written[2], "danach") == 0);
    model_ack(&m, OC_CHAT_SEND_RESULT_ACCEPTED);
    CHECK(m.writes == 3UL);
    /* Later ticks keep it as it is (B, silent now, times out on its own;
     * "danach" just started). */
    CHECK(oc_chat_outbox_tick(&m.box, m.now + 1000UL) == 2U);
    CHECK(state_of(&m, CHAT_A, "run-slow") == OC_CHAT_OUTBOX_UNCERTAIN);
    CHECK(state_of(&m, CHAT_B, "run-b") == OC_CHAT_OUTBOX_UNCERTAIN);
    /* The late final resolves it; nothing was written twice. */
    model_frame(&m, chat_frame(frame, "run-slow", CHAT_A, "final"));
    CHECK(m.effect == OC_CHAT_OUTBOX_ENDED);
    CHECK(!model_dispatch(&m, "run-again"));
    CHECK(m.writes == 3UL);
}

static void test_scoped_cancel(void)
{
    model m;
    unsigned int slot_a;
    unsigned int slot_b;
    char run[OC_CHAT_OUTBOX_RUN_CAPACITY];
    char frame[512];
    model_init(&m);
    CHECK(model_type(&m, CHAT_A, "A"));
    CHECK(model_dispatch(&m, "run-a"));
    model_ack(&m, OC_CHAT_SEND_RESULT_ACCEPTED);
    CHECK(model_type(&m, CHAT_B, "B"));
    CHECK(model_dispatch(&m, "run-b"));
    model_ack(&m, OC_CHAT_SEND_RESULT_ACCEPTED);
    /* Abbrechen in the open chat B finds B's run only. */
    CHECK(oc_chat_outbox_active(&m.box, CHAT_B, &slot_b));
    CHECK(strcmp(m.box.entries[slot_b].run_id, "run-b") == 0);
    CHECK(oc_chat_outbox_active(&m.box, CHAT_A, &slot_a));
    CHECK(slot_a != slot_b);
    oc_chat_outbox_abort_requested(&m.box, slot_b);
    CHECK(m.box.entries[slot_b].abort_requested);
    CHECK(!m.box.entries[slot_a].abort_requested);
    /* A running run cannot be released without its end. */
    CHECK(!oc_chat_outbox_release(&m.box, CHAT_B, run, sizeof(run)));
    model_frame(&m, chat_frame(frame, "run-b", CHAT_B, "aborted"));
    CHECK(m.effect == OC_CHAT_OUTBOX_ENDED);
    CHECK(state_of(&m, CHAT_A, "run-a") == OC_CHAT_OUTBOX_WAITING);
    /* A chat with nothing in flight has nothing to cancel. */
    CHECK(!oc_chat_outbox_active(&m.box, CHAT_B, &slot_b));
    /* Releasing an uncertain run touches only that chat. */
    CHECK(oc_chat_outbox_link_lost(&m.box, m.now) == 1U);
    CHECK(model_type(&m, CHAT_B, "B2"));
    CHECK(oc_chat_outbox_release(&m.box, CHAT_A, run, sizeof(run)));
    CHECK(strcmp(run, "run-a") == 0);
    CHECK(oc_chat_outbox_queued(&m.box, CHAT_B) == 1U);
    CHECK(!oc_chat_outbox_release(&m.box, CHAT_B, run, sizeof(run)));
    CHECK(run[0] == '\0');
}

static void test_queue_bounds(void)
{
    oc_chat_outbox box;
    unsigned int slot;
    unsigned int i;
    char key[64];
    char text[OC_CHAT_OUTBOX_TEXT_CAPACITY + 8U];
    oc_chat_outbox_init(&box);
    for (i = 0U; i < OC_CHAT_OUTBOX_PER_SESSION; i++)
        CHECK(oc_chat_outbox_enqueue(&box, CHAT_A, "x", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    CHECK(oc_chat_outbox_enqueue(&box, CHAT_A, "x", 1UL, &slot) == OC_CHAT_OUTBOX_SESSION_FULL);
    /* "main" is the same chat as agent:main:main. */
    CHECK(oc_chat_outbox_enqueue(&box, "main", "x", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    CHECK(oc_chat_outbox_queued(&box, "agent:main:main") == 1U);
    for (i = 0U; oc_chat_outbox_used(&box) < OC_CHAT_OUTBOX_CAPACITY; i++) {
        format_name(key, "agent:main:other-", (unsigned long)i);
        CHECK(oc_chat_outbox_enqueue(&box, key, "y", 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    }
    CHECK(oc_chat_outbox_enqueue(&box, "agent:main:fresh", "z", 1UL, &slot) == OC_CHAT_OUTBOX_FULL);
    memset(text, 'a', sizeof(text) - 1U);
    text[sizeof(text) - 1U] = '\0';
    oc_chat_outbox_init(&box);
    CHECK(oc_chat_outbox_enqueue(&box, CHAT_A, text, 1UL, &slot) == OC_CHAT_OUTBOX_TOO_LONG);
    text[OC_CHAT_OUTBOX_TEXT_CAPACITY - 1U] = '\0';
    CHECK(oc_chat_outbox_enqueue(&box, CHAT_A, text, 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    CHECK(oc_chat_outbox_enqueue(&box, CHAT_A, "", 1UL, &slot) == OC_CHAT_OUTBOX_INVALID);
    CHECK(oc_chat_outbox_enqueue(&box, "", "x", 1UL, &slot) == OC_CHAT_OUTBOX_INVALID);
    CHECK(oc_chat_outbox_enqueue(NULL, CHAT_A, "x", 1UL, &slot) == OC_CHAT_OUTBOX_INVALID);
}

static void test_stale_and_late(void)
{
    model m;
    char frame[512];
    unsigned int slot;
    model_init(&m);
    /* A completion of a finished run is ignored, not applied twice. */
    CHECK(model_type(&m, CHAT_A, "eins"));
    CHECK(model_dispatch(&m, "run-1"));
    model_ack(&m, OC_CHAT_SEND_RESULT_ACCEPTED);
    model_frame(&m, chat_frame(frame, "run-1", CHAT_A, "final"));
    CHECK(m.effect == OC_CHAT_OUTBOX_ENDED);
    CHECK(model_type(&m, CHAT_A, "zwei"));
    CHECK(model_dispatch(&m, "run-2"));
    model_ack(&m, OC_CHAT_SEND_RESULT_ACCEPTED);
    model_frame(&m, chat_frame(frame, "run-1", CHAT_A, "final"));
    CHECK(m.effect == OC_CHAT_OUTBOX_IGNORED);
    CHECK(oc_chat_outbox_run_event(&m.box, CHAT_A, "run-1", OC_CHAT_RUN_EVENT_FINAL, m.now, NULL) ==
        OC_CHAT_OUTBOX_IGNORED);
    CHECK(state_of(&m, CHAT_A, "run-2") == OC_CHAT_OUTBOX_WAITING);
    model_frame(&m, chat_frame(frame, "run-2", CHAT_A, "final"));
    /* ACK timeout: uncertain, then the late ACK makes it a normal run. */
    CHECK(model_type(&m, CHAT_A, "drei"));
    CHECK(model_dispatch(&m, "run-3"));
    model_ack(&m, OC_CHAT_SEND_RESULT_UNCERTAIN);
    CHECK(oc_chat_outbox_find_run(&m.box, CHAT_A, "run-3", &slot));
    CHECK(m.box.entries[slot].reason == OC_CHAT_OUTBOX_REASON_NO_ACK);
    CHECK(oc_chat_run_table_find_request(&m.runs, "4") >= 0);
    CHECK(oc_chat_outbox_run_event(&m.box, CHAT_A, "run-3", OC_CHAT_RUN_EVENT_ACCEPTED, m.now, NULL) ==
        OC_CHAT_OUTBOX_ACTIVE);
    CHECK(state_of(&m, CHAT_A, "run-3") == OC_CHAT_OUTBOX_WAITING);
    /* A late refusal ends it. */
    CHECK(oc_chat_outbox_link_lost(&m.box, m.now) == 1U);
    CHECK(oc_chat_outbox_run_event(&m.box, CHAT_A, "run-3", OC_CHAT_RUN_EVENT_REJECTED, m.now, NULL) ==
        OC_CHAT_OUTBOX_ENDED);
    CHECK(oc_chat_outbox_used(&m.box) == 0U);
    /* A SEND result for a slot that is not sending changes nothing. */
    CHECK(oc_chat_outbox_send_result(&m.box, 0U, OC_CHAT_SEND_RESULT_ACCEPTED, "", m.now) ==
        OC_CHAT_OUTBOX_IGNORED);
    CHECK(oc_chat_outbox_used(&m.box) == 0U);
    /* A clock step backwards never fires the reply timeout. */
    CHECK(model_type(&m, CHAT_A, "vier"));
    CHECK(model_dispatch(&m, "run-4"));
    model_ack(&m, OC_CHAT_SEND_RESULT_ACCEPTED);
    CHECK(oc_chat_outbox_tick(&m.box, 5UL) == 0U);
    CHECK(oc_chat_outbox_tick(&m.box, 5UL + OC_CHAT_OUTBOX_REPLY_TIMEOUT_S - 1UL) == 0U);
    CHECK(oc_chat_outbox_tick(&m.box, 5UL + OC_CHAT_OUTBOX_REPLY_TIMEOUT_S) == 1U);
}

static void test_no_replay_after_loss(void)
{
    model m;
    unsigned int slot;
    unsigned int i;
    char run[OC_CHAT_OUTBOX_RUN_CAPACITY];
    model_init(&m);
    /* Written, then the connection broke before the ACK. */
    CHECK(model_type(&m, CHAT_A, "vielleicht"));
    CHECK(model_dispatch(&m, "run-lost"));
    model_ack(&m, OC_CHAT_SEND_RESULT_UNCERTAIN);
    for (i = 0U; i < 5U; i++) {
        m.now += OC_CHAT_OUTBOX_REPLY_TIMEOUT_S;
        (void)oc_chat_outbox_tick(&m.box, m.now);
        (void)oc_chat_outbox_link_lost(&m.box, m.now);
        CHECK(!model_dispatch(&m, "never"));
    }
    CHECK(m.writes == 1UL);
    CHECK(state_of(&m, CHAT_A, "run-lost") == OC_CHAT_OUTBOX_UNCERTAIN);
    /* #122: the next message of the chat goes out anyway; the unclear one
     * is still never written again. */
    CHECK(model_type(&m, CHAT_A, "wartet nicht"));
    CHECK(model_dispatch(&m, "run-next"));
    CHECK(strcmp(m.written[1], "wartet nicht") == 0);
    CHECK(m.writes == 2UL);
    /* Only the user's explicit decision releases it, the oldest first. */
    CHECK(oc_chat_outbox_release(&m.box, CHAT_A, run, sizeof(run)));
    CHECK(strcmp(run, "run-lost") == 0);
    CHECK(!oc_chat_outbox_release(&m.box, CHAT_A, run, sizeof(run)));
    /* An acknowledged run whose link dropped is uncertain, not resent. */
    model_ack(&m, OC_CHAT_SEND_RESULT_ACCEPTED);
    CHECK(oc_chat_outbox_link_lost(&m.box, m.now) == 1U);
    CHECK(oc_chat_outbox_find_run(&m.box, CHAT_A, "run-next", &slot));
    CHECK(m.box.entries[slot].state == OC_CHAT_OUTBOX_UNCERTAIN);
    CHECK(m.box.entries[slot].reason == OC_CHAT_OUTBOX_REASON_LINK);
    CHECK(oc_chat_outbox_release(&m.box, CHAT_A, run, sizeof(run)));
    CHECK(strcmp(run, "run-next") == 0);
    CHECK(m.writes == 2UL);
    /* Never written: retried, and held after repeated failures. */
    CHECK(model_type(&m, CHAT_B, "offline"));
    for (i = 0U; i < OC_CHAT_OUTBOX_UNSENT_ATTEMPTS; i++) {
        CHECK(model_dispatch(&m, "run-u"));
        model_ack(&m, OC_CHAT_SEND_RESULT_UNSENT);
    }
    CHECK(oc_chat_outbox_active(&m.box, CHAT_B, &slot));
    CHECK(m.box.entries[slot].state == OC_CHAT_OUTBOX_HELD);
    CHECK(m.box.entries[slot].run_id[0] == '\0');
    CHECK(!model_dispatch(&m, "run-u"));
    /* A held (unwritten) message keeps the chat's order: a later one waits. */
    CHECK(model_type(&m, CHAT_B, "danach"));
    CHECK(!model_dispatch(&m, "run-d"));
    /* A held message is not "uncertain": release does not apply. */
    CHECK(!oc_chat_outbox_release(&m.box, CHAT_B, run, sizeof(run)));
    CHECK(oc_chat_outbox_retry_held(&m.box, CHAT_A) == 0U);
    CHECK(oc_chat_outbox_retry_held(&m.box, NULL) == 1U);
    CHECK(model_dispatch(&m, "run-u2"));
    CHECK(strcmp(m.written[m.writes - 1UL], "offline") == 0);
    /* Cancelled before the ACK (chat.abort sent): it leaves. */
    model_ack(&m, OC_CHAT_SEND_RESULT_CANCELLED);
    CHECK(m.effect == OC_CHAT_OUTBOX_ENDED);
    CHECK(model_dispatch(&m, "run-d"));
    model_ack(&m, OC_CHAT_SEND_RESULT_REJECTED);
    CHECK(oc_chat_outbox_used(&m.box) == 0U);
    /* Discarding is only for never-written messages. */
    CHECK(model_type(&m, CHAT_B, "weg"));
    CHECK(model_type(&m, CHAT_B, "bleibt"));
    CHECK(model_dispatch(&m, "run-w"));
    CHECK(oc_chat_outbox_active(&m.box, CHAT_B, &slot));
    CHECK(!oc_chat_outbox_discard(&m.box, slot));
    model_ack(&m, OC_CHAT_SEND_RESULT_UNSENT);
    CHECK(oc_chat_outbox_discard(&m.box, slot));
    CHECK(oc_chat_outbox_queued(&m.box, CHAT_B) == 1U);
    /* (The model records the first eight writes only.) */
    CHECK(oc_chat_outbox_next(&m.box, &slot) && strcmp(m.box.entries[slot].text, "bleibt") == 0);
    CHECK(model_dispatch(&m, "run-b"));
}

/*
 * #122: messages restored after a restart are held; an automatic retry
 * never sends them, their chat's Senden does. One that may already have
 * arrived is never sent again and holds nothing back.
 */
static void test_restored_messages(void)
{
    model m;
    unsigned int slot;
    unsigned int other;
    model_init(&m);
    CHECK(oc_chat_outbox_restore(&m.box, CHAT_A, "vielleicht da", 0UL, 1, m.now, &slot) ==
        OC_CHAT_OUTBOX_OK);
    CHECK(m.box.entries[slot].state == OC_CHAT_OUTBOX_HELD && m.box.entries[slot].maybe_written);
    CHECK(oc_chat_outbox_restore(&m.box, CHAT_A, "nie gesendet", 0UL, 0, m.now, &other) ==
        OC_CHAT_OUTBOX_OK);
    CHECK(m.box.entries[other].restored && !m.box.entries[other].maybe_written);
    CHECK(!model_dispatch(&m, "x"));
    CHECK(oc_chat_outbox_retry_held(&m.box, NULL) == 0U);
    CHECK(!model_dispatch(&m, "x"));
    /* A new message waits behind the unwritten restored one (order). */
    CHECK(model_type(&m, CHAT_A, "neu"));
    CHECK(!model_dispatch(&m, "x"));
    CHECK(oc_chat_outbox_retry_held(&m.box, CHAT_A) == 1U);
    CHECK(!m.box.entries[other].restored);
    CHECK(model_dispatch(&m, "run-1"));
    CHECK(strcmp(m.written[0], "nie gesendet") == 0);
    model_ack(&m, OC_CHAT_SEND_RESULT_ACCEPTED);
    CHECK(model_dispatch(&m, "run-2"));
    CHECK(strcmp(m.written[1], "neu") == 0);
    model_ack(&m, OC_CHAT_SEND_RESULT_ACCEPTED);
    /* The maybe written one stayed where it was, never written. */
    CHECK(m.box.entries[slot].state == OC_CHAT_OUTBOX_HELD);
    CHECK(oc_chat_outbox_retry_held(&m.box, CHAT_A) == 0U);
    CHECK(m.writes == 2UL);
    CHECK(oc_chat_outbox_oldest(&m.box, CHAT_A, OC_CHAT_OUTBOX_HELD, &other) && other == slot);
    CHECK(oc_chat_outbox_discard(&m.box, slot));
    /* Parkable only while nothing is on the Gateway's side. */
    CHECK(!oc_chat_outbox_parkable(&m.box));
    CHECK(oc_chat_outbox_restore(&m.box, CHAT_B, "", 0UL, 0, m.now, &slot) == OC_CHAT_OUTBOX_INVALID);
}

static void test_run_table(void)
{
    oc_chat_run_table table;
    int slot;
    unsigned int i;
    char run[16];
    oc_chat_run_table_init(&table);
    CHECK(oc_chat_run_table_add(&table, "main", "r1", "7"));
    slot = oc_chat_run_table_find(&table, "agent:main:main", "r1");
    CHECK(slot >= 0);
    CHECK(oc_chat_run_table_find(&table, CHAT_A, "r1") < 0);
    CHECK(oc_chat_run_table_find_request(&table, "7") == slot);
    oc_chat_run_table_answered(&table, slot, "gw-r1");
    CHECK(oc_chat_run_table_find_request(&table, "7") < 0);
    CHECK(oc_chat_run_table_find(&table, "main", "gw-r1") == slot);
    CHECK(table.entries[slot].acked);
    /* Activity reports are throttled per run. */
    CHECK(oc_chat_run_table_activity_due(&table, slot, 100UL));
    CHECK(!oc_chat_run_table_activity_due(&table, slot, 101UL));
    CHECK(oc_chat_run_table_activity_due(&table, slot, 100UL + OC_CHAT_RUN_ACTIVITY_INTERVAL_S));
    for (i = 1U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        format_name(run, "r", (unsigned long)i + 1UL);
        CHECK(oc_chat_run_table_add(&table, CHAT_A, run, "9"));
    }
    CHECK(!oc_chat_run_table_add(&table, CHAT_A, "full", "10"));
    CHECK(oc_chat_run_table_count(&table) == OC_CHAT_OUTBOX_CAPACITY);
    oc_chat_run_table_remove(&table, slot);
    CHECK(oc_chat_run_table_find(&table, "main", "gw-r1") < 0);
    CHECK(oc_chat_run_table_add(&table, CHAT_B, "again", "11"));
    CHECK(!oc_chat_run_table_add(&table, CHAT_B, "", "12"));
    CHECK(!oc_chat_run_table_add(&table, CHAT_B, "x", "1234567890123"));
}

int main(void)
{
    test_decode_any();
    test_two_chats_interleaved();
    test_final_before_ack();
    test_same_chat_fifo();
    test_missing_final_with_unrelated_activity();
    test_scoped_cancel();
    test_queue_bounds();
    test_stale_and_late();
    test_no_replay_after_loss();
    test_restored_messages();
    test_run_table();
    if (failures != 0U) {
        printf("test_chat_outbox: %u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("test_chat_outbox: %u checks passed\n", checks);
    return 0;
}
