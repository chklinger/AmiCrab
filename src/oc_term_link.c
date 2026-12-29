#include <string.h>

#include "openclaw/oc_term_link.h"

/* Requests in flight per window before more input waits. */
#define INPUTS_IN_FLIGHT 4U

void oc_term_link_init(oc_term_link *link)
{
    if (link == NULL) return;
    memset(link, 0, sizeof(*link));
    link->next_number = 1UL;
}

static void copy_text(char *output, size_t capacity, const char *text)
{
    size_t n = strlen(text);
    if (n >= capacity) n = capacity - 1U;
    memcpy(output, text, n);
    output[n] = '\0';
}

static void make_id(unsigned long number, char *id)
{
    char digits[12];
    unsigned int count = 0U;
    size_t n = 0U;
    id[n++] = 't';
    do {
        digits[count++] = (char)('0' + number % 10UL);
        number /= 10UL;
    } while (number != 0UL && count < sizeof(digits));
    while (count > 0U) id[n++] = digits[--count];
    id[n] = '\0';
}

static int parse_id(const char *id, unsigned long *number)
{
    unsigned long v = 0UL;
    const char *p;
    if (id == NULL || id[0] != 't' || id[1] == '\0') return 0;
    for (p = id + 1; *p != '\0'; p++) {
        if (*p < '0' || *p > '9') return 0;
        v = v * 10UL + (unsigned long)(*p - '0');
        if (v > 0x7FFFFFFFUL) return 0;
    }
    *number = v;
    return 1;
}

static oc_term_pending *free_pending(oc_term_link *link)
{
    unsigned int i;
    for (i = 0U; i < OC_TERM_PENDING; i++)
        if (link->pending[i].kind == OC_TERM_PENDING_FREE) return &link->pending[i];
    return NULL;
}

static oc_term_pending *claim(oc_term_link *link, oc_term_pending_kind kind, unsigned int slot,
    unsigned long generation, char *id)
{
    oc_term_pending *entry = free_pending(link);
    if (entry == NULL) return NULL;
    entry->kind = kind;
    entry->number = link->next_number++;
    if (link->next_number > 0x7FFFFFFFUL) link->next_number = 1UL;
    entry->slot = slot;
    entry->generation = generation;
    entry->sent_at = link->now;
    make_id(entry->number, id);
    return entry;
}

/* A session the Gateway opened that no window uses goes to the close
 * queue; with the queue full the connection must go (never a PTY left
 * running unnoticed). */
static void queue_close(oc_term_link *link, const char *session_id)
{
    if (session_id == NULL || session_id[0] == '\0') return;
    if (link->close_count >= OC_TERM_CLOSE_QUEUE) {
        link->close_overflow = 1;
        return;
    }
    copy_text(link->close_queue[link->close_count], OC_TERM_SESSION_ID_CAPACITY, session_id);
    link->close_count++;
}

/* A UTF-8 sequence is never split between two requests. */
static size_t utf8_boundary(const unsigned char *data, size_t length)
{
    size_t end = length;
    size_t back = 0U;
    if (length == 0U) return 0U;
    while (end > 0U && back < 3U && (data[end - 1U] & 0xC0U) == 0x80U) {
        end--;
        back++;
    }
    if (end > 0U && data[end - 1U] >= 0xC0U) {
        unsigned char lead = data[end - 1U];
        size_t need = lead >= 0xF0U ? 4U : lead >= 0xE0U ? 3U : 2U;
        if (back + 1U < need) return end - 1U;
    }
    return length;
}

size_t oc_term_link_next(oc_term_link *link, const oc_term_want want[OC_TERM_SLOTS],
    const unsigned char *const input[OC_TERM_SLOTS], const size_t input_length[OC_TERM_SLOTS],
    size_t input_taken[OC_TERM_SLOTS], char *output, size_t capacity)
{
    char id[OC_TERM_ID_CAPACITY];
    unsigned int s;
    size_t length;
    oc_term_pending *entry;
    if (link == NULL || want == NULL || output == NULL) return 0U;
    if (input_taken != NULL)
        for (s = 0U; s < OC_TERM_SLOTS; s++) input_taken[s] = 0U;
    /* 1. Orphans: sessions whose window was gone before they opened. */
    if (link->close_count > 0U) {
        entry = claim(link, OC_TERM_PENDING_CLOSE, OC_TERM_SLOTS, 0UL, id);
        if (entry == NULL) return 0U;
        length = oc_term_build_close(output, capacity, id, link->close_queue[link->close_count - 1U]);
        if (length == 0U) {
            entry->kind = OC_TERM_PENDING_FREE;
            return 0U;
        }
        link->close_count--;
        link->closes_sent++;
        link->orphans_closed++;
        return length;
    }
    /* 2. Sessions no window wants any more. */
    for (s = 0U; s < OC_TERM_SLOTS; s++) {
        oc_term_session *session = &link->sessions[s];
        int wanted = want[s].in_use && want[s].generation == session->generation;
        if (session->state == OC_TERM_SESSION_OPENING && !wanted) {
            /* Its answer will find no window and is closed then. */
            session->state = OC_TERM_SESSION_NONE;
        } else if (session->state == OC_TERM_SESSION_OPEN && !wanted) {
            entry = claim(link, OC_TERM_PENDING_CLOSE, s, session->generation, id);
            if (entry == NULL) return 0U;
            length = oc_term_build_close(output, capacity, id, session->session_id);
            if (length == 0U) {
                entry->kind = OC_TERM_PENDING_FREE;
                return 0U;
            }
            session->state = OC_TERM_SESSION_NONE;
            session->session_id[0] = '\0';
            session->inputs_in_flight = 0U;
            session->resize_in_flight = 0;
            link->closes_sent++;
            return length;
        }
    }
    /* 3. New windows. */
    for (s = 0U; s < OC_TERM_SLOTS; s++) {
        oc_term_session *session = &link->sessions[s];
        if (!want[s].in_use || want[s].generation == session->generation || want[s].generation == 0UL)
            continue;
        if (session->state != OC_TERM_SESSION_NONE && session->state != OC_TERM_SESSION_DONE) continue;
        entry = claim(link, OC_TERM_PENDING_OPEN, s, want[s].generation, id);
        if (entry == NULL) return 0U;
        length = oc_term_build_open(output, capacity, id, want[s].agent_id, want[s].cols, want[s].rows);
        if (length == 0U) {
            entry->kind = OC_TERM_PENDING_FREE;
            return 0U;
        }
        session->state = OC_TERM_SESSION_OPENING;
        session->generation = want[s].generation;
        session->session_id[0] = '\0';
        session->cols_sent = want[s].cols;
        session->rows_sent = want[s].rows;
        session->inputs_in_flight = 0U;
        session->resize_in_flight = 0;
        copy_text(session->agent_id, sizeof(session->agent_id), want[s].agent_id);
        link->opens_sent++;
        return length;
    }
    /* 4. Sizes. */
    for (s = 0U; s < OC_TERM_SLOTS; s++) {
        oc_term_session *session = &link->sessions[s];
        if (session->state != OC_TERM_SESSION_OPEN || !want[s].in_use ||
            want[s].generation != session->generation)
            continue;
        if (want[s].cols == session->cols_sent && want[s].rows == session->rows_sent) continue;
        /* One at a time: the latest size follows the answer. */
        if (session->resize_in_flight) continue;
        entry = claim(link, OC_TERM_PENDING_RESIZE, s, session->generation, id);
        if (entry == NULL) return 0U;
        length = oc_term_build_resize(output, capacity, id, session->session_id, want[s].cols, want[s].rows);
        if (length == 0U) {
            entry->kind = OC_TERM_PENDING_FREE;
            return 0U;
        }
        session->cols_sent = want[s].cols;
        session->rows_sent = want[s].rows;
        session->resize_in_flight = 1;
        link->resizes_sent++;
        return length;
    }
    /* 5. Input. */
    if (input == NULL || input_length == NULL || input_taken == NULL) return 0U;
    for (s = 0U; s < OC_TERM_SLOTS; s++) {
        oc_term_session *session = &link->sessions[s];
        size_t take;
        if (session->state != OC_TERM_SESSION_OPEN || !want[s].in_use ||
            want[s].generation != session->generation || input[s] == NULL || input_length[s] == 0U ||
            session->inputs_in_flight >= INPUTS_IN_FLIGHT)
            continue;
        take = input_length[s] > OC_TERM_INPUT_CHUNK ? OC_TERM_INPUT_CHUNK : input_length[s];
        if (take < input_length[s]) take = utf8_boundary(input[s], take);
        if (take == 0U) take = input_length[s] < 4U ? input_length[s] : 4U;
        entry = claim(link, OC_TERM_PENDING_INPUT, s, session->generation, id);
        if (entry == NULL) return 0U;
        length = oc_term_build_input(output, capacity, id, session->session_id, input[s], take);
        if (length == 0U) {
            entry->kind = OC_TERM_PENDING_FREE;
            return 0U;
        }
        session->inputs_in_flight++;
        input_taken[s] = take;
        link->inputs_sent++;
        link->input_bytes_sent += (unsigned long)take;
        return length;
    }
    return 0U;
}

static void clear_event(oc_term_event *event)
{
    memset(event, 0, sizeof(*event));
}

static int slot_of_session(const oc_term_link *link, const char *session_id, int opening_too)
{
    unsigned int s;
    if (session_id == NULL || session_id[0] == '\0') return -1;
    for (s = 0U; s < OC_TERM_SLOTS; s++) {
        const oc_term_session *session = &link->sessions[s];
        if ((session->state == OC_TERM_SESSION_OPEN ||
                (opening_too && session->state == OC_TERM_SESSION_OPENING)) &&
            strcmp(session->session_id, session_id) == 0)
            return (int)s;
    }
    return -1;
}

static int same_agent(const char *left, const char *right)
{
    size_t i;
    for (i = 0U; left[i] != '\0' || right[i] != '\0'; i++) {
        char a = left[i] >= 'A' && left[i] <= 'Z' ? (char)(left[i] - 'A' + 'a') : left[i];
        char b = right[i] >= 'A' && right[i] <= 'Z' ? (char)(right[i] - 'A' + 'a') : right[i];
        if (a != b) return 0;
    }
    return 1;
}

int oc_term_link_handle(oc_term_link *link, const char *message, const oc_term_frame *frame,
    oc_term_event *event)
{
    unsigned long number;
    unsigned int i;
    int slot;
    if (link == NULL || frame == NULL || event == NULL) return 0;
    clear_event(event);
    if (frame->kind == OC_TERM_FRAME_RESPONSE) {
        oc_term_pending *entry = NULL;
        oc_term_pending copy;
        if (!parse_id(frame->id, &number)) return 0;
        for (i = 0U; i < OC_TERM_PENDING; i++)
            if (link->pending[i].kind != OC_TERM_PENDING_FREE && link->pending[i].number == number) {
                entry = &link->pending[i];
                break;
            }
        if (entry == NULL) return 0;
        copy = *entry;
        entry->kind = OC_TERM_PENDING_FREE;
        if (copy.kind == OC_TERM_PENDING_OPEN) {
            oc_term_session *session = &link->sessions[copy.slot];
            int current = session->state == OC_TERM_SESSION_OPENING && session->generation == copy.generation;
            if (!current) {
                if (frame->ok) queue_close(link, frame->session_id);
                return 0;
            }
            event->slot = copy.slot;
            event->generation = copy.generation;
            if (frame->ok && frame->session_id[0] != '\0' && session->agent_id[0] != '\0' &&
                frame->agent_id[0] != '\0' && !same_agent(session->agent_id, frame->agent_id)) {
                /* Not the chat's agent: close it, never use it. */
                session->state = OC_TERM_SESSION_DONE;
                queue_close(link, frame->session_id);
                event->kind = OC_TERM_EVENT_REFUSED;
                copy_text(event->code, sizeof(event->code), OC_TERM_CODE_WRONG_AGENT);
                copy_text(event->agent_id, sizeof(event->agent_id), frame->agent_id);
            } else if (frame->ok && frame->session_id[0] != '\0') {
                session->state = OC_TERM_SESSION_OPEN;
                copy_text(session->session_id, sizeof(session->session_id), frame->session_id);
                event->kind = OC_TERM_EVENT_OPENED;
                copy_text(event->shell, sizeof(event->shell), frame->shell);
                copy_text(event->agent_id, sizeof(event->agent_id), frame->agent_id);
            } else {
                session->state = OC_TERM_SESSION_DONE;
                event->kind = OC_TERM_EVENT_REFUSED;
                copy_text(event->code, sizeof(event->code), frame->error_code);
                copy_text(event->detail, sizeof(event->detail), frame->detail_code);
                copy_text(event->message, sizeof(event->message), frame->error_message);
            }
            return 1;
        }
        if (copy.kind == OC_TERM_PENDING_INPUT && copy.slot < OC_TERM_SLOTS) {
            oc_term_session *session = &link->sessions[copy.slot];
            int current = session->generation == copy.generation;
            if (current && session->inputs_in_flight > 0U) session->inputs_in_flight--;
            if (!frame->ok) {
                link->inputs_failed++;
                /* Typed bytes were lost: the session ends here and its PTY
                 * is closed, never fed on with a gap in the input. */
                if (current && session->state == OC_TERM_SESSION_OPEN) {
                    queue_close(link, session->session_id);
                    session->state = OC_TERM_SESSION_DONE;
                    session->session_id[0] = '\0';
                    session->inputs_in_flight = 0U;
                    session->resize_in_flight = 0;
                    event->kind = OC_TERM_EVENT_FAILED;
                    event->slot = copy.slot;
                    event->generation = copy.generation;
                    copy_text(event->code, sizeof(event->code), frame->error_code);
                    copy_text(event->detail, sizeof(event->detail), frame->detail_code);
                    copy_text(event->message, sizeof(event->message), frame->error_message);
                    return 1;
                }
            }
            return 0;
        }
        if (copy.kind == OC_TERM_PENDING_RESIZE && copy.slot < OC_TERM_SLOTS) {
            oc_term_session *session = &link->sessions[copy.slot];
            if (session->generation == copy.generation) session->resize_in_flight = 0;
            /* The PTY keeps its size; the answer is counted, not dropped. */
            if (!frame->ok) link->resizes_failed++;
        }
        return 0;
    }
    if (frame->kind == OC_TERM_FRAME_DATA) {
        slot = slot_of_session(link, frame->session_id, 0);
        if (slot < 0 || message == NULL) return 0;
        event->kind = OC_TERM_EVENT_DATA;
        event->slot = (unsigned int)slot;
        event->generation = link->sessions[slot].generation;
        event->data = (const unsigned char *)message + frame->data_start;
        event->length = frame->data_length;
        return 1;
    }
    if (frame->kind == OC_TERM_FRAME_EXIT) {
        slot = slot_of_session(link, frame->session_id, 0);
        if (slot < 0) return 0;
        link->sessions[slot].state = OC_TERM_SESSION_DONE;
        link->sessions[slot].inputs_in_flight = 0U;
        link->sessions[slot].resize_in_flight = 0;
        event->kind = OC_TERM_EVENT_EXITED;
        event->slot = (unsigned int)slot;
        event->generation = link->sessions[slot].generation;
        event->exit_code = frame->exit_code;
        event->has_exit_code = frame->has_exit_code;
        copy_text(event->reason, sizeof(event->reason), frame->reason);
        copy_text(event->message, sizeof(event->message), frame->error_message);
        return 1;
    }
    return 0;
}

int oc_term_link_lost(oc_term_link *link, oc_term_event *event)
{
    unsigned int s;
    if (link == NULL || event == NULL) return 0;
    clear_event(event);
    for (s = 0U; s < OC_TERM_SLOTS; s++) {
        oc_term_session *session = &link->sessions[s];
        if (session->state == OC_TERM_SESSION_OPENING || session->state == OC_TERM_SESSION_OPEN) {
            session->state = OC_TERM_SESSION_DONE;
            session->inputs_in_flight = 0U;
            session->resize_in_flight = 0;
            event->kind = OC_TERM_EVENT_LOST;
            event->slot = s;
            event->generation = session->generation;
            return 1;
        }
    }
    memset(link->pending, 0, sizeof(link->pending));
    link->close_count = 0U;
    link->close_overflow = 0;
    for (s = 0U; s < OC_TERM_SLOTS; s++) {
        link->sessions[s].session_id[0] = '\0';
        link->sessions[s].inputs_in_flight = 0U;
        link->sessions[s].resize_in_flight = 0;
    }
    return 0;
}

int oc_term_link_open(const oc_term_link *link, unsigned int slot, unsigned long generation)
{
    return link != NULL && slot < OC_TERM_SLOTS && link->sessions[slot].state == OC_TERM_SESSION_OPEN &&
        link->sessions[slot].generation == generation;
}

int oc_term_link_busy(const oc_term_link *link)
{
    unsigned int s;
    if (link == NULL) return 0;
    if (link->close_count > 0U) return 1;
    for (s = 0U; s < OC_TERM_SLOTS; s++)
        if (link->sessions[s].state == OC_TERM_SESSION_OPENING || link->sessions[s].state == OC_TERM_SESSION_OPEN)
            return 1;
    for (s = 0U; s < OC_TERM_PENDING; s++)
        if (link->pending[s].kind == OC_TERM_PENDING_CLOSE) return 1;
    return 0;
}

void oc_term_clock_init(oc_term_clock *clock, unsigned long elapsed)
{
    if (clock == NULL) return;
    clock->started = 0;
    clock->paused = 0;
    clock->last = 0UL;
    clock->elapsed = elapsed;
}

unsigned long oc_term_clock_read(oc_term_clock *clock, unsigned long raw, unsigned long max_step)
{
    unsigned long step;
    if (clock == NULL) return 0UL;
    if (!clock->started) {
        clock->started = 1;
        clock->last = raw;
        return clock->elapsed;
    }
    /* Modular: a raw value that wrapped is a small step forward; one in
     * the upper half of the range is a clock set back. */
    step = (raw - clock->last) & 0xFFFFFFFFUL;
    clock->last = raw;
    if (step >= 0x80000000UL) step = 0UL;
    if (step > max_step) step = max_step;
    if (!clock->paused) clock->elapsed += step;
    return clock->elapsed;
}

void oc_term_clock_pause(oc_term_clock *clock, int paused)
{
    if (clock != NULL) clock->paused = paused != 0;
}

oc_term_wait_step oc_term_wait_check(unsigned long now, unsigned long asked, unsigned long quiet,
    unsigned long answer_timeout_s, unsigned long keepalive_s, int ping_out)
{
    if (answer_timeout_s != 0UL && now - asked > answer_timeout_s) return OC_TERM_WAIT_GIVE_UP;
    if (now - quiet > keepalive_s) return ping_out ? OC_TERM_WAIT_GIVE_UP : OC_TERM_WAIT_PING;
    return OC_TERM_WAIT_GO_ON;
}

void oc_term_link_clock(oc_term_link *link, unsigned long now)
{
    if (link != NULL) link->now = now;
}

int oc_term_link_overdue(const oc_term_link *link, unsigned long now, unsigned long limit)
{
    unsigned int i;
    if (link == NULL) return 0;
    for (i = 0U; i < OC_TERM_PENDING; i++)
        if (link->pending[i].kind != OC_TERM_PENDING_FREE && now - link->pending[i].sent_at > limit)
            return 1;
    return 0;
}

int oc_term_link_failed(const oc_term_link *link)
{
    return link != NULL && link->close_overflow;
}

static int text_is(const char *text, const char *expected)
{
    return text != NULL && strcmp(text, expected) == 0;
}

/* The message is `fixed` itself or `fixed` followed by "; <hint>". */
static int message_is(const char *message, const char *fixed)
{
    size_t length;
    if (message == NULL) return 0;
    length = strlen(fixed);
    if (strncmp(message, fixed, length) != 0) return 0;
    return message[length] == '\0' || (message[length] == ';' && message[length + 1U] == ' ');
}

oc_term_refusal oc_term_link_refusal(const char *code, const char *detail, const char *message)
{
    if (text_is(code, OC_TERM_CODE_WRONG_AGENT)) return OC_TERM_REFUSAL_WRONG_AGENT;
    if (text_is(code, OC_TERM_CODE_AGENT_SELECTION) || text_is(detail, OC_TERM_CODE_AGENT_SELECTION))
        return OC_TERM_REFUSAL_OWNER_REQUIRED;
    if (text_is(code, "UNAVAILABLE") && message_is(message, "terminal is disabled"))
        return OC_TERM_REFUSAL_DISABLED;
    if (text_is(code, "INVALID_REQUEST") && message != NULL &&
            strstr(message, "this operation has no explicit owner") != NULL)
        return OC_TERM_REFUSAL_OWNER_REQUIRED;
    return OC_TERM_REFUSAL_OTHER;
}
