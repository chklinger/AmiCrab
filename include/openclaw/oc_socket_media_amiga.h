#ifndef OPENCLAW_OC_SOCKET_MEDIA_AMIGA_H
#define OPENCLAW_OC_SOCKET_MEDIA_AMIGA_H

/*
 * The socket layer of the picture loader's own process (0.9.31). A
 * bsdsocket.library base and the AmiSSL bases belong to the task that
 * opened them, and oc_socket_amiga.c keeps them in program-wide
 * variables, which the chat worker already uses. The loader therefore
 * gets its own copy of that layer (src/oc_socket_media_amiga.c includes
 * oc_socket_amiga.c), with every base and every function under a name of
 * its own, so the two processes never share a library base: opening and
 * closing one connection can never take the other's away.
 */

#define SocketBase oc_media_SocketBase
#define AmiSSLMasterBase oc_media_AmiSSLMasterBase
#define AmiSSLBase oc_media_AmiSSLBase
#define AmiSSLExtBase oc_media_AmiSSLExtBase
#define oc_amiga_socket_init oc_media_socket_init
#define oc_amiga_socket_take_break oc_media_socket_take_break
#define oc_amiga_socket_open oc_media_socket_open
#define oc_amiga_socket_connect oc_media_socket_connect
#define oc_amiga_socket_connect_cancellable oc_media_socket_connect_cancellable
#define oc_amiga_socket_enable_tls oc_media_socket_enable_tls
#define oc_amiga_socket_enable_tls_verified oc_media_socket_enable_tls_verified
#define oc_amiga_socket_send_all oc_media_socket_send_all
#define oc_amiga_socket_send_all_cancellable oc_media_socket_send_all_cancellable
#define oc_amiga_socket_receive oc_media_socket_receive
#define oc_amiga_socket_receive_wait oc_media_socket_receive_wait
#define oc_amiga_socket_close oc_media_socket_close
#define oc_amiga_socket_clock_ms oc_media_socket_clock_ms

#include "openclaw/oc_socket_amiga.h"

#endif
