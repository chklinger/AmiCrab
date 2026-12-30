#ifndef OPENCLAW_OC_SOCKET_UPDATE_AMIGA_H
#define OPENCLAW_OC_SOCKET_UPDATE_AMIGA_H

/*
 * The socket layer of the online update's own process (0.9.38), made like
 * the picture loader's (0.9.31, text below). A
 * bsdsocket.library base and the AmiSSL bases belong to the task that
 * opened them, and oc_socket_amiga.c keeps them in program-wide
 * variables, which the chat worker already uses. The loader therefore
 * gets its own copy of that layer (src/oc_socket_update_amiga.c includes
 * oc_socket_amiga.c), with every base and every function under a name of
 * its own, so the two processes never share a library base: opening and
 * closing one connection can never take the other's away.
 */

#define SocketBase oc_upd_SocketBase
#define AmiSSLMasterBase oc_upd_AmiSSLMasterBase
#define AmiSSLBase oc_upd_AmiSSLBase
#define AmiSSLExtBase oc_upd_AmiSSLExtBase
#define oc_amiga_socket_init oc_upd_socket_init
#define oc_amiga_socket_take_break oc_upd_socket_take_break
#define oc_amiga_socket_open oc_upd_socket_open
#define oc_amiga_socket_connect oc_upd_socket_connect
#define oc_amiga_socket_connect_cancellable oc_upd_socket_connect_cancellable
#define oc_amiga_socket_enable_tls oc_upd_socket_enable_tls
#define oc_amiga_socket_enable_tls_verified oc_upd_socket_enable_tls_verified
#define oc_amiga_socket_send_all oc_upd_socket_send_all
#define oc_amiga_socket_send_all_cancellable oc_upd_socket_send_all_cancellable
#define oc_amiga_socket_receive oc_upd_socket_receive
#define oc_amiga_socket_receive_wait oc_upd_socket_receive_wait
#define oc_amiga_socket_close oc_upd_socket_close
#define oc_amiga_socket_clock_ms oc_upd_socket_clock_ms
/* #128: only this copy keeps AmiSSL and its context for one fetch. */
#define OC_SOCKET_TLS_KEEP 1
#define oc_amiga_tls_keep_init oc_upd_tls_keep_init
#define oc_amiga_tls_keep_close oc_upd_tls_keep_close

#include "openclaw/oc_socket_amiga.h"

#endif
