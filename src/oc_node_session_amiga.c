#include <string.h>

#include <dos/dos.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <exec/memory.h>
#include <devices/timer.h>
/* The dispatcher clock opens timer.device by itself, under its own base name. */
#define TimerBase oc_node_session_timer_base
#include <proto/timer.h>

#include "openclaw/oc_connection.h"
#include "openclaw/oc_gateway.h"
#include "openclaw/oc_node_connect.h"
#include "openclaw/oc_node_session_amiga.h"
#include "openclaw/oc_token_file.h"

static int cancelled(void *context)
{
    return oc_amiga_worker_cancel_requested((oc_amiga_worker_context *)context);
}

static unsigned long now_ms(void)
{
    struct DateStamp stamp;
    DateStamp(&stamp);
    return (unsigned long)stamp.ds_Days * 86400000UL +
        (unsigned long)stamp.ds_Minute * 60000UL +
        (unsigned long)stamp.ds_Tick * 20UL;
}

/*
 * The dispatcher's clock (#47): the E-clock of timer.device through
 * oc_ni_clock, monotonic, never DateStamp (which jumps when the time of
 * day is set). Opened for one oc_node_session_run; the oc_ni_clock in the
 * runtime carries on across sessions, so the dispatcher's clock never goes
 * back between them. Without timer.device: DateStamp, steps back ignored.
 */
struct Device *oc_node_session_timer_base = NULL;

typedef struct session_timer {
    struct MsgPort *port;
    struct timerequest *request;
    int open;
} session_timer;

static session_timer dispatcher_timer;

static void dispatcher_clock_open(void)
{
    session_timer *timer;
    timer = &dispatcher_timer;
    memset(timer, 0, sizeof(*timer));
    timer->port = CreateMsgPort();
    if (timer->port == NULL) return;
    timer->request = (struct timerequest *)CreateIORequest(timer->port, (LONG)sizeof(struct timerequest));
    if (timer->request == NULL) {
        DeleteMsgPort(timer->port);
        timer->port = NULL;
        return;
    }
    if (OpenDevice((STRPTR)TIMERNAME, UNIT_ECLOCK, (struct IORequest *)timer->request, 0UL) != 0L) {
        DeleteIORequest((struct IORequest *)timer->request);
        DeleteMsgPort(timer->port);
        timer->request = NULL;
        timer->port = NULL;
        return;
    }
    oc_node_session_timer_base = timer->request->tr_node.io_Device;
    timer->open = 1;
}

static void dispatcher_clock_close(void)
{
    session_timer *timer;
    timer = &dispatcher_timer;
    if (timer->open) {
        /* E-clock unit: only the base was used, no request is pending. */
        CloseDevice((struct IORequest *)timer->request);
        oc_node_session_timer_base = NULL;
    }
    if (timer->request != NULL) DeleteIORequest((struct IORequest *)timer->request);
    if (timer->port != NULL) DeleteMsgPort(timer->port);
    memset(timer, 0, sizeof(*timer));
}

/* Milliseconds for the dispatcher's timeoutMs decisions (C-M1, #47). */
static unsigned long dispatcher_now(oc_node_session_runtime *runtime)
{
    struct EClockVal value;
    ULONG frequency;
    if (dispatcher_timer.open) {
        frequency = ReadEClock(&value);
        if (frequency != 0UL && frequency <= OC_NI_CLOCK_MAX_FREQUENCY)
            return oc_ni_clock_eclock(&runtime->clock, (unsigned long)value.ev_hi,
                (unsigned long)value.ev_lo, (unsigned long)frequency);
    }
    return oc_ni_clock_coarse(&runtime->clock, now_ms());
}

void oc_node_session_runtime_init(oc_node_session_runtime *runtime, const oc_random_source *random)
{
    if (runtime == NULL) return;
    oc_amiga_ws_init(&runtime->ws, runtime->stream, sizeof(runtime->stream),
        runtime->message, sizeof(runtime->message), runtime->wire, sizeof(runtime->wire), random);
    oc_node_platform_amiga_init(&runtime->native);
    oc_ni_dispatcher_init(&runtime->dispatcher, &runtime->native.callbacks);
    oc_ni_clock_init(&runtime->clock, 0UL);
}

/* Handshake replies arrive at once; a silent peer must not stall the node. */
#define OC_NODE_SESSION_HANDSHAKE_IDLE_S 30U

/* Waits for the next data message while answering control frames. */
static oc_amiga_ws_status next_message(oc_amiga_ws *ws, oc_amiga_worker_context *context)
{
    oc_amiga_ws_status status;
    unsigned int idle;
    idle = 0U;
    for (;;) {
        status = oc_amiga_ws_next(ws, 1000U, cancelled, context);
        if (cancelled(context)) return OC_AMIGA_WS_FAILED;
        if (status == OC_AMIGA_WS_IDLE && ++idle < OC_NODE_SESSION_HANDSHAKE_IDLE_S) continue;
        if (status != OC_AMIGA_WS_CONTROL) return status;
    }
}

static oc_node_session_end handshake(
    oc_amiga_worker_context *context,
    const oc_node_session_config *config,
    const oc_identity *identity,
    oc_node_session_runtime *runtime,
    const oc_random_source *random,
    oc_node_session_stats *stats)
{
    oc_amiga_ws *ws;
    oc_gateway_frame gateway_frame;
    oc_credential credential;
    char transport[OC_CREDSTORE_TRANSPORT_CAPACITY];
    int pending;
    oc_node_hello_auth hello_auth;
    oc_node_auth_kind auth_kind;
    oc_node_hello_step step;
    oc_result built;
    ws = &runtime->ws;
    if (!oc_amiga_ws_open(ws, config->host, config->port, "/openclaw",
            config->secure, config->tls_fingerprint, random, cancelled, context) ||
        next_message(ws, context) != OC_AMIGA_WS_MESSAGE ||
        ws->reader.message_opcode != OC_WS_OPCODE_TEXT ||
        oc_decode_gateway_frame((const char *)ws->reader.message, ws->reader.message_length,
            &gateway_frame) != OC_OK ||
        strcmp(gateway_frame.event, "connect.challenge") != 0)
        return cancelled(context) ? OC_NODE_SESSION_CANCELLED : OC_NODE_SESSION_CONNECT_FAILED;

    /* Chosen per session, so a token promoted earlier is used on
     * reconnect; only a record paired over this very transport and pin
     * (review #5). A pending token is checked again first: one forgotten
     * or replaced meanwhile is never sent (file work only, no network
     * under the lock). */
    memset(&credential, 0, sizeof(credential));
    if (!oc_token_transport_of(config->secure, config->tls_fingerprint, transport,
            sizeof(transport)))
        return OC_NODE_SESSION_CREDENTIALS_FAILED;
    pending = 0;
    if (config->pairing != NULL) {
        switch (oc_pairing_refresh(config->pairing, &credential)) {
        case OC_PAIRING_RECORD:
            break;
        case OC_PAIRING_PENDING:
            /* In memory only: the record on disk stays until this token
             * has authenticated. */
            pending = 1;
            break;
        case OC_PAIRING_BUSY:
            oc_credential_wipe(&credential);
            return OC_NODE_SESSION_PAIRING_CHANGED;
        default:
            oc_credential_wipe(&credential);
            return OC_NODE_SESSION_CREDENTIALS_FAILED;
        }
    } else if (oc_credstore_load_for(config->credential_path, config->gateway_id, transport,
                   &credential) != OC_CREDSTORE_OK) {
        return OC_NODE_SESSION_CREDENTIALS_FAILED;
    }
    if (credential.token_kind == OC_CREDSTORE_TOKEN_DEVICE) auth_kind = OC_NODE_AUTH_DEVICE_TOKEN;
    else auth_kind = config->bootstrap_is_shared_token ? OC_NODE_AUTH_SHARED_TOKEN : OC_NODE_AUTH_BOOTSTRAP_TOKEN;
    built = oc_node_connect_build_request(runtime->connect_request,
        sizeof(runtime->connect_request), identity, gateway_frame.nonce,
        gateway_frame.timestamp_ms, "1", config->client_version, config->display_name,
        auth_kind, credential.token);
    if (built != OC_OK ||
        !oc_amiga_ws_send(ws, OC_WS_OPCODE_TEXT, (const unsigned char *)runtime->connect_request,
            strlen(runtime->connect_request), cancelled, context)) {
        memset(runtime->connect_request, 0, sizeof(runtime->connect_request));
        oc_credential_wipe(&credential);
        return cancelled(context) ? OC_NODE_SESSION_CANCELLED : OC_NODE_SESSION_CONNECT_FAILED;
    }
    memset(runtime->connect_request, 0, sizeof(runtime->connect_request));

    if (next_message(ws, context) != OC_AMIGA_WS_MESSAGE) {
        oc_credential_wipe(&credential);
        return cancelled(context) ? OC_NODE_SESSION_CANCELLED : OC_NODE_SESSION_CONNECT_FAILED;
    }
    stats->hello_bytes = (unsigned long)ws->reader.message_length;
    if (ws->reader.message_opcode != OC_WS_OPCODE_TEXT ||
        oc_node_connect_parse_hello_auth((const char *)ws->reader.message,
            ws->reader.message_length, &hello_auth) != OC_OK) {
        oc_credential_wipe(&credential);
        return OC_NODE_SESSION_REJECTED;
    }
    /* #52: only a bootstrap or pending login needs the device token in
     * hello-ok; with a stored device token it may be absent (kept) or new
     * (rotated, compare and swap on the token sent). */
    step = oc_node_connect_hello_step(
        !pending && credential.token_kind == OC_CREDSTORE_TOKEN_DEVICE, credential.token,
        &hello_auth);
    if (step == OC_NODE_HELLO_REJECT) {
        oc_credential_wipe(&credential);
        memset(&hello_auth, 0, sizeof(hello_auth));
        return OC_NODE_SESSION_REJECTED;
    }
    if (step == OC_NODE_HELLO_ROTATE) {
        oc_credstore_result rotated;
        rotated = oc_credstore_rotate(config->credential_path, config->gateway_id, transport,
            credential.token, hello_auth.device_token);
        oc_credential_wipe(&credential);
        memset(&hello_auth, 0, sizeof(hello_auth));
        /* Replaced meanwhile (a new pairing): nothing written, the next
         * session chooses anew. Otherwise the new token is not kept. */
        if (rotated == OC_CREDSTORE_STATE_INVALID) return OC_NODE_SESSION_PAIRING_CHANGED;
        if (rotated != OC_CREDSTORE_OK) return OC_NODE_SESSION_CREDENTIALS_FAILED;
        return OC_NODE_SESSION_COMPLETED;
    }
    if (pending) {
        /* Authenticated: now the pairing becomes the record, if the token
         * is still the one pending and the record unchanged. */
        oc_pairing_result finished;
        int consume_failed;
        oc_credential_wipe(&credential);
        finished = oc_pairing_finish(config->pairing, hello_auth.device_token);
        consume_failed = config->pairing->consume_failed;
        memset(&hello_auth, 0, sizeof(hello_auth));
        if (finished == OC_PAIRING_STALE || finished == OC_PAIRING_BUSY)
            return OC_NODE_SESSION_PAIRING_CHANGED;
        if (finished != OC_PAIRING_INSTALLED) return OC_NODE_SESSION_CREDENTIALS_FAILED;
        if (config->paired != NULL) config->paired(config->hook_user, consume_failed);
    } else if (step == OC_NODE_HELLO_STORE &&
        oc_credstore_promote(config->credential_path, config->gateway_id, transport,
            hello_auth.device_token) != OC_CREDSTORE_OK) {
        oc_credential_wipe(&credential);
        memset(&hello_auth, 0, sizeof(hello_auth));
        return OC_NODE_SESSION_CREDENTIALS_FAILED;
    }
    oc_credential_wipe(&credential);
    memset(&hello_auth, 0, sizeof(hello_auth));
    return OC_NODE_SESSION_COMPLETED;
}

/*
 * screen.snapshot: capture, then one result frame sized for the PNG, sent
 * in pieces. Failures (no memory, no screen) are answered as errors.
 */
static int send_snapshot(
    oc_amiga_ws *ws,
    oc_node_session_runtime *runtime,
    oc_amiga_worker_context *context,
    oc_node_session_stats *stats)
{
    oc_node_snapshot snapshot;
    oc_ni_image image;
    char *frame;
    size_t capacity;
    size_t length;
    int code;
    int sent;
    code = oc_node_platform_amiga_snapshot(&runtime->native, runtime->request.max_width,
        runtime->request.max_height, &snapshot);
    image.png = snapshot.png;
    image.png_length = snapshot.png_length;
    image.width = snapshot.width;
    image.height = snapshot.height;
    frame = NULL;
    capacity = 0U;
    if (code == 0) {
        capacity = oc_ni_snapshot_result_capacity(snapshot.png_length);
        frame = (char *)AllocVec((ULONG)capacity, MEMF_ANY);
        if (frame == NULL) code = ERROR_NO_FREE_STORE;
    }
    if (frame == NULL) {
        frame = runtime->json;
        capacity = sizeof(runtime->json);
    }
    stats->last_snapshot_bytes = (unsigned long)snapshot.png_length;
    stats->last_snapshot_ticks = snapshot.ticks;
    stats->last_snapshot_width = snapshot.width;
    stats->last_snapshot_height = snapshot.height;
    /* The capture took its time: the request's timeout is judged now (#47). */
    oc_ni_dispatcher_set_now(&runtime->dispatcher, dispatcher_now(runtime));
    sent = oc_ni_execute_snapshot(&runtime->dispatcher, &runtime->request, &image, code,
            frame, capacity, &length) == OC_NI_OK &&
        oc_amiga_ws_send_large(ws, OC_WS_OPCODE_TEXT, (const unsigned char *)frame, length,
            cancelled, context);
    if (frame != runtime->json) FreeVec(frame);
    oc_node_snapshot_free(&snapshot);
    return sent;
}

/*
 * While a system.run waits (C-H2): keep the connection alive - answer
 * pings, send our heartbeat, take a cancel for the running request and
 * tell other requests that the node is busy. Returns nonzero to cancel:
 * on a cancel, on node shutdown and as soon as the connection is lost
 * (M2) - the answer could not be delivered, so the command is broken now
 * instead of running on to its limit.
 */
typedef struct run_poll_state {
    oc_amiga_ws *ws;
    oc_amiga_worker_context *context;
    oc_connection *connection;
    oc_node_session_runtime *runtime;
    oc_node_session_stats *stats;
    int ws_dead;
    int cancel;
    char reply[OC_NI_BUSY_REPLY_MAX];
} run_poll_state;

static int run_poll(void *user, unsigned long wait_ms)
{
    run_poll_state *state;
    oc_amiga_ws_status status;
    state = (run_poll_state *)user;
    if (state->cancel || state->ws_dead || cancelled(state->context)) {
        /* Nothing to serve: just pace the caller's grace period. */
        Delay((LONG)(wait_ms / 20UL) > 0L ? (LONG)(wait_ms / 20UL) : 1L);
        return 1;
    }
    status = oc_amiga_ws_next(state->ws, (unsigned int)wait_ms, cancelled, state->context);
    if (status == OC_AMIGA_WS_IDLE) {
        oc_connection_action action;
        action = oc_connection_poll(state->connection, now_ms());
        if (action == OC_CONNECTION_ACTION_SEND_PING) {
            if (!oc_amiga_ws_send(state->ws, OC_WS_OPCODE_PING, (const unsigned char *)"heartbeat", 9U,
                    cancelled, state->context)) state->ws_dead = 1;
        } else if (action == OC_CONNECTION_ACTION_DISCONNECT) {
            /* The answer cannot be delivered: break the command now; the
             * session ends once the run is over (grace + cleanup). */
            state->ws_dead = 1;
        }
    } else if (status == OC_AMIGA_WS_CONTROL) {
        if (state->ws->last_control == OC_WS_OPCODE_PONG) state->stats->pongs++;
        oc_connection_received(state->connection, now_ms(), state->ws->last_control == OC_WS_OPCODE_PONG);
    } else if (status == OC_AMIGA_WS_OVERSIZED) {
        state->stats->oversized_messages++;
        oc_connection_received(state->connection, now_ms(), 0);
    } else if (status == OC_AMIGA_WS_MESSAGE) {
        oc_connection_received(state->connection, now_ms(), 0);
        if (state->ws->reader.message_opcode == OC_WS_OPCODE_TEXT) {
            size_t length;
            if (oc_ni_while_running(&state->runtime->dispatcher, (const char *)state->ws->reader.message,
                    state->ws->reader.message_length, state->runtime->request.id, &state->cancel,
                    state->reply, sizeof(state->reply), &length) == OC_NI_OK) {
                if (!oc_amiga_ws_send(state->ws, OC_WS_OPCODE_TEXT, (const unsigned char *)state->reply,
                        length, cancelled, state->context)) state->ws_dead = 1;
                else state->stats->skipped_requests++;
            }
        }
    } else {
        state->ws_dead = 1;
    }
    return state->cancel || state->ws_dead || cancelled(state->context);
}

static oc_node_session_end session_serve(
    oc_amiga_worker_context *context,
    const oc_node_session_config *config,
    const oc_identity *identity,
    oc_node_session_runtime *runtime,
    const oc_random_source *random,
    oc_node_session_stats *stats)
{
    oc_amiga_ws *ws;
    oc_connection connection;
    oc_node_session_end end;
    unsigned long last_activity;
    if (context == NULL || config == NULL || identity == NULL || runtime == NULL || stats == NULL)
        return OC_NODE_SESSION_CONNECT_FAILED;
    memset(stats, 0, sizeof(*stats));
    ws = &runtime->ws;
    end = handshake(context, config, identity, runtime, random, stats);
    if (end != OC_NODE_SESSION_COMPLETED) {
        oc_amiga_ws_close(ws, 1000U);
        return end;
    }
    stats->was_online = 1;
    if (config->online != NULL) config->online(config->hook_user);
    oc_amiga_worker_progress(context, 2U, 0UL);
    if (!oc_connection_init(&connection, 1000UL, 1000UL, config->ping_interval_ms,
            config->pong_timeout_ms)) {
        oc_amiga_ws_close(ws, 1011U);
        return OC_NODE_SESSION_DISCONNECTED;
    }
    (void)oc_connection_start(&connection, now_ms());
    oc_connection_connected(&connection, now_ms());
    last_activity = now_ms();

    for (;;) {
        oc_amiga_ws_status status;
        char cancel_id[OC_NI_ID_MAX];
        size_t output_length;
        oc_ni_result respond;
        int needs_snapshot;
        if (cancelled(context)) {
            /* 1001: the node is going away; the Gateway can expect a reconnect. */
            oc_amiga_ws_close(ws, 1001U);
            return OC_NODE_SESSION_CANCELLED;
        }
        status = oc_amiga_ws_next(ws, 1000U, cancelled, context);
        if (status == OC_AMIGA_WS_IDLE) {
            oc_connection_action action;
            action = oc_connection_poll(&connection, now_ms());
            if (action == OC_CONNECTION_ACTION_SEND_PING) {
                if (!oc_amiga_ws_send(ws, OC_WS_OPCODE_PING, (const unsigned char *)"heartbeat", 9U,
                        cancelled, context)) break;
            } else if (action == OC_CONNECTION_ACTION_DISCONNECT) {
                /* No PONG within the timeout: the path is dead even if TCP is not. */
                break;
            }
            /* Requests are served one at a time (a system.run in progress
             * answers others busy), so between messages nothing is in
             * flight here; also require no partial frame. */
            if (config->relogin_wanted != NULL && ws->stream.length == 0U &&
                !ws->reader.in_message && !ws->reader.in_frame &&
                config->relogin_wanted(config->hook_user, now_ms() - last_activity)) {
                oc_amiga_ws_close(ws, 1000U);
                return OC_NODE_SESSION_RELOGIN;
            }
            continue;
        }
        if (status == OC_AMIGA_WS_CONTROL) {
            if (ws->last_control == OC_WS_OPCODE_PONG) stats->pongs++;
            oc_connection_received(&connection, now_ms(), ws->last_control == OC_WS_OPCODE_PONG);
            continue;
        }
        if (status == OC_AMIGA_WS_OVERSIZED) {
            /* Accepted edge: an oversized request cannot be answered because its
             * id is unknown; the Gateway times that one request out. */
            stats->oversized_messages++;
            oc_connection_received(&connection, now_ms(), 0);
            continue;
        }
        if (status != OC_AMIGA_WS_MESSAGE) break;
        oc_connection_received(&connection, now_ms(), 0);
        last_activity = now_ms();
        if (ws->reader.message_opcode != OC_WS_OPCODE_TEXT) continue;
        {
            run_poll_state poll_state;
            memset(&poll_state, 0, sizeof(poll_state));
            poll_state.ws = ws;
            poll_state.context = context;
            poll_state.connection = &connection;
            poll_state.runtime = runtime;
            poll_state.stats = stats;
            /* Milliseconds for timeoutMs decisions (C-M1, #47). */
            oc_ni_dispatcher_set_now(&runtime->dispatcher, dispatcher_now(runtime));
            runtime->native.run_poll = run_poll;
            runtime->native.run_poll_user = &poll_state;
            respond = oc_ni_respond(&runtime->dispatcher, (const char *)ws->reader.message,
                ws->reader.message_length, &runtime->request, &needs_snapshot,
                runtime->json, sizeof(runtime->json), &output_length);
            runtime->native.run_poll = NULL;
            runtime->native.run_poll_user = NULL;
            if (poll_state.ws_dead) {
                /* Try the answer anyway; a failed send ends the session. */
                if (respond == OC_NI_OK && !needs_snapshot)
                    (void)oc_amiga_ws_send(ws, OC_WS_OPCODE_TEXT, (const unsigned char *)runtime->json,
                        output_length, cancelled, context);
                if (oc_ni_take_audit(&runtime->dispatcher, runtime->audit, sizeof(runtime->audit)) &&
                    config->audit != NULL)
                    config->audit(config->hook_user, runtime->audit);
                break;
            }
        }
        if (respond == OC_NI_OK) {
            int sent;
            if (needs_snapshot) sent = send_snapshot(ws, runtime, context, stats);
            else sent = oc_amiga_ws_send(ws, OC_WS_OPCODE_TEXT, (const unsigned char *)runtime->json,
                output_length, cancelled, context);
            if (oc_ni_take_audit(&runtime->dispatcher, runtime->audit, sizeof(runtime->audit)) &&
                config->audit != NULL)
                config->audit(config->hook_user, runtime->audit);
            if (!sent) break;
            stats->results++;
            last_activity = now_ms();
            if (runtime->dispatcher.restart_requested) {
                /* The answer is out; now the node may be replaced. */
                runtime->dispatcher.restart_requested = 0;
                if (config->update_applied != NULL)
                    config->update_applied(config->hook_user, &runtime->request.update);
            }
            if (config->max_results != 0UL && stats->results == config->max_results) {
                oc_amiga_ws_close(ws, 1000U);
                return OC_NODE_SESSION_COMPLETED;
            }
        } else if (respond == OC_NI_PARSE_ERROR || respond == OC_NI_WRONG_TYPE) {
            /* Not an answerable request; perhaps a cancel. */
            if (oc_ni_parse_cancel((const char *)ws->reader.message, ws->reader.message_length,
                    cancel_id, sizeof(cancel_id)) == OC_NI_OK)
                (void)oc_ni_cancel(&runtime->dispatcher, cancel_id);
            else stats->skipped_requests++;
        } else {
            /* A request without a readable id cannot be answered. */
            stats->skipped_requests++;
        }
    }
    if (oc_ws_session_closed(&ws->session)) {
        oc_amiga_socket_close(&ws->socket);
    } else {
        oc_amiga_ws_close(ws, 1001U);
    }
    return cancelled(context) ? OC_NODE_SESSION_CANCELLED : OC_NODE_SESSION_DISCONNECTED;
}

oc_node_session_end oc_node_session_run(
    oc_amiga_worker_context *context,
    const oc_node_session_config *config,
    const oc_identity *identity,
    oc_node_session_runtime *runtime,
    const oc_random_source *random,
    oc_node_session_stats *stats)
{
    oc_node_session_end end;
    dispatcher_clock_open();
    end = session_serve(context, config, identity, runtime, random, stats);
    dispatcher_clock_close();
    return end;
}
