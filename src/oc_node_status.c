#include <string.h>

#include "openclaw/oc_node_status.h"
#include "openclaw/oc_text.h"

void oc_node_snapshot_absent(oc_node_status_snapshot *snapshot)
{
    if (snapshot == NULL) return;
    memset(snapshot, 0, sizeof(*snapshot));
    snapshot->state = OC_NODE_STATE_ABSENT;
}

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

int oc_node_endpoint_matches(const oc_node_status_snapshot *snapshot, const oc_node_expected *expected)
{
    const char *a;
    const char *b;
    if (snapshot == NULL || expected == NULL || expected->host == NULL) return 0;
    if (snapshot->port != expected->port || (snapshot->secure != 0) != (expected->secure != 0)) return 0;
    a = snapshot->host;
    b = expected->host;
    while (*a != '\0' && *b != '\0' && lower((unsigned char)*a) == lower((unsigned char)*b)) {
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0' && snapshot->host[0] != '\0';
}

void oc_node_control_init(oc_node_control *control)
{
    if (control == NULL) return;
    memset(control, 0, sizeof(*control));
    control->phase = OC_NODE_PHASE_IDLE;
}

static oc_node_view make_view(oc_node_led_color color, int blink, oc_node_reason reason)
{
    oc_node_view view;
    view.color = color;
    view.blink = blink;
    view.reason = reason;
    return view;
}

/* Results survive only while the node stays in the state that produced them. */
static int result_applies(const oc_node_control *control, const oc_node_status_snapshot *snapshot)
{
    return control->has_result && control->phase == OC_NODE_PHASE_IDLE &&
        (control->result_state_valid ? (int)snapshot->state == control->result_state : 1);
}

oc_node_view oc_node_view_for(
    const oc_node_control *control,
    const oc_node_status_snapshot *snapshot,
    const oc_node_expected *expected)
{
    oc_node_status_snapshot absent;
    if (snapshot == NULL) {
        oc_node_snapshot_absent(&absent);
        snapshot = &absent;
    }
    if (control != NULL) {
        if (control->phase == OC_NODE_PHASE_STOPPING)
            return make_view(OC_NODE_LED_YELLOW, 1, OC_NODE_REASON_STOPPING);
        if (control->phase == OC_NODE_PHASE_RESTART_STOPPING)
            return make_view(OC_NODE_LED_YELLOW, 1, OC_NODE_REASON_RESTARTING);
        if (control->phase == OC_NODE_PHASE_STARTING)
            return make_view(OC_NODE_LED_YELLOW, 1, OC_NODE_REASON_STARTING);
    }
    switch (snapshot->state) {
    case OC_NODE_STATE_ONLINE:
        /* Green only for an authenticated session to the expected Gateway. */
        if (oc_node_endpoint_matches(snapshot, expected))
            return make_view(OC_NODE_LED_GREEN, 0, control != NULL && result_applies(control, snapshot)
                ? control->result : OC_NODE_REASON_ONLINE);
        return make_view(OC_NODE_LED_RED, 0, control != NULL && result_applies(control, snapshot)
            ? control->result : OC_NODE_REASON_OTHER_GATEWAY);
    case OC_NODE_STATE_STARTING:
        return make_view(OC_NODE_LED_YELLOW, 1, OC_NODE_REASON_STARTING);
    case OC_NODE_STATE_CONNECTING:
        return make_view(OC_NODE_LED_YELLOW, 1, OC_NODE_REASON_CONNECTING);
    case OC_NODE_STATE_STOPPING:
        return make_view(OC_NODE_LED_YELLOW, 1, OC_NODE_REASON_STOPPING);
    case OC_NODE_STATE_OFFLINE:
        if (control != NULL && result_applies(control, snapshot))
            return make_view(OC_NODE_LED_RED, 0, control->result);
        if (snapshot->last_end == OC_NODE_END_REJECTED || snapshot->last_end == OC_NODE_END_CREDENTIALS)
            return make_view(OC_NODE_LED_RED, 0, OC_NODE_REASON_REJECTED);
        return make_view(OC_NODE_LED_RED, 0, OC_NODE_REASON_OFFLINE);
    case OC_NODE_STATE_UNKNOWN:
        if (control != NULL && result_applies(control, snapshot))
            return make_view(OC_NODE_LED_RED, 0, control->result);
        return make_view(OC_NODE_LED_RED, 0, OC_NODE_REASON_UNKNOWN);
    case OC_NODE_STATE_ABSENT:
    default:
        if (control != NULL && result_applies(control, snapshot))
            return make_view(OC_NODE_LED_RED, 0, control->result);
        return make_view(OC_NODE_LED_RED, 0, OC_NODE_REASON_ABSENT);
    }
}

static void set_result(oc_node_control *control, oc_node_reason reason, const oc_node_status_snapshot *snapshot)
{
    control->has_result = 1;
    control->result = reason;
    control->result_state_valid = snapshot != NULL;
    control->result_state = snapshot != NULL ? (int)snapshot->state : 0;
}

static void enter(oc_node_control *control, oc_node_phase phase, unsigned long now)
{
    control->phase = phase;
    control->phase_started = now;
    control->seen_present = 0;
    control->seen_connecting = 0;
    control->has_result = 0;
}

oc_node_action oc_node_control_click(
    oc_node_control *control,
    const oc_node_status_snapshot *snapshot,
    const oc_node_expected *expected,
    int programs_ok,
    unsigned long now)
{
    oc_node_view view;
    if (control == NULL || snapshot == NULL) return OC_NODE_ACTION_NONE;
    view = oc_node_view_for(control, snapshot, expected);
    /* A transition is running (ours or the node's own login): no action. */
    if (control->phase != OC_NODE_PHASE_IDLE || view.color == OC_NODE_LED_YELLOW)
        return OC_NODE_ACTION_NONE;
    if (!programs_ok) {
        set_result(control, OC_NODE_REASON_PROGRAM_MISSING, snapshot);
        return OC_NODE_ACTION_NONE;
    }
    if (view.color == OC_NODE_LED_GREEN) {
        /* A clean stop; nothing starts the node again by itself. */
        enter(control, OC_NODE_PHASE_STOPPING, now);
        control->stops++;
        return OC_NODE_ACTION_STOP;
    }
    if (snapshot->state == OC_NODE_STATE_ABSENT) {
        enter(control, OC_NODE_PHASE_STARTING, now);
        control->start_generation = snapshot->generation;
        control->starts++;
        return OC_NODE_ACTION_START;
    }
    /* Running but not usefully connected: stop it cleanly, then start. */
    enter(control, OC_NODE_PHASE_RESTART_STOPPING, now);
    control->stops++;
    return OC_NODE_ACTION_STOP;
}

void oc_node_control_launch_failed(oc_node_control *control)
{
    if (control == NULL) return;
    control->phase = OC_NODE_PHASE_IDLE;
    control->has_result = 1;
    control->result = OC_NODE_REASON_LAUNCH_FAILED;
    control->result_state_valid = 0;
}

unsigned long oc_node_clock_seconds(unsigned long days, unsigned long minute, unsigned long tick)
{
    return (days * 86400UL + minute * 60UL + tick / 50UL) & 0xFFFFFFFFUL;
}

oc_node_action oc_node_control_tick(
    oc_node_control *control,
    const oc_node_status_snapshot *snapshot,
    unsigned long now)
{
    unsigned long elapsed;
    if (control == NULL || snapshot == NULL) return OC_NODE_ACTION_NONE;
    /* (#113) Clock set back: count the phase's time again from here,
     * instead of standing still until the clock has caught up. */
    if (now < control->phase_started) control->phase_started = now;
    elapsed = now - control->phase_started;
    switch (control->phase) {
    case OC_NODE_PHASE_STOPPING:
    case OC_NODE_PHASE_RESTART_STOPPING:
        if (snapshot->state == OC_NODE_STATE_ABSENT) {
            if (control->phase == OC_NODE_PHASE_RESTART_STOPPING) {
                enter(control, OC_NODE_PHASE_STARTING, now);
                control->start_generation = snapshot->generation;
                control->starts++;
                return OC_NODE_ACTION_START;
            }
            control->phase = OC_NODE_PHASE_IDLE;
            set_result(control, OC_NODE_REASON_STOPPED, snapshot);
        } else if (elapsed > OC_NODE_STOP_LIMIT_S) {
            control->phase = OC_NODE_PHASE_IDLE;
            set_result(control, OC_NODE_REASON_STOP_TIMEOUT, snapshot);
        }
        return OC_NODE_ACTION_NONE;
    case OC_NODE_PHASE_STARTING:
        if (snapshot->state != OC_NODE_STATE_ABSENT) control->seen_present = 1;
        if (snapshot->state == OC_NODE_STATE_CONNECTING) control->seen_connecting = 1;
        if (snapshot->state == OC_NODE_STATE_ONLINE) {
            control->phase = OC_NODE_PHASE_IDLE;
            control->has_result = 0;
        } else if (snapshot->state == OC_NODE_STATE_OFFLINE && control->seen_connecting) {
            /* The first login failed; the node keeps retrying by itself. */
            control->phase = OC_NODE_PHASE_IDLE;
            set_result(control, snapshot->last_end == OC_NODE_END_REJECTED ||
                snapshot->last_end == OC_NODE_END_CREDENTIALS
                ? OC_NODE_REASON_REJECTED : OC_NODE_REASON_START_FAILED, snapshot);
        } else if (snapshot->state == OC_NODE_STATE_ABSENT && control->seen_present) {
            control->phase = OC_NODE_PHASE_IDLE;
            set_result(control, OC_NODE_REASON_START_EXITED, snapshot);
        } else if ((snapshot->state == OC_NODE_STATE_ABSENT && elapsed > OC_NODE_APPEAR_LIMIT_S) ||
                elapsed > OC_NODE_START_LIMIT_S) {
            control->phase = OC_NODE_PHASE_IDLE;
            set_result(control, OC_NODE_REASON_START_FAILED, snapshot);
        }
        return OC_NODE_ACTION_NONE;
    case OC_NODE_PHASE_IDLE:
    default:
        if (control->has_result && control->result_state_valid &&
                (int)snapshot->state != control->result_state)
            control->has_result = 0;
        return OC_NODE_ACTION_NONE;
    }
}

const char *oc_node_explanation(oc_node_reason reason)
{
    switch (reason) {
    case OC_NODE_REASON_ONLINE: return oc_text(MSG_NODE_ONLINE);
    case OC_NODE_REASON_ABSENT: return oc_text(MSG_NODE_ABSENT);
    case OC_NODE_REASON_OFFLINE: return oc_text(MSG_NODE_OFFLINE);
    case OC_NODE_REASON_UNKNOWN: return oc_text(MSG_NODE_UNKNOWN);
    case OC_NODE_REASON_OTHER_GATEWAY: return oc_text(MSG_NODE_OTHER_GATEWAY);
    case OC_NODE_REASON_CONNECTING: return oc_text(MSG_NODE_CONNECTING);
    case OC_NODE_REASON_STARTING: return oc_text(MSG_NODE_STARTING);
    case OC_NODE_REASON_STOPPING: return oc_text(MSG_NODE_STOPPING);
    case OC_NODE_REASON_RESTARTING: return oc_text(MSG_NODE_RESTARTING);
    case OC_NODE_REASON_START_FAILED: return oc_text(MSG_NODE_START_FAILED);
    case OC_NODE_REASON_START_EXITED: return oc_text(MSG_NODE_START_EXITED);
    case OC_NODE_REASON_STOP_TIMEOUT: return oc_text(MSG_NODE_STOP_TIMEOUT);
    case OC_NODE_REASON_STOPPED: return oc_text(MSG_NODE_STOPPED);
    case OC_NODE_REASON_PROGRAM_MISSING: return oc_text(MSG_NODE_PROGRAM_MISSING);
    case OC_NODE_REASON_REJECTED: return oc_text(MSG_NODE_REJECTED);
    case OC_NODE_REASON_BUSY: return oc_text(MSG_NODE_BUSY);
    case OC_NODE_REASON_LAUNCH_FAILED: return oc_text(MSG_NODE_LAUNCH_FAILED);
    case OC_NODE_REASON_NO_IDENTITY: return oc_text(MSG_NODE_NO_IDENTITY);
    default: return oc_text(MSG_NODE_STATUS_UNKNOWN);
    }
}

static void append(char *output, size_t capacity, const char *text)
{
    size_t used;
    size_t length;
    used = strlen(output);
    length = strlen(text);
    if (used >= capacity) return;
    if (length > capacity - used - 1U) length = capacity - used - 1U;
    memcpy(output + used, text, length);
    output[used + length] = '\0';
}

void oc_node_status_text(
    char *output,
    size_t capacity,
    const oc_node_view *view,
    const oc_node_status_snapshot *snapshot)
{
    char digits[8];
    unsigned int port;
    size_t used;
    if (output == NULL || capacity == 0U) return;
    output[0] = '\0';
    if (view == NULL) return;
    (void)oc_text_format(output, capacity, MSG_NODE_PREFIX, oc_node_explanation(view->reason), NULL);
    if (snapshot == NULL || snapshot->host[0] == '\0' ||
        (view->reason != OC_NODE_REASON_ONLINE && view->reason != OC_NODE_REASON_OTHER_GATEWAY))
        return;
    append(output, capacity, " (");
    append(output, capacity, snapshot->host);
    append(output, capacity, ":");
    port = snapshot->port;
    used = 0U;
    do {
        digits[sizeof(digits) - 2U - used] = (char)('0' + (int)(port % 10U));
        port /= 10U;
        used++;
    } while (port != 0U && used < sizeof(digits) - 1U);
    digits[sizeof(digits) - 1U] = '\0';
    append(output, capacity, digits + sizeof(digits) - 1U - used);
    append(output, capacity, ")");
}

/* Parses "major.minor.patch" (patch optional, any suffix ignored). */
static int parse_version(const char *text, unsigned long parts[3])
{
    unsigned int i;
    parts[0] = parts[1] = parts[2] = 0UL;
    for (i = 0U; i < 3U; i++) {
        if (*text < '0' || *text > '9') return i >= 2U;
        while (*text >= '0' && *text <= '9') {
            if (parts[i] > 100000UL) return 0;
            parts[i] = parts[i] * 10UL + (unsigned long)(*text - '0');
            text++;
        }
        if (*text != '.') return i >= 1U;
        text++;
    }
    return 1;
}

int oc_node_follows_device_name(const oc_node_status_snapshot *snapshot)
{
    unsigned long v[3];
    char version[OC_NODE_STATUS_VERSION_CAPACITY];
    if (snapshot == NULL || snapshot->state == OC_NODE_STATE_ABSENT ||
        snapshot->state == OC_NODE_STATE_UNKNOWN)
        return 0;
    memcpy(version, snapshot->version, sizeof(version));
    version[sizeof(version) - 1U] = '\0';
    if (!parse_version(version, v)) return 0;
    if (v[0] != 0UL) return 1;
    if (v[1] != 9UL) return v[1] > 9UL;
    return v[2] >= 13UL;
}
