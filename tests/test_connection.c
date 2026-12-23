#include <limits.h>
#include <stdio.h>

#include "openclaw/oc_connection.h"

static int check(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", message);
        return 0;
    }
    return 1;
}

int main(void)
{
    oc_connection connection;
    unsigned long near_wrap;
    if (!check(!oc_connection_init(&connection, 0UL, 100UL, 10UL, 5UL), "reject zero backoff") ||
        !check(oc_connection_init(&connection, 10UL, 40UL, 100UL, 25UL), "initialize") ||
        !check(oc_connection_start(&connection, 1000UL) == OC_CONNECTION_ACTION_CONNECT, "connect immediately")) return 1;
    oc_connection_connected(&connection, 1010UL);
    if (!check(connection.state == OC_CONNECTION_ONLINE, "online") ||
        !check(oc_connection_poll(&connection, 1109UL) == OC_CONNECTION_ACTION_NONE, "no early ping") ||
        !check(oc_connection_poll(&connection, 1110UL) == OC_CONNECTION_ACTION_SEND_PING, "heartbeat ping") ||
        !check(oc_connection_poll(&connection, 1134UL) == OC_CONNECTION_ACTION_NONE, "pong grace") ||
        !check(oc_connection_poll(&connection, 1135UL) == OC_CONNECTION_ACTION_DISCONNECT, "pong timeout")) return 1;
    oc_connection_failed(&connection, 1135UL);
    if (!check(connection.state == OC_CONNECTION_BACKOFF, "backoff") ||
        !check(connection.current_backoff_ms == 10UL, "minimum first backoff") ||
        !check(oc_connection_poll(&connection, 1144UL) == OC_CONNECTION_ACTION_NONE, "backoff held") ||
        !check(oc_connection_poll(&connection, 1145UL) == OC_CONNECTION_ACTION_CONNECT, "retry") ||
        !check(connection.current_backoff_ms == 20UL, "exponential next backoff")) return 1;
    oc_connection_failed(&connection, 1146UL);
    if (!check(oc_connection_poll(&connection, 1166UL) == OC_CONNECTION_ACTION_CONNECT, "second retry") ||
        !check(connection.current_backoff_ms == 40UL, "backoff capped")) return 1;
    oc_connection_connected(&connection, 1200UL);
    if (!check(connection.current_backoff_ms == 10UL, "success resets backoff")) return 1;
    oc_connection_received(&connection, 1250UL, 0);
    if (!check(oc_connection_poll(&connection, 1349UL) == OC_CONNECTION_ACTION_NONE, "traffic defers ping") ||
        !check(oc_connection_poll(&connection, 1350UL) == OC_CONNECTION_ACTION_SEND_PING, "deferred ping")) return 1;
    oc_connection_received(&connection, 1351UL, 1);
    if (!check(!connection.awaiting_pong, "pong accepted") ||
        !check(oc_connection_stop(&connection) == OC_CONNECTION_ACTION_DISCONNECT, "stop requests disconnect") ||
        !check(oc_connection_poll(&connection, 1352UL) == OC_CONNECTION_ACTION_NONE, "stopped poll is idle") ||
        !check(connection.state == OC_CONNECTION_STOPPED, "stopped")) return 1;
    near_wrap = ULONG_MAX - 4UL;
    if (!check(oc_connection_start(&connection, near_wrap) == OC_CONNECTION_ACTION_CONNECT, "restart near wrap")) return 1;
    oc_connection_connected(&connection, near_wrap);
    if (!check(oc_connection_poll(&connection, 94UL) == OC_CONNECTION_ACTION_NONE, "wrap no early ping") ||
        !check(oc_connection_poll(&connection, 95UL) == OC_CONNECTION_ACTION_SEND_PING, "wrap-safe timer")) return 1;
    printf("connection heartbeat, cancellation and bounded reconnect: OK\n");
    return 0;
}
