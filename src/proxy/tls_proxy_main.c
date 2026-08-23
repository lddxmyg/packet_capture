/*
 * tls_proxy_main.c - Command-line entry point for the TLS MITM proxy.
 *
 * Usage:
 *   tls_proxy [-p port] [-c ca.crt] [-k ca.key] [-l logfile] [-v] [-h]
 *
 * Workflow for the user:
 *   1. Run it; a CA (ca.crt / ca.key) is generated on first launch.
 *   2. Install ca.crt into the OS/browser trust store.
 *   3. Point the client's HTTP proxy at 127.0.0.1:<port>.
 *   4. HTTPS traffic is decrypted and its plaintext is logged.
 */

#include "tls_proxy.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#  include <signal.h>
#else
#  include <signal.h>
#  include <unistd.h>
#endif

static TlsProxy* g_proxy = NULL;

static void on_signal(int sig) {
    (void)sig;
    if (g_proxy) tls_proxy_stop(g_proxy);
}

/* Default callback: echo decrypted plaintext to stdout. */
static void default_plaintext_cb(const char* host, int dir,
                                 uint32_t client_ip, uint16_t client_port,
                                 uint32_t server_ip, uint16_t server_port,
                                 const uint8_t* data, size_t len, void* ud) {
    (void)ud;
    (void)client_ip; (void)client_port; (void)server_ip; (void)server_port;
    const char* tag = (dir == TLS_PROXY_DIR_REQUEST) ? ">> REQ " : "<< RESP";
    printf("%s %s (%zu bytes)\n", tag, host, len);
    fwrite(data, 1, len, stdout);
    fputc('\n', stdout);
    fflush(stdout);
}

static void usage(const char* name) {
    printf("Usage: %s [-p port] [-c ca.crt] [-k ca.key] [-l logfile] [-v] [-h]\n",
           name);
    printf("  -p port      listen port (default 8080)\n");
    printf("  -c ca.crt    CA cert path (generated if missing)\n");
    printf("  -k ca.key    CA key path (generated if missing)\n");
    printf("  -l logfile   append decrypted plaintext to this file\n");
    printf("  -v           verify the upstream server certificate\n");
    printf("  -h           show this help\n");
    printf("\nInstall ca.crt into the client trust store to intercept HTTPS.\n");
    printf("Apps with certificate pinning will refuse the MITM cert (by design).\n");
}

int main(int argc, char** argv) {
    TlsProxyConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.listen_port    = 8080;
    cfg.verify_upstream = 0;
    cfg.on_plaintext   = default_plaintext_cb;

    const char* ca_crt = "ca.crt";
    const char* ca_key = "ca.key";

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-p") == 0 && i + 1 < argc) {
            cfg.listen_port = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) {
            ca_crt = argv[++i];
        } else if (strcmp(argv[i], "-k") == 0 && i + 1 < argc) {
            ca_key = argv[++i];
        } else if (strcmp(argv[i], "-l") == 0 && i + 1 < argc) {
            cfg.log_file = argv[++i];
        } else if (strcmp(argv[i], "-v") == 0) {
            cfg.verify_upstream = 1;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Unknown argument: %s\n", argv[i]);
            usage(argv[0]);
            return 1;
        }
    }
    cfg.ca_cert_path = ca_crt;
    cfg.ca_key_path  = ca_key;

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    TlsProxy* proxy = tls_proxy_create(&cfg);
    if (!proxy) {
        fprintf(stderr, "Failed to create TLS proxy (OpenSSL / CA error)\n");
        return 1;
    }
    g_proxy = proxy;

    printf("TLS MITM proxy ready.\n");
    printf("  CA cert : %s\n",
           tls_proxy_ca_cert_path(proxy) ? tls_proxy_ca_cert_path(proxy) : "(in-memory)");
    printf("  Listen  : 127.0.0.1:%d\n", cfg.listen_port);
    if (cfg.verify_upstream)
        printf("  Upstream: certificate verification ENABLED\n");
    else
        printf("  Upstream: certificate verification DISABLED (MVP default)\n");
    if (cfg.log_file)
        printf("  Log file: %s\n", cfg.log_file);
    printf("Install the CA cert into the client trust store, then set the\n");
    printf("client HTTP proxy to 127.0.0.1:%d. Press Ctrl+C to stop.\n",
           cfg.listen_port);
    fflush(stdout);

    int r = tls_proxy_run(proxy);
    tls_proxy_destroy(proxy);
    printf("TLS MITM proxy stopped.\n");
    return (r == 0) ? 0 : 1;
}
