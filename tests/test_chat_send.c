#include <stdio.h>
#include <string.h>

#include "openclaw/oc_chat_send.h"
#include "openclaw/oc_text.h"

/*
 * Characterization of Senden, Abbrechen and the send queue as start_turn,
 * pump_outbox, pump_aborts, abort_pressed, send_done, abort_done,
 * note_link_drops, send_status_text and make_client_run_id in
 * src/openclaw_app.c decided them inline up to 0.9.18. Pinned on purpose:
 * a released run without a run id is not remembered; Abbrechen on a
 * SENDING message only acts when that message is the running SEND. Since
 * #71 a released run is never lost: first in line again when its ABORT
 * cannot start, posted oldest first, a release without room for its
 * forget is refused, and no SEND starts while forgets are pending.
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

static unsigned int enqueue(oc_chat_send *send, const char *key, const char *text)
{
    unsigned int slot;
    slot = OC_CHAT_OUTBOX_CAPACITY;
    CHECK(oc_chat_outbox_enqueue(&send->outbox, key, text, 1UL, &slot) == OC_CHAT_OUTBOX_OK);
    return slot;
}

/* A message whose SEND was acknowledged with run (WAITING). */
static unsigned int waiting(oc_chat_send *send, const char *key, const char *run)
{
    unsigned int slot;
    unsigned int sent;
    char id[OC_CHAT_ID_CAPACITY];
    slot = enqueue(send, key, "hi");
    CHECK(oc_chat_send_next(send, 2UL, &sent) == 1 && sent == slot);
    oc_chat_send_run_id(send, 1UL, 2UL, id);
    CHECK(oc_chat_send_begin(send, slot, id, 2UL) == 1);
    CHECK(oc_chat_send_take(send, &sent) == 1 && sent == slot);
    CHECK(oc_chat_send_finished(send, slot, OC_CHAT_SEND_RESULT_ACCEPTED, run, 3UL) ==
        OC_CHAT_OUTBOX_WAITING);
    return slot;
}

static void test_init(void)
{
    oc_chat_send send;
    memset(&send, 0x5A, sizeof(send));
    oc_chat_send_init(&send);
    CHECK(send.send_slot == -1);
    CHECK(send.abort_slot == -1);
    CHECK(send.run_counter == 0UL);
    CHECK(send.unsent_until == 0UL);
    CHECK(send.seen_link_drops == 0UL);
    CHECK(send.forget_count == 0U);
    CHECK(oc_chat_outbox_used(&send.outbox) == 0U);
    CHECK(oc_chat_send_pending(&send) == 0);
    (void)enqueue(&send, "agent:main:a", "x");
    CHECK(oc_chat_send_pending(&send) == 1);
    oc_chat_send_init(&send);
    send.forget_count = 1U;
    CHECK(oc_chat_send_pending(&send) == 1);
}

static void test_compose_check(void)
{
    /* The order of the earlier inline checks. */
    CHECK(oc_chat_send_compose_check(0, 0, 0, 0) == OC_CHAT_COMPOSE_OK);
    CHECK(oc_chat_send_compose_check(1, 1, 1, 1) == OC_CHAT_COMPOSE_SILENT);
    CHECK(oc_chat_send_compose_check(0, 1, 1, 1) == OC_CHAT_COMPOSE_KEPT_CHECK);
    CHECK(oc_chat_send_compose_check(0, 0, 1, 1) == OC_CHAT_COMPOSE_KEPT_SWITCH);
    CHECK(oc_chat_send_compose_check(0, 0, 0, 1) == OC_CHAT_COMPOSE_NO_GATEWAY);
}

static void test_queue_refusal(void)
{
    CHECK(oc_chat_send_queue_refusal(OC_CHAT_OUTBOX_OK) == 0UL);
    CHECK(oc_chat_send_queue_refusal(OC_CHAT_OUTBOX_SESSION_FULL) == MSG_QUEUE_FULL_CHAT);
    CHECK(oc_chat_send_queue_refusal(OC_CHAT_OUTBOX_FULL) == MSG_QUEUE_FULL_ALL);
    CHECK(oc_chat_send_queue_refusal(OC_CHAT_OUTBOX_TOO_LONG) == MSG_MESSAGE_TOO_LONG);
    CHECK(oc_chat_send_queue_refusal(OC_CHAT_OUTBOX_INVALID) == MSG_QUEUE_FAILED);
}

static void test_run_id(void)
{
    oc_chat_send send;
    char id[OC_CHAT_ID_CAPACITY];
    oc_chat_send_init(&send);
    oc_chat_send_run_id(&send, 0x1a2bUL, 0UL, id);
    CHECK(strcmp(id, "amiga-1a2b-0-1") == 0);
    oc_chat_send_run_id(&send, 0x1a2bUL, 0xdeadbeefUL, id);
    CHECK(strcmp(id, "amiga-1a2b-deadbeef-2") == 0);
    CHECK(send.run_counter == 2UL);
    send.run_counter = 4294967294UL;
    oc_chat_send_run_id(&send, 4294967295UL, 4294967295UL, id);
    CHECK(strcmp(id, "amiga-ffffffff-ffffffff-4294967295") == 0);
    CHECK(strlen(id) < OC_CHAT_OUTBOX_RUN_CAPACITY);
}

static void test_send_cycle(void)
{
    oc_chat_send send;
    unsigned int slot;
    unsigned int other;
    unsigned int taken;
    char id[OC_CHAT_ID_CAPACITY];
    oc_chat_send_init(&send);
    CHECK(oc_chat_send_next(&send, 5UL, &slot) == 0);
    CHECK(oc_chat_send_take(&send, &taken) == 0);
    slot = enqueue(&send, "agent:main:a", "one");
    other = enqueue(&send, "agent:main:b", "two");
    CHECK(oc_chat_send_next(&send, 5UL, &taken) == 1 && taken == slot);
    oc_chat_send_run_id(&send, 1UL, 1UL, id);
    CHECK(oc_chat_send_begin(&send, slot, id, 5UL) == 1);
    CHECK(send.send_slot == (int)slot);
    CHECK(send.outbox.entries[slot].state == OC_CHAT_OUTBOX_SENDING);
    /* A slot that is not queued cannot begin. */
    CHECK(oc_chat_send_begin(&send, slot, id, 5UL) == 0);
    CHECK(send.send_slot == (int)slot);

    /* The worker could not even start: not written, a pause follows. */
    oc_chat_send_not_started(&send, slot, 5UL);
    CHECK(send.send_slot == -1);
    CHECK(send.unsent_until == 5UL + OC_CHAT_SEND_UNSENT_RETRY_S);
    CHECK(send.outbox.entries[slot].state == OC_CHAT_OUTBOX_QUEUED);
    CHECK(send.outbox.entries[slot].run_id[0] == '\0');
    /* During the pause nothing is sent, the pause stays. */
    CHECK(oc_chat_send_next(&send, 14UL, &taken) == 0);
    CHECK(send.unsent_until == 15UL);
    /* Once due the pause ends, whether or not a message is next. */
    CHECK(oc_chat_send_next(&send, 15UL, &taken) == 1 && taken == slot);
    CHECK(send.unsent_until == 0UL);

    /* Accepted: the run is tracked; the other chat's message is next. */
    CHECK(oc_chat_send_begin(&send, slot, id, 15UL) == 1);
    CHECK(oc_chat_send_take(&send, &taken) == 1 && taken == slot);
    CHECK(oc_chat_send_take(&send, &taken) == 0);
    CHECK(oc_chat_send_finished(&send, slot, OC_CHAT_SEND_RESULT_ACCEPTED, "run-1", 16UL) ==
        OC_CHAT_OUTBOX_WAITING);
    CHECK(strcmp(send.outbox.entries[slot].run_id, "run-1") == 0);
    CHECK(send.unsent_until == 0UL);
    CHECK(oc_chat_send_next(&send, 16UL, &taken) == 1 && taken == other);

    /* Unsent result: the pause starts; the third attempt holds it. */
    CHECK(oc_chat_send_begin(&send, other, id, 16UL) == 1);
    CHECK(oc_chat_send_take(&send, &taken) == 1);
    CHECK(oc_chat_send_finished(&send, other, OC_CHAT_SEND_RESULT_UNSENT, "", 20UL) ==
        OC_CHAT_OUTBOX_QUEUED);
    CHECK(send.unsent_until == 30UL);
    CHECK(oc_chat_send_begin(&send, other, id, 30UL) == 1);
    CHECK(oc_chat_send_finished(&send, other, OC_CHAT_SEND_RESULT_UNSENT, "", 31UL) ==
        OC_CHAT_OUTBOX_QUEUED);
    CHECK(oc_chat_send_begin(&send, other, id, 41UL) == 1);
    CHECK(oc_chat_send_finished(&send, other, OC_CHAT_SEND_RESULT_UNSENT, "", 42UL) ==
        OC_CHAT_OUTBOX_HELD);
    CHECK(oc_chat_send_next(&send, 100UL, &taken) == 0);
    /* Senden retries the chat's held messages and ends the pause. */
    send.unsent_until = 200UL;
    CHECK(oc_chat_send_retry_held(&send, "agent:main:a") == 0U);
    CHECK(send.unsent_until == 200UL);
    CHECK(oc_chat_send_retry_held(&send, "agent:main:b") == 1U);
    CHECK(send.unsent_until == 0UL);
    CHECK(send.outbox.entries[other].state == OC_CHAT_OUTBOX_QUEUED);

    /* Rejected and cancelled messages leave the outbox. */
    CHECK(oc_chat_send_begin(&send, other, id, 50UL) == 1);
    CHECK(oc_chat_send_finished(&send, other, OC_CHAT_SEND_RESULT_REJECTED, "", 51UL) ==
        OC_CHAT_OUTBOX_FREE);
    other = enqueue(&send, "agent:main:b", "three");
    CHECK(oc_chat_send_begin(&send, other, id, 52UL) == 1);
    CHECK(oc_chat_send_finished(&send, other, OC_CHAT_SEND_RESULT_CANCELLED, "", 53UL) ==
        OC_CHAT_OUTBOX_FREE);
    other = enqueue(&send, "agent:main:b", "four");
    CHECK(oc_chat_send_begin(&send, other, id, 54UL) == 1);
    CHECK(oc_chat_send_finished(&send, other, OC_CHAT_SEND_RESULT_UNCERTAIN, "", 55UL) ==
        OC_CHAT_OUTBOX_UNCERTAIN);
    CHECK(oc_chat_send_finished(&send, OC_CHAT_OUTBOX_CAPACITY,
        OC_CHAT_SEND_RESULT_ACCEPTED, "", 55UL) == OC_CHAT_OUTBOX_FREE);
    /* Retry of every chat (link up again). */
    send.unsent_until = 7UL;
    CHECK(oc_chat_send_retry_held(&send, NULL) == 0U);
    CHECK(send.unsent_until == 7UL);
}

static void test_link_drops(void)
{
    oc_chat_send send;
    unsigned int slot;
    oc_chat_send_init(&send);
    slot = waiting(&send, "agent:main:a", "run-a");
    CHECK(oc_chat_send_link_drops(&send, 0UL, 9UL) == 0);
    CHECK(send.outbox.entries[slot].state == OC_CHAT_OUTBOX_WAITING);
    CHECK(oc_chat_send_link_drops(&send, 1UL, 9UL) == 1);
    CHECK(send.seen_link_drops == 1UL);
    CHECK(send.outbox.entries[slot].state == OC_CHAT_OUTBOX_UNCERTAIN);
    CHECK(send.outbox.entries[slot].reason == OC_CHAT_OUTBOX_REASON_LINK);
    CHECK(oc_chat_send_link_drops(&send, 1UL, 10UL) == 0);
}

static void expect_status(const oc_chat_send *send, const char *key, const char *expected)
{
    char text[160];
    if (expected == NULL) {
        CHECK(oc_chat_send_status(send, key, text, sizeof(text)) == 0);
        return;
    }
    CHECK(oc_chat_send_status(send, key, text, sizeof(text)) == 1);
    CHECK(strcmp(text, expected) == 0);
    if (strcmp(text, expected) != 0) printf("  got \"%s\" want \"%s\"\n", text, expected);
}

static void test_status(void)
{
    oc_chat_send send;
    unsigned int slot;
    unsigned int queued;
    char expected[200];
    char number[12];
    char many[80];
    char id[OC_CHAT_ID_CAPACITY];
    oc_chat_send_init(&send);
    expect_status(&send, "agent:main:a", NULL);
    slot = enqueue(&send, "agent:main:a", "x");
    expect_status(&send, "agent:main:a", oc_text(MSG_QUEUED_ONE));
    /* Another chat's queue is not the open chat's state. */
    expect_status(&send, "agent:main:b", NULL);
    (void)enqueue(&send, "agent:main:a", "y");
    (void)enqueue(&send, "agent:main:a", "z");
    (void)oc_text_format(many, sizeof(many), MSG_QUEUED_MANY, oc_text_number(number, 3UL), NULL);
    expect_status(&send, "agent:main:a", many);
    oc_chat_send_run_id(&send, 1UL, 1UL, id);
    CHECK(oc_chat_send_begin(&send, slot, id, 2UL) == 1);
    (void)oc_text_format(many, sizeof(many), MSG_QUEUED_MANY, oc_text_number(number, 2UL), NULL);
    strcpy(expected, oc_text(MSG_SENDING));
    strcat(expected, "; ");
    strcat(expected, many);
    expect_status(&send, "agent:main:a", expected);
    CHECK(oc_chat_send_take(&send, &queued) == 1);
    (void)oc_chat_send_finished(&send, slot, OC_CHAT_SEND_RESULT_ACCEPTED, "r", 3UL);
    strcpy(expected, oc_text(MSG_DELIVERED_WAITING));
    strcat(expected, "; ");
    strcat(expected, many);
    expect_status(&send, "agent:main:a", expected);
    send.outbox.entries[slot].abort_requested = 1;
    strcpy(expected, oc_text(MSG_ABORT_REQUESTED));
    strcat(expected, "; ");
    strcat(expected, many);
    expect_status(&send, "agent:main:a", expected);

    /* Uncertain messages by reason, held ones, alone. */
    oc_chat_send_init(&send);
    slot = waiting(&send, "agent:main:a", "r");
    send.outbox.entries[slot].state = OC_CHAT_OUTBOX_UNCERTAIN;
    send.outbox.entries[slot].reason = OC_CHAT_OUTBOX_REASON_NO_ACK;
    expect_status(&send, "agent:main:a", oc_text(MSG_NO_ACK));
    send.outbox.entries[slot].reason = OC_CHAT_OUTBOX_REASON_LINK;
    expect_status(&send, "agent:main:a", oc_text(MSG_LINK_LOST));
    send.outbox.entries[slot].reason = OC_CHAT_OUTBOX_REASON_NO_REPLY;
    expect_status(&send, "agent:main:a", oc_text(MSG_NO_REPLY));
    send.outbox.entries[slot].reason = OC_CHAT_OUTBOX_REASON_ABORT;
    expect_status(&send, "agent:main:a", oc_text(MSG_ABORT_UNCONFIRMED));
    send.outbox.entries[slot].reason = OC_CHAT_OUTBOX_REASON_NONE;
    expect_status(&send, "agent:main:a", oc_text(MSG_ABORT_UNCONFIRMED));
    send.outbox.entries[slot].state = OC_CHAT_OUTBOX_HELD;
    expect_status(&send, "agent:main:a", oc_text(MSG_HELD));
    /* A short buffer is cut, never overrun. */
    {
        char small[5];
        CHECK(oc_chat_send_status(&send, "agent:main:a", small, sizeof(small)) == 1);
        CHECK(strlen(small) == 4U);
        CHECK(oc_chat_send_status(&send, "agent:main:a", small, 0U) == 0);
    }
}

static oc_chat_abort_input abort_input(const char *key)
{
    oc_chat_abort_input input;
    memset(&input, 0, sizeof(input));
    input.open_key = key;
    return input;
}

static void test_abort_plan(void)
{
    oc_chat_send send;
    oc_chat_abort_input input;
    unsigned int slot;
    unsigned int own;
    char id[OC_CHAT_ID_CAPACITY];
    oc_chat_send_init(&send);
    input = abort_input("agent:main:a");
    /* No message of the open chat, no session, nothing busy. */
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_NONE);
    input.busy = 1;
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_WORKER);
    input.session_running = 1;
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_NONE);
    input.command_active = 1;
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_COMMAND);
    input.command_is_send_or_abort = 1;
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_NONE);

    /* A queued message is not "active": the command rules apply. */
    slot = enqueue(&send, "agent:main:a", "q");
    input.command_is_send_or_abort = 0;
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_COMMAND);

    /* SENDING: only the running SEND's own message can be stopped. */
    oc_chat_send_run_id(&send, 1UL, 1UL, id);
    CHECK(oc_chat_send_begin(&send, slot, id, 1UL) == 1);
    own = 99U;
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_SENDING);
    CHECK(own == slot);
    input.command_active = 0;
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_OWN_NOTHING);
    input.command_active = 1;
    send.send_slot = -1;
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_OWN_NOTHING);
    send.send_slot = (int)slot;

    /* WAITING: one request; a repeated press does nothing. */
    CHECK(oc_chat_send_take(&send, &own) == 1);
    (void)oc_chat_send_finished(&send, slot, OC_CHAT_SEND_RESULT_ACCEPTED, "run-a", 2UL);
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_REPLY);
    oc_chat_send_request_abort(&send, slot);
    CHECK(send.outbox.entries[slot].abort_requested == 1);
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_OWN_NOTHING);
    /* Another chat's message is not touched. */
    input.open_key = "agent:main:b";
    input.command_active = 0;
    input.session_running = 0;
    input.busy = 0;
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_NONE);
    input.open_key = "agent:main:a";

    /* UNCERTAIN: the explicit release. */
    send.outbox.entries[slot].state = OC_CHAT_OUTBOX_UNCERTAIN;
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_RELEASE);
    /* #122: HELD is not running; Abbrechen leaves it (and the composer)
     * alone and only stops a running command. */
    send.outbox.entries[slot].state = OC_CHAT_OUTBOX_HELD;
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_NONE);
    input.session_running = 1;
    input.command_active = 1;
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_COMMAND);
    CHECK(send.outbox.entries[slot].state == OC_CHAT_OUTBOX_HELD);
    CHECK(oc_chat_send_unsent_pick(&send, "agent:main:a", &own) && own == slot);
    CHECK(!oc_chat_send_unsent_pick(&send, "agent:main:b", &own));
    /* Held is not running: Abbrechen is not enabled for it alone. */
    CHECK(!oc_chat_send_own_running(&send, "agent:main:a"));
    send.outbox.entries[slot].state = OC_CHAT_OUTBOX_WAITING;
    CHECK(oc_chat_send_own_running(&send, "agent:main:a"));
    CHECK(!oc_chat_send_own_running(&send, "agent:main:b"));
    send.outbox.entries[slot].state = OC_CHAT_OUTBOX_UNCERTAIN;
    CHECK(oc_chat_send_own_running(&send, "agent:main:a"));
}

/*
 * #122: several messages of one chat under way. Abbrechen stops what runs
 * (the oldest acknowledged run), a second press does not reach for the
 * next one, and the status names what runs first.
 */
static void test_abort_plan_several(void)
{
    oc_chat_send send;
    oc_chat_abort_input input;
    unsigned int first;
    unsigned int second;
    unsigned int third;
    unsigned int own;
    char text[160];
    oc_chat_send_init(&send);
    input = abort_input("agent:main:a");
    input.session_running = 1;
    first = enqueue(&send, "agent:main:a", "eins");
    CHECK(oc_chat_send_begin(&send, first, "run-1", 1UL));
    CHECK(oc_chat_send_take(&send, &own));
    (void)oc_chat_send_finished(&send, first, OC_CHAT_SEND_RESULT_ACCEPTED, "", 1UL);
    /* The Nachtrag goes out while the reply runs. */
    second = enqueue(&send, "agent:main:a", "Nachtrag");
    CHECK(oc_chat_send_next(&send, 2UL, &own) && own == second);
    CHECK(oc_chat_send_begin(&send, second, "run-2", 2UL));
    input.command_active = 1;
    input.command_is_send_or_abort = 1;
    CHECK(oc_chat_send_status(&send, "agent:main:a", text, sizeof(text)) == 1);
    /* What is written now speaks first. */
    CHECK(strcmp(text, oc_text(MSG_SENDING)) == 0);
    /* The running reply first, not the Nachtrag being written. */
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_REPLY && own == first);
    oc_chat_send_request_abort(&send, first);
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_OWN_NOTHING && own == first);
    CHECK(oc_chat_send_take(&send, &own));
    (void)oc_chat_send_finished(&send, second, OC_CHAT_SEND_RESULT_ACCEPTED, "", 3UL);
    input.command_active = 0;
    input.command_is_send_or_abort = 0;
    /* A refresh now would hide the Nachtrag's own entry. */
    CHECK(!oc_chat_send_refresh_now(&send, "agent:main:a"));
    CHECK(oc_chat_send_refresh_now(&send, "agent:main:b"));
    /* Still the first run's abort under way: the Nachtrag is not touched. */
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_OWN_NOTHING);
    CHECK(send.outbox.entries[second].abort_requested == 0);
    /* The first ended: now the Nachtrag's run is what runs. */
    CHECK(oc_chat_outbox_run_event(&send.outbox, "agent:main:a", "run-1", OC_CHAT_RUN_EVENT_ABORTED, 4UL,
        NULL) == OC_CHAT_OUTBOX_ENDED);
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_REPLY && own == second);
    /* An unclear older message comes after the running reply. */
    third = enqueue(&send, "agent:main:a", "drei");
    CHECK(oc_chat_send_begin(&send, third, "run-3", 5UL));
    CHECK(oc_chat_send_take(&send, &own));
    (void)oc_chat_send_finished(&send, third, OC_CHAT_SEND_RESULT_UNCERTAIN, "", 5UL);
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_REPLY && own == second);
    CHECK(oc_chat_send_status(&send, "agent:main:a", text, sizeof(text)) == 1);
    CHECK(strcmp(text, "Message delivered - waiting for the reply") == 0);
    CHECK(oc_chat_outbox_run_event(&send.outbox, "agent:main:a", "run-2", OC_CHAT_RUN_EVENT_FINAL, 6UL,
        NULL) == OC_CHAT_OUTBOX_ENDED);
    /* The first run's refresh would have waited for the Nachtrag; with
     * only the unclear "drei" left it may come. */
    CHECK(oc_chat_send_refresh_now(&send, "agent:main:a"));
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_RELEASE && own == third);
    CHECK(oc_chat_send_release(&send, "agent:main:a"));
    CHECK(oc_chat_outbox_used(&send.outbox) == 0U);
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_NONE);
}

/*
 * #71: the worker's run table has OC_CHAT_OUTBOX_CAPACITY places and
 * forgets a run only at its end or on the window's forget (chat.abort of
 * a released run, dropped from the table as that ABORT starts:
 * begin_command in src/oc_chat_amiga.c). Up to 1.0.23 three paths left a
 * place taken that nobody could free until a restart: a forget whose
 * ABORT could not start, a release beyond OC_CHAT_OUTBOX_CAPACITY pending
 * forgets, and so also a message whose SEND was cancelled while waiting
 * for its ACK without the chat.abort going out (its run stays in the
 * table and only the release's forget can free it). These tests drive the
 * window's module together with a run table standing in for the worker.
 */

/* The worker side: what pump_aborts + begin_command do with one ABORT. */
static int pump_one_abort(oc_chat_send *send, oc_chat_run_table *runs, int starts)
{
    oc_chat_abort_request request;
    if (!oc_chat_send_next_abort(send, &request)) return 0;
    if (!starts) {
        oc_chat_send_abort_not_started(send, &request);
        return 1;
    }
    if (request.forget)
        oc_chat_run_table_remove(runs, oc_chat_run_table_find(runs, request.session_key,
            request.run_id));
    oc_chat_send_abort_finished(send, 1);
    return 1;
}

/* SEND of a new message of key as run; the worker registers it. */
static unsigned int send_run(oc_chat_send *send, oc_chat_run_table *runs, const char *key,
    const char *run, oc_chat_send_result result)
{
    unsigned int slot;
    unsigned int own;
    slot = enqueue(send, key, "x");
    CHECK(oc_chat_send_next(send, 1UL, &own) && own == slot);
    CHECK(oc_chat_send_begin(send, slot, run, 1UL));
    CHECK(oc_chat_run_table_add(runs, key, run, "1"));
    if (result == OC_CHAT_SEND_RESULT_ACCEPTED)
        oc_chat_run_table_answered(runs, oc_chat_run_table_find(runs, key, run), "");
    CHECK(oc_chat_send_take(send, &own) && own == slot);
    (void)oc_chat_send_finished(send, slot, result, run, 1UL);
    return slot;
}

static void make_run(char *run, const char *prefix, unsigned int n)
{
    size_t length;
    strcpy(run, prefix);
    length = strlen(run);
    run[length++] = (char)('a' + (int)(n / 26U % 26U));
    run[length++] = (char)('a' + (int)(n % 26U));
    run[length] = '\0';
}

static void test_71_run_places(void)
{
    oc_chat_send send;
    oc_chat_run_table runs;
    unsigned int i;
    unsigned int own;
    unsigned int pumps;
    oc_chat_abort_request request;
    char run[24];
    oc_chat_send_init(&send);
    oc_chat_run_table_init(&runs);
    /* Eight runs: four per chat in two chats (#122 makes this reachable
     * with one chat's follow-ups). */
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        make_run(run, "run-", i);
        (void)send_run(&send, &runs, i < 4U ? "agent:main:a" : "agent:main:b", run,
            OC_CHAT_SEND_RESULT_ACCEPTED);
    }
    CHECK(oc_chat_run_table_count(&runs) == OC_CHAT_OUTBOX_CAPACITY);
    CHECK(oc_chat_outbox_enqueue(&send.outbox, "agent:main:c", "neun", 1UL, &own) == OC_CHAT_OUTBOX_FULL);
    /* Link lost: uncertain, the worker keeps all entries. */
    CHECK(oc_chat_send_link_drops(&send, 1UL, 2UL));
    for (i = 0U; i < 4U; i++) CHECK(oc_chat_send_release(&send, "agent:main:a"));
    CHECK(send.forget_count == 4U);
    /* The first forget's ABORT cannot start: it stays queued. */
    CHECK(pump_one_abort(&send, &runs, 0));
    CHECK(send.forget_count == 4U);
    /* A new message waits until every forget is out. */
    own = enqueue(&send, "agent:main:a", "neu");
    CHECK(oc_chat_send_next(&send, 3UL, &i) == 0);
    while (pump_one_abort(&send, &runs, 1)) continue;
    /* All four places are free again; chat B's runs were not touched. */
    CHECK(oc_chat_run_table_count(&runs) == 4U);
    for (i = 4U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        make_run(run, "run-", i);
        CHECK(oc_chat_run_table_find(&runs, "agent:main:b", run) >= 0);
    }
    CHECK(oc_chat_send_next(&send, 3UL, &i) == 1 && i == own);
    (void)oc_chat_outbox_discard(&send.outbox, own);
    /* As many new runs as the window has places, all accepted. */
    for (i = 0U; i < 4U; i++) {
        make_run(run, "new-", i);
        (void)send_run(&send, &runs, "agent:main:a", run, OC_CHAT_SEND_RESULT_ACCEPTED);
    }
    CHECK(oc_chat_run_table_count(&runs) == OC_CHAT_OUTBOX_CAPACITY);
    CHECK(oc_chat_outbox_used(&send.outbox) == OC_CHAT_OUTBOX_CAPACITY);

    /* An active run of the same chat stays: only the released one goes. */
    oc_chat_send_init(&send);
    oc_chat_run_table_init(&runs);
    (void)send_run(&send, &runs, "agent:main:a", "run-old", OC_CHAT_SEND_RESULT_ACCEPTED);
    CHECK(oc_chat_send_link_drops(&send, 1UL, 2UL));
    own = send_run(&send, &runs, "agent:main:a", "run-new", OC_CHAT_SEND_RESULT_ACCEPTED);
    CHECK(oc_chat_send_release(&send, "agent:main:a"));
    CHECK(send.forget_count == 1U && strcmp(send.forget_run[0], "run-old") == 0);
    while (pump_one_abort(&send, &runs, 1)) continue;
    CHECK(oc_chat_run_table_count(&runs) == 1U);
    CHECK(oc_chat_run_table_find(&runs, "agent:main:a", "run-new") >= 0);
    CHECK(send.outbox.entries[own].state == OC_CHAT_OUTBOX_WAITING);
    CHECK(oc_chat_send_release(&send, "agent:main:a") == 0);

    /* Many more than eight releases over many cycles, every third forget
     * failing to start once: no place leaks, nothing is sent twice, and
     * the queue always drains in a bounded number of steps. */
    oc_chat_send_init(&send);
    oc_chat_run_table_init(&runs);
    pumps = 0U;
    for (own = 0U; own < 20U; own++) {
        unsigned int steps;
        for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
            make_run(run, "c-", own * OC_CHAT_OUTBOX_CAPACITY + i);
            (void)send_run(&send, &runs, (i & 1U) ? "agent:main:a" : "agent:main:b", run,
                i == 0U ? OC_CHAT_SEND_RESULT_UNCERTAIN : OC_CHAT_SEND_RESULT_ACCEPTED);
        }
        CHECK(oc_chat_run_table_count(&runs) == OC_CHAT_OUTBOX_CAPACITY);
        CHECK(oc_chat_send_link_drops(&send, (unsigned long)own + 1UL, 2UL));
        for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++)
            CHECK(oc_chat_send_release(&send, (i & 1U) ? "agent:main:a" : "agent:main:b"));
        CHECK(oc_chat_outbox_used(&send.outbox) == 0U);
        CHECK(send.forget_count == OC_CHAT_OUTBOX_CAPACITY);
        steps = 0U;
        while (send.forget_count != 0U && steps < 4U * OC_CHAT_OUTBOX_CAPACITY) {
            int starts;
            starts = (pumps % 3U) != 0U;
            pumps++;
            steps++;
            CHECK(pump_one_abort(&send, &runs, starts));
            CHECK(oc_chat_send_next(&send, 5UL, &i) == 0);
        }
        CHECK(send.forget_count == 0U);
        CHECK(oc_chat_run_table_count(&runs) == 0U);
        CHECK(oc_chat_send_next_abort(&send, &request) == 0);
        CHECK(oc_chat_send_pending(&send) == 0);
    }

    /* Abbrechen while waiting for the ACK. The chat.abort went out: the
     * worker drops the run, the message ends, nothing to forget. */
    oc_chat_send_init(&send);
    oc_chat_run_table_init(&runs);
    own = enqueue(&send, "agent:main:a", "x");
    CHECK(oc_chat_send_next(&send, 1UL, &i) && i == own);
    CHECK(oc_chat_send_begin(&send, own, "amiga-1-2-1", 1UL));
    CHECK(oc_chat_run_table_add(&runs, "agent:main:a", "amiga-1-2-1", "7"));
    oc_chat_run_table_remove(&runs, oc_chat_run_table_find(&runs, "agent:main:a", "amiga-1-2-1"));
    CHECK(oc_chat_send_take(&send, &i));
    CHECK(oc_chat_send_finished(&send, own, OC_CHAT_SEND_RESULT_CANCELLED, "amiga-1-2-1", 2UL) ==
        OC_CHAT_OUTBOX_FREE);
    CHECK(send.forget_count == 0U && oc_chat_run_table_count(&runs) == 0U);
    /* It could not go out (link gone): the run stays in the table and the
     * message unclear with its client run id; the release frees both. */
    own = enqueue(&send, "agent:main:a", "y");
    CHECK(oc_chat_send_next(&send, 3UL, &i) && i == own);
    CHECK(oc_chat_send_begin(&send, own, "amiga-1-2-2", 3UL));
    CHECK(oc_chat_run_table_add(&runs, "agent:main:a", "amiga-1-2-2", "8"));
    CHECK(oc_chat_send_take(&send, &i));
    CHECK(oc_chat_send_finished(&send, own, OC_CHAT_SEND_RESULT_UNCERTAIN, "amiga-1-2-2", 4UL) ==
        OC_CHAT_OUTBOX_UNCERTAIN);
    CHECK(send.outbox.entries[own].reason == OC_CHAT_OUTBOX_REASON_NO_ACK);
    CHECK(oc_chat_send_release(&send, "agent:main:a"));
    CHECK(send.forget_count == 1U && strcmp(send.forget_run[0], "amiga-1-2-2") == 0);
    CHECK(pump_one_abort(&send, &runs, 0));
    CHECK(pump_one_abort(&send, &runs, 1));
    CHECK(oc_chat_run_table_count(&runs) == 0U);
    CHECK(oc_chat_send_pending(&send) == 0);
    /* Released, never resent. */
    CHECK(oc_chat_send_next(&send, 20UL, &i) == 0);
}

/*
 * The composer as return_held_message in src/openclaw_app.c sees it: a
 * text, and the faults a real gadget can have (export without memory,
 * conversion without memory, contents that do not arrive intact).
 */
typedef struct held_composer {
    char text[64];
    int export_fails_before;
    int convert_fails;
    int set_truncates;
    int export_fails_after;
    int cleared;
} held_composer;

/* The app's flow, step for step, with the module's rules. */
static oc_chat_held_outcome held_return(oc_chat_send *send, unsigned int slot,
    held_composer *composer)
{
    oc_chat_held_outcome outcome;
    char converted[64];
    outcome = oc_chat_send_held_admit(composer->export_fails_before ? NULL : composer->text);
    if (outcome == OC_CHAT_HELD_RETURNED) {
        if (composer->convert_fails) {
            outcome = OC_CHAT_HELD_KEPT_ERROR;
        } else {
            strcpy(converted, send->outbox.entries[slot].text);
            strcpy(composer->text, converted);
            if (composer->set_truncates) composer->text[1] = '\0';
            outcome = oc_chat_send_held_verify(converted,
                composer->export_fails_after ? NULL : composer->text);
            if (outcome != OC_CHAT_HELD_RETURNED) {
                composer->text[0] = '\0';
                composer->cleared = 1;
            }
        }
    }
    (void)oc_chat_send_held_take(send, slot, outcome);
    return outcome;
}

/* A HELD message of key with text (never written). */
static unsigned int held(oc_chat_send *send, const char *key, const char *text)
{
    unsigned int slot;
    slot = enqueue(send, key, text);
    send->outbox.entries[slot].state = OC_CHAT_OUTBOX_HELD;
    return slot;
}

/* Still held, unchanged, and nothing about to be sent. */
static void expect_still_held(oc_chat_send *send, unsigned int slot, const char *text)
{
    unsigned int next;
    CHECK(send->outbox.entries[slot].state == OC_CHAT_OUTBOX_HELD);
    CHECK(strcmp(send->outbox.entries[slot].text, text) == 0);
    CHECK(send->send_slot == -1);
    next = OC_CHAT_OUTBOX_CAPACITY;
    CHECK(oc_chat_send_next(send, 5UL, &next) == 0);
}

static void test_held_return(void)
{
    oc_chat_send send;
    held_composer composer;
    unsigned int slot;
    unsigned int other;

    /* The rules alone. Only an empty editor (line breaks at most) admits. */
    CHECK(oc_chat_send_held_admit("") == OC_CHAT_HELD_RETURNED);
    CHECK(oc_chat_send_held_admit("\n") == OC_CHAT_HELD_RETURNED);
    CHECK(oc_chat_send_held_admit("\r\n\n") == OC_CHAT_HELD_RETURNED);
    CHECK(oc_chat_send_held_admit("x") == OC_CHAT_HELD_KEPT_INPUT);
    CHECK(oc_chat_send_held_admit(" ") == OC_CHAT_HELD_KEPT_INPUT);
    CHECK(oc_chat_send_held_admit("\t\n") == OC_CHAT_HELD_KEPT_INPUT);
    CHECK(oc_chat_send_held_admit("\nx") == OC_CHAT_HELD_KEPT_INPUT);
    CHECK(oc_chat_send_held_admit(NULL) == OC_CHAT_HELD_KEPT_ERROR);
    /* Read back: exact, trailing line breaks aside. */
    CHECK(oc_chat_send_held_verify("hi", "hi") == OC_CHAT_HELD_RETURNED);
    CHECK(oc_chat_send_held_verify("hi", "hi\n") == OC_CHAT_HELD_RETURNED);
    CHECK(oc_chat_send_held_verify("hi\n", "hi") == OC_CHAT_HELD_RETURNED);
    CHECK(oc_chat_send_held_verify("a\nb", "a\nb\r\n") == OC_CHAT_HELD_RETURNED);
    CHECK(oc_chat_send_held_verify("hi", "h") == OC_CHAT_HELD_KEPT_ERROR);
    CHECK(oc_chat_send_held_verify("hi", "hi!") == OC_CHAT_HELD_KEPT_ERROR);
    CHECK(oc_chat_send_held_verify("hi", "\nhi") == OC_CHAT_HELD_KEPT_ERROR);
    CHECK(oc_chat_send_held_verify("hi", "") == OC_CHAT_HELD_KEPT_ERROR);
    CHECK(oc_chat_send_held_verify("hi", NULL) == OC_CHAT_HELD_KEPT_ERROR);
    CHECK(oc_chat_send_held_verify(NULL, "hi") == OC_CHAT_HELD_KEPT_ERROR);
    /* Three distinct, localised status lines. */
    CHECK(oc_chat_send_held_text(OC_CHAT_HELD_RETURNED) == MSG_UNSENT_RETURNED);
    CHECK(oc_chat_send_held_text(OC_CHAT_HELD_KEPT_INPUT) == MSG_UNSENT_KEPT_INPUT);
    CHECK(oc_chat_send_held_text(OC_CHAT_HELD_KEPT_ERROR) == MSG_UNSENT_KEPT_ERROR);
    CHECK(strcmp(oc_text(MSG_UNSENT_KEPT_INPUT), oc_text(MSG_UNSENT_KEPT_ERROR)) != 0);
    CHECK(strcmp(oc_text(MSG_UNSENT_KEPT_INPUT), oc_text(MSG_UNSENT_RETURNED)) != 0);

    /* Empty composer: the message moves there and leaves the queue. */
    oc_chat_send_init(&send);
    slot = held(&send, "agent:main:a", "held text");
    memset(&composer, 0, sizeof(composer));
    CHECK(held_return(&send, slot, &composer) == OC_CHAT_HELD_RETURNED);
    CHECK(strcmp(composer.text, "held text") == 0);
    CHECK(send.outbox.entries[slot].state == OC_CHAT_OUTBOX_FREE);
    CHECK(oc_chat_send_pending(&send) == 0);

    /* The composer holds text: refused, both texts stay, nothing sent. */
    oc_chat_send_init(&send);
    slot = held(&send, "agent:main:a", "held text");
    memset(&composer, 0, sizeof(composer));
    strcpy(composer.text, "my new draft");
    CHECK(held_return(&send, slot, &composer) == OC_CHAT_HELD_KEPT_INPUT);
    CHECK(strcmp(composer.text, "my new draft") == 0);
    expect_still_held(&send, slot, "held text");
    /* Pressing again changes nothing. */
    CHECK(held_return(&send, slot, &composer) == OC_CHAT_HELD_KEPT_INPUT);
    CHECK(strcmp(composer.text, "my new draft") == 0);
    expect_still_held(&send, slot, "held text");
    /* Even when the draft is the held text itself (Abbrechen twice). */
    strcpy(composer.text, "held text");
    CHECK(held_return(&send, slot, &composer) == OC_CHAT_HELD_KEPT_INPUT);
    expect_still_held(&send, slot, "held text");
    /* Once the user cleared the composer, it is returned. */
    composer.text[0] = '\0';
    CHECK(held_return(&send, slot, &composer) == OC_CHAT_HELD_RETURNED);
    CHECK(strcmp(composer.text, "held text") == 0);
    CHECK(send.outbox.entries[slot].state == OC_CHAT_OUTBOX_FREE);

    /* Faults: the message always stays held, the composer keeps its text
     * (or is empty again, as it was). */
    oc_chat_send_init(&send);
    slot = held(&send, "agent:main:a", "held text");
    memset(&composer, 0, sizeof(composer));
    strcpy(composer.text, "draft");
    composer.export_fails_before = 1;
    CHECK(held_return(&send, slot, &composer) == OC_CHAT_HELD_KEPT_ERROR);
    CHECK(strcmp(composer.text, "draft") == 0 && !composer.cleared);
    expect_still_held(&send, slot, "held text");
    /* An unreadable empty composer is not taken for an empty one. */
    composer.text[0] = '\0';
    CHECK(held_return(&send, slot, &composer) == OC_CHAT_HELD_KEPT_ERROR);
    expect_still_held(&send, slot, "held text");
    memset(&composer, 0, sizeof(composer));
    composer.convert_fails = 1;
    CHECK(held_return(&send, slot, &composer) == OC_CHAT_HELD_KEPT_ERROR);
    CHECK(composer.text[0] == '\0' && !composer.cleared);
    expect_still_held(&send, slot, "held text");
    memset(&composer, 0, sizeof(composer));
    composer.set_truncates = 1;
    CHECK(held_return(&send, slot, &composer) == OC_CHAT_HELD_KEPT_ERROR);
    CHECK(composer.text[0] == '\0' && composer.cleared);
    expect_still_held(&send, slot, "held text");
    memset(&composer, 0, sizeof(composer));
    composer.export_fails_after = 1;
    CHECK(held_return(&send, slot, &composer) == OC_CHAT_HELD_KEPT_ERROR);
    CHECK(composer.text[0] == '\0' && composer.cleared);
    expect_still_held(&send, slot, "held text");

    /* take: only the HELD message in that slot, only when returned. */
    oc_chat_send_init(&send);
    slot = held(&send, "agent:main:a", "a");
    other = held(&send, "agent:main:b", "b");
    CHECK(oc_chat_send_held_take(&send, slot, OC_CHAT_HELD_KEPT_INPUT) == 0);
    CHECK(oc_chat_send_held_take(&send, slot, OC_CHAT_HELD_KEPT_ERROR) == 0);
    CHECK(oc_chat_send_held_take(&send, OC_CHAT_OUTBOX_CAPACITY, OC_CHAT_HELD_RETURNED) == 0);
    send.outbox.entries[slot].state = OC_CHAT_OUTBOX_QUEUED;
    CHECK(oc_chat_send_held_take(&send, slot, OC_CHAT_HELD_RETURNED) == 0);
    CHECK(send.outbox.entries[slot].state == OC_CHAT_OUTBOX_QUEUED);
    send.outbox.entries[slot].state = OC_CHAT_OUTBOX_HELD;
    CHECK(oc_chat_send_held_take(&send, slot, OC_CHAT_HELD_RETURNED) == 1);
    CHECK(send.outbox.entries[slot].state == OC_CHAT_OUTBOX_FREE);
    CHECK(send.outbox.entries[other].state == OC_CHAT_OUTBOX_HELD);
    CHECK(strcmp(send.outbox.entries[other].text, "b") == 0);
    CHECK(oc_chat_send_held_take(&send, slot, OC_CHAT_HELD_RETURNED) == 0);
}

static void test_release_and_aborts(void)
{
    oc_chat_send send;
    oc_chat_abort_request request;
    unsigned int a;
    unsigned int b;
    unsigned int c;
    unsigned int i;
    oc_chat_send_init(&send);
    CHECK(oc_chat_send_next_abort(&send, &request) == 0);
    a = waiting(&send, "agent:main:a", "run-a");
    b = waiting(&send, "agent:main:b", "run-b");
    c = waiting(&send, "agent:main:c", "run-c");
    /* Only uncertain messages can be released. */
    CHECK(oc_chat_send_release(&send, "agent:main:a") == 0);
    send.outbox.entries[a].state = OC_CHAT_OUTBOX_UNCERTAIN;
    send.outbox.entries[b].state = OC_CHAT_OUTBOX_UNCERTAIN;
    /* The key passed may be the entry's own text. */
    CHECK(oc_chat_send_release(&send, send.outbox.entries[a].session_key) == 1);
    CHECK(send.outbox.entries[a].state == OC_CHAT_OUTBOX_FREE);
    CHECK(send.forget_count == 1U);
    CHECK(strcmp(send.forget_key[0], "agent:main:a") == 0);
    CHECK(strcmp(send.forget_run[0], "run-a") == 0);
    /* Without a Gateway run id there is nothing to forget. */
    send.outbox.entries[b].run_id[0] = '\0';
    CHECK(oc_chat_send_release(&send, "agent:main:b") == 1);
    CHECK(send.forget_count == 1U);
    CHECK(oc_chat_send_pending(&send) == 1);

    /* A requested reply abort waits behind the released run. While a
     * forget is pending no message is sent (#71). */
    oc_chat_send_request_abort(&send, c);
    a = enqueue(&send, "agent:main:d", "hi");
    CHECK(oc_chat_send_next(&send, 2UL, &i) == 0);
    send.outbox.entries[a].state = OC_CHAT_OUTBOX_UNCERTAIN;
    strcpy(send.outbox.entries[a].run_id, "run-d");
    CHECK(oc_chat_send_release(&send, "agent:main:d") == 1);
    CHECK(send.forget_count == 2U);
    /* Released runs: oldest first. */
    CHECK(oc_chat_send_next_abort(&send, &request) == 1);
    CHECK(request.forget == 1 && request.slot == -1);
    CHECK(strcmp(request.session_key, "agent:main:a") == 0);
    CHECK(strcmp(request.run_id, "run-a") == 0);
    CHECK(send.abort_slot == -1);
    CHECK(send.forget_count == 1U);
    /* Not started: first in line again, nothing lost (#71). */
    oc_chat_send_abort_not_started(&send, &request);
    CHECK(send.forget_count == 2U);
    CHECK(strcmp(send.forget_run[0], "run-a") == 0);
    CHECK(strcmp(send.forget_run[1], "run-d") == 0);
    CHECK(oc_chat_send_next_abort(&send, &request) == 1);
    CHECK(strcmp(request.run_id, "run-a") == 0);
    CHECK(oc_chat_send_next_abort(&send, &request) == 1);
    CHECK(strcmp(request.session_key, "agent:main:d") == 0);
    CHECK(strcmp(request.run_id, "run-d") == 0);
    CHECK(send.forget_count == 0U);
    /* Then the reply abort, marked as posted. */
    CHECK(oc_chat_send_next_abort(&send, &request) == 1);
    CHECK(request.forget == 0 && request.slot == (int)c);
    CHECK(strcmp(request.session_key, "agent:main:c") == 0);
    CHECK(strcmp(request.run_id, "run-c") == 0);
    CHECK(send.outbox.entries[c].abort_requested == 2);
    CHECK(send.abort_slot == (int)c);
    CHECK(oc_chat_send_next_abort(&send, &request) == 0);
    /* Not started: requested again, picked again. */
    oc_chat_send_abort_not_started(&send, &request);
    CHECK(send.outbox.entries[c].abort_requested == 1);
    CHECK(send.abort_slot == -1);
    CHECK(oc_chat_send_next_abort(&send, &request) == 1 && request.slot == (int)c);
    /* Delivered: stays requested (the run's end follows). */
    oc_chat_send_abort_finished(&send, 1);
    CHECK(send.outbox.entries[c].abort_requested == 2);
    CHECK(send.abort_slot == -1);
    oc_chat_send_abort_finished(&send, 0);
    CHECK(send.outbox.entries[c].abort_requested == 2);
    /* Not delivered while the run still waits: Abbrechen works again. */
    send.outbox.entries[c].abort_requested = 1;
    CHECK(oc_chat_send_next_abort(&send, &request) == 1);
    oc_chat_send_abort_finished(&send, 0);
    CHECK(send.outbox.entries[c].abort_requested == 0);
    /* ... but not once the run became uncertain meanwhile. */
    send.outbox.entries[c].abort_requested = 1;
    CHECK(oc_chat_send_next_abort(&send, &request) == 1);
    send.outbox.entries[c].state = OC_CHAT_OUTBOX_UNCERTAIN;
    oc_chat_send_abort_finished(&send, 0);
    CHECK(send.outbox.entries[c].abort_requested == 2);

    /* No room for another forget: the release is refused and the message
     * stays unclear (#71: up to 1.0.23 it was released and its forget
     * dropped). Once a forget is out it can be released. */
    oc_chat_send_init(&send);
    a = waiting(&send, "agent:main:x", "run-x");
    send.outbox.entries[a].state = OC_CHAT_OUTBOX_UNCERTAIN;
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        strcpy(send.forget_key[i], "agent:main:y");
        strcpy(send.forget_run[i], "run-0");
        send.forget_run[i][4] = (char)('0' + (int)i);
    }
    send.forget_count = OC_CHAT_OUTBOX_CAPACITY;
    CHECK(oc_chat_send_release(&send, "agent:main:x") == 0);
    CHECK(send.outbox.entries[a].state == OC_CHAT_OUTBOX_UNCERTAIN);
    CHECK(send.forget_count == OC_CHAT_OUTBOX_CAPACITY);
    CHECK(oc_chat_send_next_abort(&send, &request) == 1 && strcmp(request.run_id, "run-0") == 0);
    CHECK(oc_chat_send_release(&send, "agent:main:x") == 1);
    CHECK(send.outbox.entries[a].state == OC_CHAT_OUTBOX_FREE);
    CHECK(send.forget_count == OC_CHAT_OUTBOX_CAPACITY);
    CHECK(strcmp(send.forget_run[OC_CHAT_OUTBOX_CAPACITY - 1U], "run-x") == 0);
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++)
        CHECK(oc_chat_send_next_abort(&send, &request) == 1 && request.forget == 1);
    CHECK(strcmp(request.run_id, "run-x") == 0);
    CHECK(oc_chat_send_next_abort(&send, &request) == 0);
    /* The same run is remembered once. */
    oc_chat_send_init(&send);
    a = waiting(&send, "agent:main:x", "run-x");
    send.outbox.entries[a].state = OC_CHAT_OUTBOX_UNCERTAIN;
    CHECK(oc_chat_send_release(&send, "agent:main:x") == 1);
    CHECK(oc_chat_send_next_abort(&send, &request) == 1);
    oc_chat_send_abort_not_started(&send, &request);
    oc_chat_send_abort_not_started(&send, &request);
    CHECK(send.forget_count == 1U);
}

int main(void)
{
    test_init();
    test_compose_check();
    test_queue_refusal();
    test_run_id();
    test_send_cycle();
    test_link_drops();
    test_status();
    test_abort_plan();
    test_abort_plan_several();
    test_71_run_places();
    test_held_return();
    test_release_and_aborts();
    if (failures != 0U) {
        printf("chat send tests failed: %u of %u\n", failures, checks);
        return 1;
    }
    printf("chat send tests passed: %u checks\n", checks);
    return 0;
}
