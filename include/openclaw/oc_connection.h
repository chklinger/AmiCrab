#ifndef OPENCLAW_OC_CONNECTION_H
#define OPENCLAW_OC_CONNECTION_H

typedef enum oc_connection_state {
    OC_CONNECTION_STOPPED = 0,
    OC_CONNECTION_CONNECTING = 1,
    OC_CONNECTION_ONLINE = 2,
    OC_CONNECTION_BACKOFF = 3
} oc_connection_state;

typedef enum oc_connection_action {
    OC_CONNECTION_ACTION_NONE = 0,
    OC_CONNECTION_ACTION_CONNECT = 1,
    OC_CONNECTION_ACTION_SEND_PING = 2,
    OC_CONNECTION_ACTION_DISCONNECT = 3
} oc_connection_action;

typedef struct oc_connection {
    oc_connection_state state;
    unsigned long minimum_backoff_ms;
    unsigned long maximum_backoff_ms;
    unsigned long current_backoff_ms;
    unsigned long ping_interval_ms;
    unsigned long pong_timeout_ms;
    unsigned long state_since_ms;
    unsigned long last_activity_ms;
    unsigned long ping_sent_ms;
    int awaiting_pong;
    int stop_requested;
} oc_connection;

int oc_connection_init(
    oc_connection *connection,
    unsigned long minimum_backoff_ms,
    unsigned long maximum_backoff_ms,
    unsigned long ping_interval_ms,
    unsigned long pong_timeout_ms);
oc_connection_action oc_connection_start(oc_connection *connection, unsigned long now_ms);
void oc_connection_connected(oc_connection *connection, unsigned long now_ms);
void oc_connection_received(oc_connection *connection, unsigned long now_ms, int is_pong);
void oc_connection_failed(oc_connection *connection, unsigned long now_ms);
oc_connection_action oc_connection_poll(oc_connection *connection, unsigned long now_ms);
oc_connection_action oc_connection_stop(oc_connection *connection);

#endif
