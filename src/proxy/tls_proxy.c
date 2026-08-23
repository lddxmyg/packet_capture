/*
 * tls_proxy.c - A minimal TLS MITM (interception) proxy.
 *
 * Model: explicit CONNECT proxy (like mitmproxy / Charles in default mode).
 *   1. Client is configured to use this host:port as its HTTP proxy.
 *   2. Client sends "CONNECT host:port HTTP/1.1"; we reply 200.
 *   3. We present a forged certificate for `host` (signed by our CA) to the
 *      client and complete a TLS handshake with it.
 *   4. We open a separate, genuine TLS connection to the real `host:port`.
 *   5. We bridge the two decrypted streams, logging the plaintext in memory.
 *
 * To see plaintext the client must trust our CA (ca.crt). Apps with
 * certificate pinning will refuse (this is universal to MITM proxies).
 *
 * Scope note: only HTTP/1.1 plaintext is cleanly readable today. HTTP/2
 * (binary framing) is dumped as raw bytes and left for a future upgrade.
 */

#ifdef _WIN32
#  include <winsock2.h>
#  include <ws2tcpip.h>
#  include <process.h>   /* _beginthread */
#else
#  include <sys/socket.h>
#  include <netinet/in.h>
#  include <arpa/inet.h>
#  include <netdb.h>
#  include <unistd.h>
#  include <pthread.h>
#endif

#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <openssl/pem.h>
#include <openssl/bio.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>

#include "tls_proxy.h"

/* ------------------------------------------------------------------ */
/* Internal state                                                     */
/* ------------------------------------------------------------------ */

struct TlsProxy {
    TlsProxyConfig cfg;
    X509*          ca_cert;
    EVP_PKEY*      ca_key;
    volatile int   stop;
    int            listen_fd;
    char           ca_cert_path_buf[1024];
    FILE*          log_fp;

    /* 握手/连接失败限流: 同一 host 在 FAIL_LOG_WINDOW 秒内只打印一次,
       避免浏览器批量请求时同一域名反复刷屏。由 fail_lock 保护。 */
#define FAIL_LOG_MAX    32
#define FAIL_LOG_WINDOW 60
    struct { char host[128]; time_t last_ts; unsigned count; } fail_log[FAIL_LOG_MAX];
    int      fail_log_n;
#ifdef _WIN32
    CRITICAL_SECTION fail_lock;
#else
    pthread_mutex_t  fail_lock;
#endif
};

typedef struct {
    TlsProxy* proxy;
    int       client_fd;
    uint32_t  client_ip;    /* host order */
    uint16_t  client_port;
} ConnArg;

/* ------------------------------------------------------------------ */
/* Crypto helpers                                                     */
/* ------------------------------------------------------------------ */

static EVP_PKEY* gen_rsa_key(void) {
    EVP_PKEY_CTX* kctx = EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, NULL);
    if (!kctx) return NULL;
    if (EVP_PKEY_keygen_init(kctx) <= 0) { EVP_PKEY_CTX_free(kctx); return NULL; }
    if (EVP_PKEY_CTX_set_rsa_keygen_bits(kctx, 2048) <= 0) {
        EVP_PKEY_CTX_free(kctx); return NULL;
    }
    EVP_PKEY* pkey = NULL;
    if (EVP_PKEY_keygen(kctx, &pkey) <= 0) { EVP_PKEY_CTX_free(kctx); return NULL; }
    EVP_PKEY_CTX_free(kctx);
    return pkey;
}

static int add_ext(X509* x, int nid, const char* value) {
    X509V3_CTX ctx;
    X509V3_set_ctx_nodb(&ctx);
    X509V3_set_ctx(&ctx, x, x, NULL, NULL, 0);
    X509_EXTENSION* ex = X509V3_EXT_conf_nid(NULL, &ctx, nid, (char*)value);
    if (!ex) return 0;
    int ok = X509_add_ext(x, ex, -1);
    X509_EXTENSION_free(ex);
    return ok;
}

static X509* make_ca_cert(EVP_PKEY* pkey) {
    X509* x = X509_new();
    if (!x) return NULL;
    ASN1_INTEGER_set(X509_get_serialNumber(x), 1);
    X509_gmtime_adj(X509_get_notBefore(x), 0);
    X509_gmtime_adj(X509_get_notAfter(x), 10 * 365 * 24 * 3600);
    X509_set_pubkey(x, pkey);
    X509_NAME* nm = X509_get_subject_name(x);
    X509_NAME_add_entry_by_txt(nm, "CN", MBSTRING_ASC,
                               (const unsigned char*)"MediaDecoder MITM CA",
                               -1, -1, 0);
    X509_set_issuer_name(x, nm);
    add_ext(x, NID_basic_constraints, "critical,CA:TRUE");
    add_ext(x, NID_key_usage, "critical,keyCertSign,cRLSign");
    add_ext(x, NID_subject_key_identifier, "hash");
    if (X509_sign(x, pkey, EVP_sha256()) <= 0) { X509_free(x); return NULL; }
    return x;
}

static X509* make_leaf_cert(EVP_PKEY* leaf_key, EVP_PKEY* ca_pkey,
                            X509* ca_cert, const char* host) {
    X509* x = X509_new();
    if (!x) return NULL;

    static long serial = 2;
    ASN1_INTEGER_set(X509_get_serialNumber(x), serial++);
    X509_gmtime_adj(X509_get_notBefore(x), 0);
    X509_gmtime_adj(X509_get_notAfter(x), 10 * 365 * 24 * 3600);
    X509_set_pubkey(x, leaf_key);

    X509_NAME* nm = X509_get_subject_name(x);
    X509_NAME_add_entry_by_txt(nm, "CN", MBSTRING_ASC,
                               (const unsigned char*)host, -1, -1, 0);
    X509_set_issuer_name(x, X509_get_subject_name(ca_cert));

    add_ext(x, NID_basic_constraints, "CA:FALSE");
    add_ext(x, NID_key_usage, "critical,digitalSignature,keyEncipherment");
    /* Extended Key Usage serverAuth: Chrome/Edge/Firefox require a TLS server
     * certificate to carry EKU serverAuth, otherwise they reject the cert even
     * when the CA is trusted ("connection is not private"). */
    add_ext(x, NID_ext_key_usage, "serverAuth");

    /* Subject Alternative Name (DNS) -- required by modern browsers. */
    GENERAL_NAME* gn = GENERAL_NAME_new();
    if (gn) {
        gn->type = GEN_DNS;
        ASN1_STRING* s = ASN1_STRING_new();
        ASN1_STRING_set(s, host, (int)strlen(host));
        gn->d.dNSName = s;
        STACK_OF(GENERAL_NAME)* san = sk_GENERAL_NAME_new_null();
        sk_GENERAL_NAME_push(san, gn);
        X509_add1_ext_i2d(x, NID_subject_alt_name, san, 0, 0);
        sk_GENERAL_NAME_pop_free(san, GENERAL_NAME_free);
    }

    if (X509_sign(x, ca_pkey, EVP_sha256()) <= 0) { X509_free(x); return NULL; }
    return x;
}

/* Write a PEM-encoded object (X509 cert or EVP_PKEY) to a file via a memory
 * BIO. NOTE: PEM_write_X509/PEM_write_PrivateKey with a FILE* silently fail
 * to write on this OpenSSL 3.x/ucrt64 build, so we go through a memory BIO. */
static int write_pem_file(const void* obj, int is_key, const char* path) {
    BIO* mem = BIO_new(BIO_s_mem());
    if (!mem) return 0;
    int ok = is_key
        ? PEM_write_bio_PrivateKey(mem, (EVP_PKEY*)obj, NULL, NULL, 0, NULL, NULL)
        : PEM_write_bio_X509(mem, (X509*)obj);
    if (!ok) { BIO_free(mem); return 0; }
    char* data = NULL;
    long len = BIO_get_mem_data(mem, &data);
    FILE* f = fopen(path, "wb");
    if (!f) { BIO_free(mem); return 0; }
    size_t w = (len > 0) ? fwrite(data, 1, (size_t)len, f) : 0;
    fclose(f);
    BIO_free(mem);
    return (len > 0 && w == (size_t)len) ? 1 : 0;
}

/* Read a PEM-encoded X509 cert / private key from a file via a memory BIO.
 * NOTE: PEM_read_X509/PEM_read_PrivateKey with a FILE* silently fail on this
 * OpenSSL 3.x/ucrt64 build (same class of bug as the PEM_write FILE* issue),
 * which used to make load_or_gen_ca regenerate the CA on every startup and
 * invalidate any CA installed in the browser trust store. */
static X509* read_x509_file(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > (1 << 20)) { fclose(f); return NULL; }
    unsigned char* buf = (unsigned char*)malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return NULL; }
    fclose(f);
    BIO* bio = BIO_new_mem_buf(buf, (int)sz);
    X509* x = bio ? PEM_read_bio_X509(bio, NULL, NULL, NULL) : NULL;
    if (bio) BIO_free(bio);
    free(buf);
    return x;
}

static EVP_PKEY* read_pkey_file(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > (1 << 20)) { fclose(f); return NULL; }
    unsigned char* buf = (unsigned char*)malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return NULL; }
    fclose(f);
    BIO* bio = BIO_new_mem_buf(buf, (int)sz);
    EVP_PKEY* k = bio ? PEM_read_bio_PrivateKey(bio, NULL, NULL, NULL) : NULL;
    if (bio) BIO_free(bio);
    free(buf);
    return k;
}

static int load_or_gen_ca(TlsProxy* p) {
    /* Try to load an existing CA first (via memory BIO, see above). */
    if (p->cfg.ca_cert_path && p->cfg.ca_key_path) {
        X509*      c = read_x509_file(p->cfg.ca_cert_path);
        EVP_PKEY*  k = c ? read_pkey_file(p->cfg.ca_key_path) : NULL;
        if (c && k) {
            p->ca_cert = c;
            p->ca_key  = k;
            return 1;
        }
        if (c) X509_free(c);
        if (k) EVP_PKEY_free(k);
    }

    /* Otherwise generate a fresh CA and persist it for the user to install. */
    EVP_PKEY* k = gen_rsa_key();
    X509*     c = make_ca_cert(k);
    if (!k || !c) {
        if (k) EVP_PKEY_free(k);
        if (c) X509_free(c);
        return 0;
    }
    p->ca_cert = c;
    p->ca_key  = k;

    if (p->cfg.ca_cert_path && p->cfg.ca_key_path) {
        int ok_c = write_pem_file(c, 0, p->cfg.ca_cert_path);
        int ok_k = write_pem_file(k, 1, p->cfg.ca_key_path);
        if (!ok_c || !ok_k) {
            fprintf(stderr, "tls_proxy: warning: could not write CA files\n");
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Network helpers                                                    */
/* ------------------------------------------------------------------ */

static int make_listen_socket(int port, int backlog) {
#ifdef _WIN32
    int fd = (int)socket(AF_INET, SOCK_STREAM, 0);
#else
    int fd = socket(AF_INET, SOCK_STREAM, 0);
#endif
    if (fd < 0) return -1;
#ifndef _WIN32
    /* POSIX: SO_REUSEADDR only allows rebinding during TIME_WAIT (benign).
     * Windows deliberately NOT set: there SO_REUSEADDR means "allow multiple
     * sockets bound to the same port", so a second proxy instance would
     * "succeed" at listen() while silently receiving no connections (a ghost
     * listener). We want bind() to fail loudly on a port conflict instead. */
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof(yes));
#endif

    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family      = AF_INET;
    a.sin_addr.s_addr = INADDR_ANY;
    a.sin_port        = htons((uint16_t)port);

    if (bind(fd, (struct sockaddr*)&a, sizeof a) < 0) { closesocket(fd); return -1; }
    if (listen(fd, backlog) < 0) { closesocket(fd); return -1; }
    return fd;
}

static int connect_to(const char* host, int port,
                      uint32_t* out_server_ip, uint16_t* out_server_port) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    /* IPv4-only: the capture/SessionManager world is IPv4 (uint32 addresses),
     * and out_server_ip can only hold an IPv4 address. If a hostname resolves
     * to IPv6 first (common for example.com / baidu.com), AF_UNSPEC would pick
     * it and leave out_server_ip at 0. */
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    char portstr[16];
    snprintf(portstr, sizeof portstr, "%d", port);
    if (getaddrinfo(host, portstr, &hints, &res) != 0) return -1;

    int fd = -1;
    for (struct addrinfo* r = res; r; r = r->ai_next) {
        fd = (int)socket(r->ai_family, r->ai_socktype, r->ai_protocol);
        if (fd < 0) continue;
        if (connect(fd, r->ai_addr, (int)r->ai_addrlen) == 0) {
            if (out_server_ip && out_server_port && r->ai_family == AF_INET) {
                struct sockaddr_in* s = (struct sockaddr_in*)r->ai_addr;
                *out_server_ip   = ntohl(s->sin_addr.s_addr);
                *out_server_port = ntohs(s->sin_port);
            }
            break;
        }
        closesocket(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

/* Read the client's first HTTP line(s) up to the terminating blank line,
 * so we can parse the CONNECT request. Times out after 10s. */
static int read_request_headers(int fd, char* buf, size_t bufsz) {
#ifdef _WIN32
    int to = 10000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof to);
#endif
    size_t total = 0;
    while (total < bufsz - 1) {
        char c;
        int n = recv(fd, &c, 1, 0);
        if (n <= 0) return -1;
        buf[total++] = c;
        if (total >= 4 &&
            buf[total - 4] == '\r' && buf[total - 3] == '\n' &&
            buf[total - 2] == '\r' && buf[total - 1] == '\n') {
            break;
        }
    }
    buf[total] = '\0';
    return (int)total;
}

static int parse_connect(const char* req, char* host, size_t hostsz, int* port) {
    if (strncasecmp(req, "CONNECT ", 8) != 0) return 0;
    const char* p  = req + 8;
    const char* sp = strchr(p, ' ');
    if (!sp) return 0;
    size_t len = (size_t)(sp - p);
    if (len >= hostsz) return 0;
    memcpy(host, p, len);
    host[len] = '\0';

    char* colon = strrchr(host, ':');
    if (colon) {
        *port = atoi(colon + 1);
        *colon = '\0';
    } else {
        *port = 443;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* SSL context builders                                               */
/* ------------------------------------------------------------------ */

static SSL_CTX* make_server_ctx(TlsProxy* p, const char* host) {
    SSL_CTX* ctx = SSL_CTX_new(TLS_server_method());
    if (!ctx) return NULL;
    SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);

    EVP_PKEY* leaf_key = gen_rsa_key();
    X509*     leaf     = make_leaf_cert(leaf_key, p->ca_key, p->ca_cert, host);
    if (!leaf) {
        EVP_PKEY_free(leaf_key);
        SSL_CTX_free(ctx);
        return NULL;
    }
    SSL_CTX_use_certificate(ctx, leaf);
    SSL_CTX_use_PrivateKey(ctx, leaf_key);
    X509_free(leaf);
    EVP_PKEY_free(leaf_key);
    return ctx;
}

static SSL_CTX* make_client_ctx(TlsProxy* p) {
    SSL_CTX* ctx = SSL_CTX_new(TLS_client_method());
    if (!ctx) return NULL;
    if (p->cfg.verify_upstream) {
        SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
        SSL_CTX_set_default_verify_paths(ctx);
    } else {
        SSL_CTX_set_verify(ctx, SSL_VERIFY_NONE, NULL);
    }
    return ctx;
}

/* ------------------------------------------------------------------ */
/* Bridging + logging                                                 */
/* ------------------------------------------------------------------ */

static int ssl_may_retry(SSL* s, int r) {
    int e = SSL_get_error(s, r);
    if (e == SSL_ERROR_WANT_READ  || e == SSL_ERROR_WANT_WRITE) return 1;
    return 0; /* ZERO_RETURN / SYSCALL / SSL / anything else -> give up */
}

static int ssl_write_all(SSL* s, const uint8_t* buf, size_t len) {
    size_t off = 0;
    while (off < len) {
        int w = SSL_write(s, buf + off, (int)(len - off));
        if (w <= 0) {
            int e = SSL_get_error(s, w);
            if (e == SSL_ERROR_WANT_WRITE || e == SSL_ERROR_WANT_READ) continue;
            return -1;
        }
        off += (size_t)w;
    }
    return 0;
}

static void log_plaintext(TlsProxy* p, const char* host, int dir,
                          uint32_t client_ip, uint16_t client_port,
                          uint32_t server_ip, uint16_t server_port,
                          const uint8_t* data, size_t len) {
    const char* tag = (dir == TLS_PROXY_DIR_REQUEST) ? ">>REQ " : "<<RESP";

    if (p->log_fp) {
        fprintf(p->log_fp, "[%s] %s (%zu bytes)\n", tag, host, len);
        fwrite(data, 1, len, p->log_fp);
        fputc('\n', p->log_fp);
        fflush(p->log_fp);
    }

    if (p->cfg.on_plaintext) {
        p->cfg.on_plaintext(host, dir, client_ip, client_port,
                            server_ip, server_port, data, len,
                            p->cfg.user_data);
    } else {
        printf("[%s] %s (%zu bytes)\n", tag, host, len);
        size_t shown = (len < 256) ? len : 256;
        for (size_t i = 0; i < shown; i++) {
            unsigned char c = data[i];
            if (c >= 32 && c < 127)      putchar(c);
            else if (c == '\n' || c == '\r' || c == '\t') putchar(c);
            else                          putchar('.');
        }
        putchar('\n');
        fflush(stdout);
    }
}

static void bridge(TlsProxy* p, const char* host,
                   int client_fd, int server_fd,
                   SSL* client_ssl, SSL* server_ssl,
                   uint32_t client_ip, uint16_t client_port,
                   uint32_t server_ip, uint16_t server_port) {
    uint8_t buf[16384];
    while (!p->stop) {
#ifdef _WIN32
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET((SOCKET)client_fd, &rfds);
        FD_SET((SOCKET)server_fd, &rfds);
        struct timeval tv; tv.tv_sec = 1; tv.tv_usec = 0;
        int maxfd = (client_fd > server_fd ? client_fd : server_fd) + 1;
        int n = select(maxfd, &rfds, NULL, NULL, &tv);
#else
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(client_fd, &rfds);
        FD_SET(server_fd, &rfds);
        struct timeval tv; tv.tv_sec = 1; tv.tv_usec = 0;
        int maxfd = (client_fd > server_fd ? client_fd : server_fd) + 1;
        int n = select(maxfd, &rfds, NULL, NULL, &tv);
#endif
        if (n < 0) { if (p->stop) break; else continue; }
        if (n == 0) continue;

        if (FD_ISSET((SOCKET)client_fd, &rfds)) {
            int r = SSL_read(client_ssl, buf, sizeof buf);
            if (r > 0) {
                log_plaintext(p, host, TLS_PROXY_DIR_REQUEST,
                              client_ip, client_port, server_ip, server_port,
                              buf, (size_t)r);
                ssl_write_all(server_ssl, buf, (size_t)r);
            } else if (!ssl_may_retry(client_ssl, r)) {
                break;
            }
        }
        if (FD_ISSET((SOCKET)server_fd, &rfds)) {
            int r = SSL_read(server_ssl, buf, sizeof buf);
            if (r > 0) {
                log_plaintext(p, host, TLS_PROXY_DIR_RESPONSE,
                              client_ip, client_port, server_ip, server_port,
                              buf, (size_t)r);
                ssl_write_all(client_ssl, buf, (size_t)r);
            } else if (!ssl_may_retry(server_ssl, r)) {
                break;
            }
        }
    }

    SSL_shutdown(client_ssl);
    SSL_shutdown(server_ssl);
    SSL_free(client_ssl);
    SSL_free(server_ssl);
    closesocket(client_fd);
    closesocket(server_fd);
}

/* ------------------------------------------------------------------ */
/* Per-connection handling                                            */
/* ------------------------------------------------------------------ */

/* 握手/连接失败限流打印: 同一 host 在 FAIL_LOG_WINDOW 秒内只打印一次,
   浏览器批量并发请求时避免同一域名反复刷屏; 重复次数在下次打印时附上。 */
static void log_fail(TlsProxy* p, const char* host, const char* what) {
    if (!p || !host) return;
    time_t now = time(NULL);
#ifdef _WIN32
    EnterCriticalSection(&p->fail_lock);
#else
    pthread_mutex_lock(&p->fail_lock);
#endif
    int found = -1;
    for (int i = 0; i < p->fail_log_n; i++) {
        if (strcmp(p->fail_log[i].host, host) == 0) { found = i; break; }
    }

    char msg[512];
    int  print = 1;
    if (found >= 0) {
        p->fail_log[found].count++;
        if (now - p->fail_log[found].last_ts < FAIL_LOG_WINDOW) {
            print = 0;   /* 窗口内: 只计数, 静默 */
        } else {
            snprintf(msg, sizeof(msg), "tls_proxy: %s for %s (suppressed %u repeats in 60s)",
                     what, host, p->fail_log[found].count);
            p->fail_log[found].last_ts = now;
            p->fail_log[found].count = 0;
        }
    } else if (p->fail_log_n < FAIL_LOG_MAX) {
        strncpy(p->fail_log[p->fail_log_n].host, host,
                sizeof(p->fail_log[0].host) - 1);
        p->fail_log[p->fail_log_n].last_ts = now;
        p->fail_log[p->fail_log_n].count = 0;
        p->fail_log_n++;
        snprintf(msg, sizeof(msg), "tls_proxy: %s for %s", what, host);
    } else {
        snprintf(msg, sizeof(msg), "tls_proxy: %s for %s", what, host);
    }
    if (print) fprintf(stderr, "%s\n", msg);

#ifdef _WIN32
    LeaveCriticalSection(&p->fail_lock);
#else
    pthread_mutex_unlock(&p->fail_lock);
#endif
}

static void handle_client(TlsProxy* p, int client_fd,
                          uint32_t client_ip, uint16_t client_port) {
    char req[4096];
    int n = read_request_headers(client_fd, req, sizeof req);
    if (n <= 0) { closesocket(client_fd); return; }

    char host[256];
    int  port = 443;
    if (!parse_connect(req, host, sizeof host, &port)) {
        /* Only explicit CONNECT proxy mode is supported in this MVP. */
        const char* msg = "HTTP/1.1 405 Proxy Requires CONNECT\r\n\r\n";
        send(client_fd, msg, (int)strlen(msg), 0);
        closesocket(client_fd);
        return;
    }

    const char* ok = "HTTP/1.1 200 Connection Established\r\n\r\n";
    send(client_fd, ok, (int)strlen(ok), 0);

    uint32_t server_ip = 0;
    uint16_t server_port = (uint16_t)port;
    int server_fd = connect_to(host, port, &server_ip, &server_port);
    if (server_fd < 0) {
        log_fail(p, host, "cannot connect to upstream");
        closesocket(client_fd);
        return;
    }

    SSL_CTX* sctx = make_server_ctx(p, host);
    SSL_CTX* cctx = make_client_ctx(p);
    if (!sctx || !cctx) {
        if (sctx) SSL_CTX_free(sctx);
        if (cctx) SSL_CTX_free(cctx);
        closesocket(client_fd);
        closesocket(server_fd);
        return;
    }

    SSL* client_ssl = SSL_new(sctx);
    SSL* server_ssl = SSL_new(cctx);
    SSL_set_fd(client_ssl, client_fd);
    SSL_set_fd(server_ssl, server_fd);
    SSL_set_tlsext_host_name(server_ssl, host);

    int r_client = SSL_accept(client_ssl);
    int r_server = 0;
    if (r_client > 0) {
        r_server = SSL_connect(server_ssl);
    }

    if (r_client > 0 && r_server > 0) {
        bridge(p, host, client_fd, server_fd, client_ssl, server_ssl,
               client_ip, client_port, server_ip, server_port);
    } else {
        if (r_client <= 0) {
            /* 客户端侧握手失败: 最常见原因是浏览器未信任代理 CA, 拒绝伪造
               证书后发 fatal alert (SSL_ERROR_SSL)。给出可操作的提示。 */
            int e = SSL_get_error(client_ssl, r_client);
            if (e == SSL_ERROR_SSL) {
                log_fail(p, host, "client TLS handshake failed (browser rejected the "
                                  "forged cert - install mitm_ca.crt into the browser "
                                  "trust store and restart the browser)");
            } else {
                log_fail(p, host, "client TLS handshake failed");
            }
        } else {
            log_fail(p, host, "upstream TLS handshake failed");
        }
        SSL_shutdown(client_ssl);
        SSL_shutdown(server_ssl);
        SSL_free(client_ssl);
        SSL_free(server_ssl);
        closesocket(client_fd);
        closesocket(server_fd);
    }

    SSL_CTX_free(sctx);
    SSL_CTX_free(cctx);
}

#ifdef _WIN32
static void __cdecl handle_client_thread(void* arg) {
    ConnArg* a = (ConnArg*)arg;
    handle_client(a->proxy, a->client_fd, a->client_ip, a->client_port);
    free(a);
}
#else
static void* handle_client_thread(void* arg) {
    ConnArg* a = (ConnArg*)arg;
    handle_client(a->proxy, a->client_fd, a->client_ip, a->client_port);
    free(a);
    return NULL;
}
#endif

/* ------------------------------------------------------------------ */
/* Public API                                                         */
/* ------------------------------------------------------------------ */

TlsProxy* tls_proxy_create(const TlsProxyConfig* config) {
    TlsProxy* p = (TlsProxy*)calloc(1, sizeof *p);
    if (!p) return NULL;
    p->listen_fd = -1;
    if (config) p->cfg = *config;
    if (p->cfg.listen_port <= 0)    p->cfg.listen_port = 8080;
    if (p->cfg.listen_backlog <= 0) p->cfg.listen_backlog = 16;

#ifdef _WIN32
    InitializeCriticalSection(&p->fail_lock);
#else
    pthread_mutex_init(&p->fail_lock, NULL);
#endif

    if (p->cfg.log_file && *p->cfg.log_file) {
        p->log_fp = fopen(p->cfg.log_file, "ab");
        if (!p->log_fp) fprintf(stderr, "tls_proxy: cannot open log file %s\n",
                                p->cfg.log_file);
    }

    OPENSSL_init_ssl(OPENSSL_INIT_SSL_DEFAULT, NULL);

    if (!load_or_gen_ca(p)) {
        tls_proxy_destroy(p);
        return NULL;
    }
    if (p->cfg.ca_cert_path) {
        strncpy(p->ca_cert_path_buf, p->cfg.ca_cert_path,
                sizeof p->ca_cert_path_buf - 1);
    }

#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        tls_proxy_destroy(p);
        return NULL;
    }
#endif

    /* Bind + listen NOW so a port conflict fails loudly at create() time,
     * instead of the caller printing "proxy running" and a worker thread
     * failing silently afterwards (a ghost listener). */
    p->listen_fd = make_listen_socket(p->cfg.listen_port, p->cfg.listen_backlog);
    if (p->listen_fd < 0) {
        fprintf(stderr, "tls_proxy: cannot listen on port %d\n", p->cfg.listen_port);
        tls_proxy_destroy(p);
        return NULL;
    }
    return p;
}

int tls_proxy_run(TlsProxy* p) {
    if (!p) return -1;

    printf("TLS MITM proxy listening on 0.0.0.0:%d (CA: %s)\n",
           p->cfg.listen_port,
           p->cfg.ca_cert_path ? p->cfg.ca_cert_path : "<generated in-memory>");
    fflush(stdout);

    while (!p->stop) {
        struct sockaddr_in cli;
        socklen_t clen = sizeof cli;
        int cfd = (int)accept(p->listen_fd, (struct sockaddr*)&cli, &clen);
        if (cfd < 0) { if (p->stop) break; else continue; }

        ConnArg* a = (ConnArg*)malloc(sizeof *a);
        if (!a) { closesocket(cfd); continue; }
        a->proxy      = p;
        a->client_fd  = cfd;
        a->client_ip  = ntohl(cli.sin_addr.s_addr);
        a->client_port = ntohs(cli.sin_port);

#ifdef _WIN32
        uintptr_t h = _beginthread(handle_client_thread, 0, a);
        if (h == (uintptr_t)-1) { free(a); closesocket(cfd); }
        else CloseHandle((HANDLE)h);
#else
        pthread_t tid;
        if (pthread_create(&tid, NULL, handle_client_thread, a) != 0) {
            free(a); closesocket(cfd);
        } else {
            pthread_detach(tid);
        }
#endif
    }

    closesocket(p->listen_fd);
    p->listen_fd = -1;
    return 0;
}

void tls_proxy_stop(TlsProxy* p) {
    if (p) p->stop = 1;
}

void tls_proxy_destroy(TlsProxy* p) {
    if (!p) return;
    if (p->listen_fd >= 0) closesocket(p->listen_fd);
#ifdef _WIN32
    DeleteCriticalSection(&p->fail_lock);
#else
    pthread_mutex_destroy(&p->fail_lock);
#endif
    if (p->ca_cert) X509_free(p->ca_cert);
    if (p->ca_key)  EVP_PKEY_free(p->ca_key);
    if (p->log_fp)  fclose(p->log_fp);
    free(p);
}

const char* tls_proxy_ca_cert_path(const TlsProxy* p) {
    return (p && p->ca_cert_path_buf[0]) ? p->ca_cert_path_buf : NULL;
}
