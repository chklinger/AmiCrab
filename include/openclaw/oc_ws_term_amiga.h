#ifndef OPENCLAW_OC_WS_TERM_AMIGA_H
#define OPENCLAW_OC_WS_TERM_AMIGA_H

/*
 * The WebSocket of the terminal worker's own process (1.0.17). A
 * bsdsocket.library base and the AmiSSL bases belong to the task that
 * opened them, and oc_socket_amiga.c keeps them in program-wide
 * variables that the chat worker uses. Like the picture loader
 * (oc_socket_media_amiga.h), the terminal therefore gets its own copy of
 * the socket layer and of the WebSocket layer on top of it
 * (src/oc_ws_term_amiga.c includes both sources), with every base and
 * every function under a name of its own: the chat's connection and the
 * terminal's can never take each other's library away.
 */

#define SocketBase oc_term_SocketBase
#define AmiSSLMasterBase oc_term_AmiSSLMasterBase
#define AmiSSLBase oc_term_AmiSSLBase
#define AmiSSLExtBase oc_term_AmiSSLExtBase
#define oc_amiga_socket_init oc_term_socket_init
#define oc_amiga_socket_take_break oc_term_socket_take_break
#define oc_amiga_socket_open oc_term_socket_open
#define oc_amiga_socket_connect oc_term_socket_connect
#define oc_amiga_socket_connect_cancellable oc_term_socket_connect_cancellable
#define oc_amiga_socket_enable_tls oc_term_socket_enable_tls
#define oc_amiga_socket_enable_tls_verified oc_term_socket_enable_tls_verified
#define oc_amiga_socket_send_all oc_term_socket_send_all
#define oc_amiga_socket_send_all_cancellable oc_term_socket_send_all_cancellable
#define oc_amiga_socket_receive oc_term_socket_receive
#define oc_amiga_socket_receive_wait oc_term_socket_receive_wait
#define oc_amiga_socket_close oc_term_socket_close
#define oc_amiga_socket_clock_ms oc_term_socket_clock_ms
#define oc_amiga_ws_init oc_term_ws_init
#define oc_amiga_ws_open oc_term_ws_open
#define oc_amiga_ws_next oc_term_ws_next
#define oc_amiga_ws_send oc_term_ws_send
#define oc_amiga_ws_ping oc_term_ws_ping
#define oc_amiga_ws_send_large oc_term_ws_send_large
#define oc_amiga_ws_send_stream oc_term_ws_send_stream
#define oc_amiga_ws_close oc_term_ws_close
#define oc_amiga_ws_wipe_spent oc_term_ws_wipe_spent

#include "openclaw/oc_ws_amiga.h"

#endif
