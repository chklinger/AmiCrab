#include <string.h>

#include "openclaw/oc_chat_send.h"
#include "openclaw/oc_text.h"

static void copy_text(char *output, size_t capacity, const char *input)
{
    size_t length;
    if (capacity == 0U) return;
    if (input == NULL) input = "";
    length = strlen(input);
    if (length >= capacity) length = capacity - 1U;
    memcpy(output, input, length);
    output[length] = '\0';
}

static void append_text(char *output, size_t capacity, const char *input)
{
    size_t used;
    used = strlen(output);
    if (used + 1U >= capacity) return;
    copy_text(output + used, capacity - used, input);
}

void oc_chat_send_init(oc_chat_send *send)
{
    memset(send, 0, sizeof(*send));
    oc_chat_outbox_init(&send->outbox);
    send->send_slot = -1;
    send->abort_slot = -1;
}

int oc_chat_send_pending(const oc_chat_send *send)
{
    return oc_chat_outbox_used(&send->outbox) != 0U || send->forget_count != 0U;
}

int oc_chat_send_busy_pending(const oc_chat_send *send)
{
    return !oc_chat_outbox_parkable(&send->outbox) || send->forget_count != 0U ||
        send->send_slot >= 0;
}

oc_chat_compose_check oc_chat_send_compose_check(int need_identity, int check_restored_chat,
    int switch_pending, int gateway_missing)
{
    if (need_identity) return OC_CHAT_COMPOSE_SILENT;
    /* A selected chat is not yet the displayed chat. Keep the draft
     * rather than guessing which conversation the user meant. */
    if (check_restored_chat) return OC_CHAT_COMPOSE_KEPT_CHECK;
    if (switch_pending) return OC_CHAT_COMPOSE_KEPT_SWITCH;
    /* Keep the typed message until a Gateway is configured. */
    if (gateway_missing) return OC_CHAT_COMPOSE_NO_GATEWAY;
    return OC_CHAT_COMPOSE_OK;
}

unsigned long oc_chat_send_queue_refusal(oc_chat_outbox_result result)
{
    switch (result) {
    case OC_CHAT_OUTBOX_OK:
        return 0UL;
    case OC_CHAT_OUTBOX_SESSION_FULL:
        return MSG_QUEUE_FULL_CHAT;
    case OC_CHAT_OUTBOX_FULL:
        return MSG_QUEUE_FULL_ALL;
    case OC_CHAT_OUTBOX_TOO_LONG:
        return MSG_MESSAGE_TOO_LONG;
    case OC_CHAT_OUTBOX_INVALID:
        break;
    }
    return MSG_QUEUE_FAILED;
}

unsigned int oc_chat_send_retry_held(oc_chat_send *send, const char *session_key)
{
    unsigned int count;
    count = oc_chat_outbox_retry_held(&send->outbox, session_key);
    if (count != 0U) send->unsent_until = 0UL;
    return count;
}

static char *put_number(char *output, unsigned long value, unsigned int base)
{
    static const char digits[] = "0123456789abcdef";
    char reversed[24];
    unsigned int used;
    used = 0U;
    do {
        reversed[used++] = digits[value % base];
        value /= base;
    } while (value != 0UL);
    while (used != 0U) *output++ = reversed[--used];
    *output = '\0';
    return output;
}

void oc_chat_send_run_id(oc_chat_send *send, unsigned long ticks, unsigned long mix,
    char *output)
{
    char *end;
    /* "amiga-%lx-%lx-%lu": at most 6 + 3 * 20 + 2 bytes, within OC_CHAT_ID_CAPACITY. */
    send->run_counter++;
    memcpy(output, "amiga-", 6U);
    end = put_number(output + 6, ticks, 16U);
    *end++ = '-';
    end = put_number(end, mix, 16U);
    *end++ = '-';
    (void)put_number(end, send->run_counter, 10U);
}

int oc_chat_send_next(oc_chat_send *send, unsigned long now, unsigned int *slot)
{
    /* Released runs are forgotten first (#71): a new run would take a
     * worker place that a released one still holds. */
    if (send->forget_count != 0U) return 0;
    if (send->unsent_until != 0UL && now < send->unsent_until) return 0;
    send->unsent_until = 0UL;
    return oc_chat_outbox_next(&send->outbox, slot);
}

int oc_chat_send_begin(oc_chat_send *send, unsigned int slot, const char *run, unsigned long now)
{
    if (!oc_chat_outbox_begin_send(&send->outbox, slot, run, now)) return 0;
    send->send_slot = (int)slot;
    return 1;
}

void oc_chat_send_not_started(oc_chat_send *send, unsigned int slot, unsigned long now)
{
    send->send_slot = -1;
    (void)oc_chat_outbox_send_result(&send->outbox, slot, OC_CHAT_SEND_RESULT_UNSENT, "", now);
    send->unsent_until = now + OC_CHAT_SEND_UNSENT_RETRY_S;
}

int oc_chat_send_take(oc_chat_send *send, unsigned int *slot)
{
    if (send->send_slot < 0) return 0;
    *slot = (unsigned int)send->send_slot;
    send->send_slot = -1;
    return 1;
}

oc_chat_outbox_state oc_chat_send_finished(oc_chat_send *send, unsigned int slot,
    oc_chat_send_result result, const char *run_id, unsigned long now)
{
    (void)oc_chat_outbox_send_result(&send->outbox, slot, result, run_id, now);
    /* Nothing left the Amiga; it is tried again a little later. */
    if (result == OC_CHAT_SEND_RESULT_UNSENT)
        send->unsent_until = now + OC_CHAT_SEND_UNSENT_RETRY_S;
    return slot < OC_CHAT_OUTBOX_CAPACITY ? send->outbox.entries[slot].state : OC_CHAT_OUTBOX_FREE;
}

int oc_chat_send_link_drops(oc_chat_send *send, unsigned long drops, unsigned long now)
{
    if (drops == send->seen_link_drops) return 0;
    send->seen_link_drops = drops;
    (void)oc_chat_outbox_link_lost(&send->outbox, now);
    return 1;
}

int oc_chat_send_status(const oc_chat_send *send, const char *open_key, char *text,
    size_t capacity)
{
    unsigned int slot;
    unsigned int queued;
    const oc_chat_outbox_entry *entry;
    const char *state;
    if (capacity == 0U) return 0;
    text[0] = '\0';
    queued = oc_chat_outbox_queued(&send->outbox, open_key);
    state = NULL;
    /* Several messages may be under way (#122): what runs now speaks
     * first, then what is unclear, then what waits for the user. */
    if (oc_chat_outbox_oldest(&send->outbox, open_key, OC_CHAT_OUTBOX_SENDING, &slot) ||
        oc_chat_outbox_oldest(&send->outbox, open_key, OC_CHAT_OUTBOX_WAITING, &slot) ||
        oc_chat_outbox_oldest(&send->outbox, open_key, OC_CHAT_OUTBOX_UNCERTAIN, &slot) ||
        oc_chat_outbox_oldest(&send->outbox, open_key, OC_CHAT_OUTBOX_HELD, &slot)) {
        entry = &send->outbox.entries[slot];
        if (entry->state == OC_CHAT_OUTBOX_SENDING) {
            state = oc_text(MSG_SENDING);
        } else if (entry->state == OC_CHAT_OUTBOX_WAITING) {
            state = entry->abort_requested ? oc_text(MSG_ABORT_REQUESTED)
                : oc_text(MSG_DELIVERED_WAITING);
        } else if (entry->state == OC_CHAT_OUTBOX_HELD) {
            state = oc_text(entry->maybe_written ? MSG_UNSENT_UNCONFIRMED
                : entry->restored ? MSG_UNSENT_RESTORED_HELD : MSG_HELD);
        } else if (entry->reason == OC_CHAT_OUTBOX_REASON_NO_ACK) {
            state = oc_text(MSG_NO_ACK);
        } else if (entry->reason == OC_CHAT_OUTBOX_REASON_LINK) {
            state = oc_text(MSG_LINK_LOST);
        } else if (entry->reason == OC_CHAT_OUTBOX_REASON_NO_REPLY) {
            state = oc_text(MSG_NO_REPLY);
        } else {
            state = oc_text(MSG_ABORT_UNCONFIRMED);
        }
    }
    if (state == NULL && queued == 0U) return 0;
    copy_text(text, capacity, state != NULL ? state : "");
    if (queued != 0U) {
        char count[80];
        char number[12];
        if (state != NULL) append_text(text, capacity, "; ");
        if (queued == 1U) copy_text(count, sizeof(count), oc_text(MSG_QUEUED_ONE));
        else (void)oc_text_format(count, sizeof(count), MSG_QUEUED_MANY,
            oc_text_number(number, (unsigned long)queued), NULL);
        append_text(text, capacity, count);
    }
    return 1;
}

oc_chat_abort_action oc_chat_send_abort_plan(const oc_chat_send *send,
    const oc_chat_abort_input *input, unsigned int *slot)
{
    unsigned int own;
    /* The reply that runs: the oldest acknowledged run. A second press
     * while its abort is under way does not reach for the next one. */
    if (oc_chat_outbox_oldest(&send->outbox, input->open_key, OC_CHAT_OUTBOX_WAITING, &own)) {
        if (slot != NULL) *slot = own;
        return send->outbox.entries[own].abort_requested == 0
            ? OC_CHAT_ABORT_REPLY : OC_CHAT_ABORT_OWN_NOTHING;
    }
    if (oc_chat_outbox_oldest(&send->outbox, input->open_key, OC_CHAT_OUTBOX_SENDING, &own)) {
        if (slot != NULL) *slot = own;
        /* Only the message the running SEND carries can be stopped. */
        return input->command_active && send->send_slot == (int)own
            ? OC_CHAT_ABORT_SENDING : OC_CHAT_ABORT_OWN_NOTHING;
    }
    if (oc_chat_outbox_oldest(&send->outbox, input->open_key, OC_CHAT_OUTBOX_UNCERTAIN, &own)) {
        if (slot != NULL) *slot = own;
        return OC_CHAT_ABORT_RELEASE;
    }
    /* QUEUED and HELD messages are not running: Abbrechen leaves them
     * (and the draft) alone and stops whatever command runs (#122). */
    if (input->session_running) {
        /* Only the running command ends; the connection stays for the
         * next one. Another chat's send is not this chat's to cancel. */
        return input->command_active && !input->command_is_send_or_abort
            ? OC_CHAT_ABORT_COMMAND : OC_CHAT_ABORT_NONE;
    }
    return input->busy ? OC_CHAT_ABORT_WORKER : OC_CHAT_ABORT_NONE;
}

/* Length without trailing line breaks (the editor may add or drop one). */
static size_t without_line_ends(const char *text)
{
    size_t length;
    length = strlen(text);
    while (length > 0U && (text[length - 1U] == '\n' || text[length - 1U] == '\r')) length--;
    return length;
}

oc_chat_held_outcome oc_chat_send_held_admit(const char *composer)
{
    if (composer == NULL) return OC_CHAT_HELD_KEPT_ERROR;
    return without_line_ends(composer) == 0U ? OC_CHAT_HELD_RETURNED : OC_CHAT_HELD_KEPT_INPUT;
}

oc_chat_held_outcome oc_chat_send_held_verify(const char *expected, const char *composer)
{
    size_t length;
    if (expected == NULL || composer == NULL) return OC_CHAT_HELD_KEPT_ERROR;
    length = without_line_ends(expected);
    if (without_line_ends(composer) != length || memcmp(expected, composer, length) != 0)
        return OC_CHAT_HELD_KEPT_ERROR;
    return OC_CHAT_HELD_RETURNED;
}

unsigned long oc_chat_send_held_text(oc_chat_held_outcome outcome)
{
    switch (outcome) {
    case OC_CHAT_HELD_RETURNED:
        return MSG_UNSENT_RETURNED;
    case OC_CHAT_HELD_KEPT_INPUT:
        return MSG_UNSENT_KEPT_INPUT;
    case OC_CHAT_HELD_KEPT_ERROR:
        break;
    }
    return MSG_UNSENT_KEPT_ERROR;
}

int oc_chat_send_own_running(const oc_chat_send *send, const char *open_key)
{
    return oc_chat_outbox_oldest(&send->outbox, open_key, OC_CHAT_OUTBOX_WAITING, NULL) ||
        oc_chat_outbox_oldest(&send->outbox, open_key, OC_CHAT_OUTBOX_SENDING, NULL) ||
        oc_chat_outbox_oldest(&send->outbox, open_key, OC_CHAT_OUTBOX_UNCERTAIN, NULL);
}

int oc_chat_send_refresh_now(const oc_chat_send *send, const char *session_key)
{
    return !oc_chat_outbox_oldest(&send->outbox, session_key, OC_CHAT_OUTBOX_WAITING, NULL) &&
        !oc_chat_outbox_oldest(&send->outbox, session_key, OC_CHAT_OUTBOX_SENDING, NULL);
}

int oc_chat_send_unsent_pick(const oc_chat_send *send, const char *open_key, unsigned int *slot)
{
    return oc_chat_outbox_oldest(&send->outbox, open_key, OC_CHAT_OUTBOX_HELD, slot);
}

int oc_chat_send_held_take(oc_chat_send *send, unsigned int slot, oc_chat_held_outcome outcome)
{
    if (outcome != OC_CHAT_HELD_RETURNED || slot >= OC_CHAT_OUTBOX_CAPACITY ||
            send->outbox.entries[slot].state != OC_CHAT_OUTBOX_HELD)
        return 0;
    return oc_chat_outbox_discard(&send->outbox, slot);
}

void oc_chat_send_request_abort(oc_chat_send *send, unsigned int slot)
{
    oc_chat_outbox_abort_requested(&send->outbox, slot);
}

/* Place of key + run in the forget queue, or -1. */
static int forget_find(const oc_chat_send *send, const char *key, const char *run)
{
    unsigned int i;
    for (i = 0U; i < send->forget_count; i++)
        if (strcmp(send->forget_key[i], key) == 0 && strcmp(send->forget_run[i], run) == 0)
            return (int)i;
    return -1;
}

/* Adds key + run at the end (front: first in line again); 0 when full. */
static int forget_put(oc_chat_send *send, const char *key, const char *run, int front)
{
    unsigned int i;
    if (forget_find(send, key, run) >= 0) return 1;
    if (send->forget_count >= OC_CHAT_OUTBOX_CAPACITY) return 0;
    i = send->forget_count;
    if (front) {
        for (; i != 0U; i--) {
            memcpy(send->forget_key[i], send->forget_key[i - 1U], OC_CHAT_SESSION_CAPACITY);
            memcpy(send->forget_run[i], send->forget_run[i - 1U], OC_CHAT_ID_CAPACITY);
        }
    }
    copy_text(send->forget_key[i], OC_CHAT_SESSION_CAPACITY, key);
    copy_text(send->forget_run[i], OC_CHAT_ID_CAPACITY, run);
    send->forget_count++;
    return 1;
}

int oc_chat_send_release(oc_chat_send *send, const char *session_key)
{
    char run[OC_CHAT_ID_CAPACITY];
    char key[OC_CHAT_SESSION_CAPACITY];
    unsigned int slot;
    /* The key may be the entry's own text, which the release clears. */
    copy_text(key, sizeof(key), session_key);
    if (!oc_chat_outbox_oldest(&send->outbox, key, OC_CHAT_OUTBOX_UNCERTAIN, &slot)) return 0;
    copy_text(run, sizeof(run), send->outbox.entries[slot].run_id);
    /* No room to remember its forget: the message stays unclear rather
     * than keep a worker place nobody frees (#71). Unreachable while no
     * SEND starts before the forgets are out (oc_chat_send_next). */
    if (run[0] != '\0' && forget_find(send, key, run) < 0 &&
            send->forget_count >= OC_CHAT_OUTBOX_CAPACITY)
        return 0;
    if (!oc_chat_outbox_release(&send->outbox, key, run, sizeof(run))) return 0;
    if (run[0] != '\0') (void)forget_put(send, key, run, 0);
    return 1;
}

int oc_chat_send_next_abort(oc_chat_send *send, oc_chat_abort_request *request)
{
    unsigned int i;
    if (send->forget_count != 0U) {
        /* Oldest first; the rest moves up. */
        copy_text(request->session_key, sizeof(request->session_key), send->forget_key[0]);
        copy_text(request->run_id, sizeof(request->run_id), send->forget_run[0]);
        send->forget_count--;
        for (i = 0U; i < send->forget_count; i++) {
            memcpy(send->forget_key[i], send->forget_key[i + 1U], OC_CHAT_SESSION_CAPACITY);
            memcpy(send->forget_run[i], send->forget_run[i + 1U], OC_CHAT_ID_CAPACITY);
        }
        request->forget = 1;
        request->slot = -1;
        send->abort_slot = -1;
        return 1;
    }
    for (i = 0U; i < OC_CHAT_OUTBOX_CAPACITY; i++) {
        oc_chat_outbox_entry *entry;
        entry = &send->outbox.entries[i];
        if (entry->state != OC_CHAT_OUTBOX_WAITING || entry->abort_requested != 1) continue;
        copy_text(request->session_key, sizeof(request->session_key), entry->session_key);
        copy_text(request->run_id, sizeof(request->run_id), entry->run_id);
        request->forget = 0;
        request->slot = (int)i;
        entry->abort_requested = 2;
        send->abort_slot = (int)i;
        return 1;
    }
    return 0;
}

void oc_chat_send_abort_not_started(oc_chat_send *send, const oc_chat_abort_request *request)
{
    /* The worker never saw this forget (it drops the run only as the
     * ABORT starts): first in line again. The place it was taken from is
     * still free, so this cannot fail. */
    if (request->forget) (void)forget_put(send, request->session_key, request->run_id, 1);
    if (request->slot >= 0 && request->slot < (int)OC_CHAT_OUTBOX_CAPACITY)
        send->outbox.entries[request->slot].abort_requested = 1;
    send->abort_slot = -1;
}

void oc_chat_send_abort_finished(oc_chat_send *send, int delivered)
{
    oc_chat_outbox_entry *entry;
    if (send->abort_slot < 0) return;
    entry = &send->outbox.entries[send->abort_slot];
    /* Not delivered: Abbrechen may be pressed again. */
    if (!delivered && entry->state == OC_CHAT_OUTBOX_WAITING) entry->abort_requested = 0;
    send->abort_slot = -1;
}
