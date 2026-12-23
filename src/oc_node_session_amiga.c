#include <string.h>

#include <dos/dos.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <exec/memory.h>

#include "openclaw/oc_connection.h"
#include "openclaw/oc_gateway.h"
#include "openclaw/oc_node_connect.h"
#include "openclaw/oc_node_session_amiga.h"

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

void oc_node_session_runtime_init(oc_node_session_runtime *runtime, const oc_random_source *random)
{
    if (runtime == NULL) return;
    oc_amiga_ws_init(&runtime->ws, runtime->stream, sizeof(runtime->stream),
        runtime->message, sizeof(runtime->message), runtime->wire, sizeof(runtime->wire), random);
    oc_node_platform_amiga_init(&runtime->native);
    oc_ni_dispatcher_init(&runtime->dispatcher, &runtime->native.callbacks);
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
    oc_node_hello_auth hello_auth;
    oc_node_auth_kind auth_kind;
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

    /* Reloaded per session, so a token promoted earlier is used on reconnect. */
    memset(&credential, 0, sizeof(credential));
    if (oc_credstore_load(config->credential_path, config->gateway_id, &credential) != OC_CREDSTORE_OK)
        return OC_NODE_SESSION_CREDENTIALS_FAILED;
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
            ws->reader.message_length, &hello_auth) != OC_OK ||
        !hello_auth.has_device_token) {
        oc_credential_wipe(&credential);
        return OC_NODE_SESSION_REJECTED;
    }
    if (credential.token_kind == OC_CREDSTORE_TOKEN_BOOTSTRAP &&
        oc_credstore_promote(config->credential_path, config->gateway_id,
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
    sent = oc_ni_execute_snapshot(&runtime->dispatcher, &runtime->request, &image, code,
            frame, capacity, &length) == OC_NI_OK &&
        oc_amiga_ws_send_large(ws, OC_WS_OPCODE_TEXT, (const unsigned char *)frame, length,
            cancelled, context);
    if (frame != runtime->json) FreeVec(frame);
    oc_node_snapshot_free(&snapshot);
    return sent;
}

oc_node_session_end oc_node_session_run(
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
            /* Requests are served synchronously, so between messages
             * nothing is in flight here; also require no partial frame. */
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
        respond = oc_ni_respond(&runtime->dispatcher, (const char *)ws->reader.message,
            ws->reader.message_length, &runtime->request, &needs_snapshot,
            runtime->json, sizeof(runtime->json), &output_length);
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
