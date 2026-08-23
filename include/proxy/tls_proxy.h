#ifndef TLS_PROXY_H
#define TLS_PROXY_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Direction of intercepted plaintext. */
#define TLS_PROXY_DIR_REQUEST  0  /* client -> server (e.g. HTTP request) */
#define TLS_PROXY_DIR_RESPONSE 1  /* server -> client (e.g. HTTP response) */

/*
 * Called for every chunk of decrypted plaintext intercepted by the proxy.
 *   host        : target host the connection was made to
 *   dir         : TLS_PROXY_DIR_REQUEST or TLS_PROXY_DIR_RESPONSE
 *   client_ip   : browser/HTTP-client IPv4 (host order), 0 if unknown
 *   client_port : browser/HTTP-client port
 *   server_ip   : real upstream server IPv4 (host order), 0 if unknown
 *   server_port : real upstream server port (usually 443)
 *   data/len    : decrypted bytes (NOT NUL-terminated)
 *   user_data   : opaque pointer from TlsProxyConfig
 *
 * The five-tuple lets the caller reconstruct a real (client <-> server)
 * session so decrypted TLS can be fed into an external analysis pipeline
 * (e.g. a packet-capture session manager) as if it had been captured.
 */
typedef void (*TlsProxyPlaintextCallback)(const char* host,
                                          int dir,
                                          uint32_t client_ip,
                                          uint16_t client_port,
                                          uint32_t server_ip,
                                          uint16_t server_port,
                                          const uint8_t* data,
                                          size_t len,
                                          void* user_data);

typedef struct {
    int    listen_port;       /* TCP port to listen on (default 8080) */
    const char* ca_cert_path; /* CA cert PEM; generated + written if missing */
    const char* ca_key_path;  /* CA key PEM; generated + written if missing */
    int    listen_backlog;    /* listen() backlog (default 16) */
    int    verify_upstream;   /* 0: do not verify real server (MVP), 1: verify */
    const char* log_file;     /* optional; decrypted plaintext appended here */
    TlsProxyPlaintextCallback on_plaintext;
    void*  user_data;
} TlsProxyConfig;

typedef struct TlsProxy TlsProxy;

/* Create a proxy from config. Loads or generates the CA. Returns NULL on error. */
TlsProxy* tls_proxy_create(const TlsProxyConfig* config);

/* Run the accept loop. Blocks until tls_proxy_stop() is called (e.g. from a
 * signal handler) or a fatal error occurs. Returns 0 on clean exit, -1 on err. */
int tls_proxy_run(TlsProxy* proxy);

/* Request the accept loop to stop. */
void tls_proxy_stop(TlsProxy* proxy);

/* Destroy proxy and free all resources (call after tls_proxy_run returns). */
void tls_proxy_destroy(TlsProxy* proxy);

/* Path to the CA cert (for the user to install into the client trust store). */
const char* tls_proxy_ca_cert_path(const TlsProxy* proxy);

#ifdef __cplusplus
}
#endif

#endif /* TLS_PROXY_H */
