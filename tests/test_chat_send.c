#include <stdio.h>
#include <string.h>

#include "openclaw/oc_chat_send.h"
#include "openclaw/oc_text.h"

/*
 * Characterization of Senden, Abbrechen and the send queue as start_turn,
 * pump_outbox, pump_aborts, abort_pressed, send_done, abort_done,
 * note_link_drops, send_status_text and make_client_run_id in
 * src/openclaw_app.c decided them inline up to 0.9.18. Pinned on purpose:
 * a released run is popped even when its ABORT cannot start; a released
 * run without a Gateway run id is not remembered; released runs are
 * posted last-in first-out; Abbrechen on a SENDING message only acts when
 * that message is the running SEND.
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

    /* UNCERTAIN and HELD. */
    send.outbox.entries[slot].state = OC_CHAT_OUTBOX_UNCERTAIN;
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_RELEASE);
    send.outbox.entries[slot].state = OC_CHAT_OUTBOX_HELD;
    CHECK(oc_chat_send_abort_plan(&send, &input, &own) == OC_CHAT_ABORT_HELD);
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

    /* A requested reply abort waits behind the released run. */
    oc_chat_send_request_abort(&send, c);
    a = waiting(&send, "agent:main:d", "run-d");
    send.outbox.entries[a].state = OC_CHAT_OUTBOX_UNCERTAIN;
    CHECK(oc_chat_send_release(&send, "agent:main:d") == 1);
    CHECK(send.forget_count == 2U);
    /* Released runs: last in, first out; popped for good. */
    CHECK(oc_chat_send_next_abort(&send, &request) == 1);
    CHECK(request.forget == 1 && request.slot == -1);
    CHECK(strcmp(request.session_key, "agent:main:d") == 0);
    CHECK(strcmp(request.run_id, "run-d") == 0);
    CHECK(send.abort_slot == -1);
    oc_chat_send_abort_not_started(&send, &request);
    CHECK(send.forget_count == 1U);
    CHECK(oc_chat_send_next_abort(&send, &request) == 1);
    CHECK(strcmp(request.run_id, "run-a") == 0);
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

    /* At most one remembered release per outbox slot. */
    oc_chat_send_init(&send);
    send.forget_count = OC_CHAT_OUTBOX_CAPACITY;
    a = waiting(&send, "agent:main:x", "run-x");
    send.outbox.entries[a].state = OC_CHAT_OUTBOX_UNCERTAIN;
    CHECK(oc_chat_send_release(&send, "agent:main:x") == 1);
    CHECK(send.forget_count == OC_CHAT_OUTBOX_CAPACITY);
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++)
        CHECK(oc_chat_send_next_abort(&send, &request) == 1 && request.forget == 1);
    CHECK(oc_chat_send_next_abort(&send, &request) == 0);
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
    test_held_return();
    test_release_and_aborts();
    if (failures != 0U) {
        printf("chat send tests failed: %u of %u\n", failures, checks);
        return 1;
    }
    printf("chat send tests passed: %u checks\n", checks);
    return 0;
}
