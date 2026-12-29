#ifndef OPENCLAW_TEST_AMIGA_HOST_H
#define OPENCLAW_TEST_AMIGA_HOST_H

/*
 * Host shim for tests/test_socket_amiga_host.c: just enough of exec, dos,
 * bsdsocket.library, AmiSSL and OpenSSL for the real src/oc_socket_amiga.c
 * to compile and run on the host over real POSIX sockets. Every Amiga,
 * AmiSSL or OpenSSL header that file includes comes here (the files under
 * tests/amiga_host/ only include this one). The calls themselves are
 * implemented by the test, so it can watch and break them: IoctlSocket
 * (FIONBIO) sets O_NONBLOCK and may be told to fail, WaitSelect is
 * select(), and the "TLS session" writes plainly to the socket, asking for
 * another try (SSL_ERROR_WANT_WRITE) whenever the socket would block, like
 * AmiSSL on a non-blocking socket.
 */

#include <errno.h>
#include <stddef.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/select.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

/* exec / dos ---------------------------------------------------------------*/
typedef unsigned long ULONG;
typedef long LONG;
typedef void *APTR;
struct Library { int unused; };
struct DateStamp { LONG ds_Days; LONG ds_Minute; LONG ds_Tick; };
#define TICKS_PER_SECOND 50
#define SIGBREAKF_CTRL_C (1UL << 12)
#define FALSE 0
#define TAG_DONE 0UL

struct Library *OpenLibrary(const char *name, unsigned long version);
void CloseLibrary(struct Library *library);
ULONG SetSignal(ULONG new_signals, ULONG mask);
void DateStamp(struct DateStamp *stamp);

/* bsdsocket.library ------------------------------------------------------- */
/* The Amiga's struct timeval names its fields tv_secs and tv_micro. */
#define tv_secs tv_sec
#define tv_micro tv_usec
long IoctlSocket(long descriptor, unsigned long request, APTR argument);
long WaitSelect(long count, fd_set *read_set, fd_set *write_set, fd_set *except_set,
    struct timeval *timeout, ULONG *signals);
long Errno(void);
long CloseSocket(long descriptor);

/* AmiSSL -------------------------------------------------------------------*/
#define AMISSLMASTER_MIN_VERSION 5UL
#define AMISSL_CURRENT_VERSION 0x15L
enum {
    AmiSSL_UsesOpenSSLStructs = 1,
    AmiSSL_GetAmiSSLBase,
    AmiSSL_GetAmiSSLExtBase,
    AmiSSL_SocketBase,
    AmiSSL_ErrNoPtr
};
long OpenAmiSSLTags(long version, ...);
void CloseAmiSSL(void);

/* OpenSSL (only what oc_socket_amiga.c names) ----------------------------- */
typedef struct host_ssl SSL;
typedef struct host_ssl_ctx SSL_CTX;
typedef struct host_x509 X509;
typedef struct host_ssl_method SSL_METHOD;
typedef struct host_evp_md EVP_MD;
#define EVP_MAX_MD_SIZE 64
#define SSL_ERROR_NONE 0
#define SSL_ERROR_SSL 1
#define SSL_ERROR_WANT_READ 2
#define SSL_ERROR_WANT_WRITE 3
#define SSL_ERROR_SYSCALL 5
#define SSL_ERROR_ZERO_RETURN 6
#define SSL_VERIFY_NONE 0
#define SSL_VERIFY_PEER 1
#define TLS1_2_VERSION 0x0303
#define X509_V_OK 0L

const SSL_METHOD *TLS_client_method(void);
SSL_CTX *SSL_CTX_new(const SSL_METHOD *method);
void SSL_CTX_free(SSL_CTX *context);
void SSL_CTX_set_verify(SSL_CTX *context, int mode, void *callback);
int SSL_CTX_set_default_verify_paths(SSL_CTX *context);
int SSL_CTX_set_min_proto_version(SSL_CTX *context, int version);
SSL *SSL_new(SSL_CTX *context);
void SSL_free(SSL *session);
int SSL_set_fd(SSL *session, int descriptor);
int SSL_set_tlsext_host_name(SSL *session, const char *host);
int SSL_set1_host(SSL *session, const char *host);
int SSL_connect(SSL *session);
int SSL_write(SSL *session, const void *data, int length);
int SSL_read(SSL *session, void *data, int length);
int SSL_pending(const SSL *session);
int SSL_get_error(const SSL *session, int result);
int SSL_shutdown(SSL *session);
long SSL_get_verify_result(const SSL *session);
X509 *SSL_get1_peer_certificate(const SSL *session);
void X509_free(X509 *certificate);
const EVP_MD *EVP_sha256(void);
int X509_digest(const X509 *certificate, const EVP_MD *type, unsigned char *digest,
    unsigned int *length);

#endif
