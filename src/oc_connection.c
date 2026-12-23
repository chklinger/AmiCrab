#include <limits.h>
#include <stddef.h>

#include "openclaw/oc_connection.h"

static int elapsed_at_least(unsigned long now_ms, unsigned long since_ms, unsigned long duration_ms)
{
    return (unsigned long)(now_ms - since_ms) >= duration_ms;
}

int oc_connection_init(
    oc_connection *connection,
    unsigned long minimum_backoff_ms,
    unsigned long maximum_backoff_ms,
    unsigned long ping_interval_ms,
    unsigned long pong_timeout_ms)
{
    if (connection == NULL || minimum_backoff_ms == 0UL || maximum_backoff_ms < minimum_backoff_ms ||
        ping_interval_ms == 0UL || pong_timeout_ms == 0UL) return 0;
    connection->state = OC_CONNECTION_STOPPED;
    connection->minimum_backoff_ms = minimum_backoff_ms;
    connection->maximum_backoff_ms = maximum_backoff_ms;
    connection->current_backoff_ms = minimum_backoff_ms;
    connection->ping_interval_ms = ping_interval_ms;
    connection->pong_timeout_ms = pong_timeout_ms;
    connection->state_since_ms = 0UL;
    connection->last_activity_ms = 0UL;
    connection->ping_sent_ms = 0UL;
    connection->awaiting_pong = 0;
    connection->stop_requested = 0;
    return 1;
}

oc_connection_action oc_connection_start(oc_connection *connection, unsigned long now_ms)
{
    if (connection == NULL || connection->state != OC_CONNECTION_STOPPED) return OC_CONNECTION_ACTION_NONE;
    connection->state = OC_CONNECTION_CONNECTING;
    connection->state_since_ms = now_ms;
    connection->current_backoff_ms = connection->minimum_backoff_ms;
    connection->stop_requested = 0;
    return OC_CONNECTION_ACTION_CONNECT;
}

void oc_connection_connected(oc_connection *connection, unsigned long now_ms)
{
    if (connection == NULL || connection->state != OC_CONNECTION_CONNECTING || connection->stop_requested) return;
    connection->state = OC_CONNECTION_ONLINE;
    connection->state_since_ms = now_ms;
    connection->last_activity_ms = now_ms;
    connection->ping_sent_ms = 0UL;
    connection->awaiting_pong = 0;
    connection->current_backoff_ms = connection->minimum_backoff_ms;
}

void oc_connection_received(oc_connection *connection, unsigned long now_ms, int is_pong)
{
    if (connection == NULL || connection->state != OC_CONNECTION_ONLINE) return;
    connection->last_activity_ms = now_ms;
    if (is_pong) connection->awaiting_pong = 0;
}

void oc_connection_failed(oc_connection *connection, unsigned long now_ms)
{
    if (connection == NULL || connection->state == OC_CONNECTION_STOPPED) return;
    if (connection->stop_requested) {
        connection->state = OC_CONNECTION_STOPPED;
        connection->awaiting_pong = 0;
        return;
    }
    connection->state = OC_CONNECTION_BACKOFF;
    connection->state_since_ms = now_ms;
    connection->awaiting_pong = 0;
}

oc_connection_action oc_connection_poll(oc_connection *connection, unsigned long now_ms)
{
    if (connection == NULL || connection->state == OC_CONNECTION_STOPPED) return OC_CONNECTION_ACTION_NONE;
    if (connection->stop_requested) {
        connection->state = OC_CONNECTION_STOPPED;
        connection->awaiting_pong = 0;
        return OC_CONNECTION_ACTION_DISCONNECT;
    }
    if (connection->state == OC_CONNECTION_BACKOFF) {
        if (elapsed_at_least(now_ms, connection->state_since_ms, connection->current_backoff_ms)) {
            unsigned long doubled;
            connection->state = OC_CONNECTION_CONNECTING;
            connection->state_since_ms = now_ms;
            if (connection->current_backoff_ms > ULONG_MAX / 2UL) doubled = connection->maximum_backoff_ms;
            else doubled = connection->current_backoff_ms * 2UL;
            if (doubled > connection->maximum_backoff_ms) doubled = connection->maximum_backoff_ms;
            connection->current_backoff_ms = doubled;
            return OC_CONNECTION_ACTION_CONNECT;
        }
        return OC_CONNECTION_ACTION_NONE;
    }
    if (connection->state != OC_CONNECTION_ONLINE) return OC_CONNECTION_ACTION_NONE;
    if (connection->awaiting_pong) {
        if (elapsed_at_least(now_ms, connection->ping_sent_ms, connection->pong_timeout_ms))
            return OC_CONNECTION_ACTION_DISCONNECT;
        return OC_CONNECTION_ACTION_NONE;
    }
    if (elapsed_at_least(now_ms, connection->last_activity_ms, connection->ping_interval_ms)) {
        connection->awaiting_pong = 1;
        connection->ping_sent_ms = now_ms;
        return OC_CONNECTION_ACTION_SEND_PING;
    }
    return OC_CONNECTION_ACTION_NONE;
}

oc_connection_action oc_connection_stop(oc_connection *connection)
{
    if (connection == NULL || connection->state == OC_CONNECTION_STOPPED) return OC_CONNECTION_ACTION_NONE;
    connection->stop_requested = 1;
    connection->state = OC_CONNECTION_STOPPED;
    connection->awaiting_pong = 0;
    return OC_CONNECTION_ACTION_DISCONNECT;
}
