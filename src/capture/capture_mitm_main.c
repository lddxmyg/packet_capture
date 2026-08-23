/*
 * capture_mitm_main.c - Unified packet-capture + TLS MITM proxy.
 *
 * This is the "full merge" of the capture program and the TLS interception
 * proxy into a single tool with a single analysis pipeline:
 *
 *   - The Npcap capture engine feeds raw packets into a thread-safe queue.
 *   - The TLS MITM proxy decrypts HTTPS and feeds the recovered plaintext
 *     (tagged with the real client/server 5-tuple) into the SAME queue.
 *   - A single engine thread (the only owner of the SessionManager) drains
 *     the queue and runs every item through the exact same decoder pipeline
 *     the capture program uses (protocol_dispatcher -> SessionManager ->
 *     ProtocolStream -> decoders). Decrypted HTTPS therefore shows up in the
 *     same flow table / protocol hierarchy / JSON export as real captures.
 *
 * Threading invariant (inherited from the capture program): the SessionManager
 * is accessed by exactly one thread. Capture threads and proxy worker threads
 * never touch it directly; they only enqueue.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <signal.h>
#include <time.h>

#ifdef _WIN32
#  include <winsock2.h>
#  include <ws2tcpip.h>
#  include <windows.h>
#  include <process.h>   /* _beginthread */
#else
#  include <arpa/inet.h>
#  include <netinet/in.h>
#  include <unistd.h>
#  include <pthread.h>
#endif

#include "packet_capture.h"
#include "protocol_dispatcher.h"
#include "session_manager.h"
#include "tls_proxy.h"
#include "memory_stats.h"
#include "language_mode.h"

/* ---------------------------------------------------------------- */
/* Portable mutex + thread helpers                                   */
/* ---------------------------------------------------------------- */
#ifdef _WIN32
typedef CRITICAL_SECTION MitmMutex;
#  define MQ_INIT(m)   InitializeCriticalSection(m)
#  define MQ_LOCK(m)   EnterCriticalSection(m)
#  define MQ_UNLOCK(m) LeaveCriticalSection(m)
#  define MQ_DESTROY(m) DeleteCriticalSection(m)
#  define MITM_SLEEP(ms) Sleep(ms)
#else
typedef pthread_mutex_t MitmMutex;
#  define MQ_INIT(m)   pthread_mutex_init(m, NULL)
#  define MQ_LOCK(m)   pthread_mutex_lock(m)
#  define MQ_UNLOCK(m) pthread_mutex_unlock(m)
#  define MQ_DESTROY(m) pthread_mutex_destroy(m)
#  define MITM_SLEEP(ms) usleep((useconds_t)(ms) * 1000)
#endif

/* ---------------------------------------------------------------- */
/* Work queue (capture packets + decrypted TLS chunks)               */
/* ---------------------------------------------------------------- */
typedef struct MitmWorkItem {
    int       kind;            /* 0 = captured packet, 1 = decrypted TLS */
    uint32_t  src_ip, dst_ip;
    uint16_t  src_port, dst_port;
    uint8_t   transport;       /* IP_PROTO_TCP / UDP */
    uint8_t   tcp_flags;
    const char* app_protocol;  /* for decrypted TLS (set to "http") */
    uint8_t*  payload;         /* owned copy */
    size_t    payload_len;
    bool      is_final;
    struct MitmWorkItem* next;
} MitmWorkItem;

typedef struct {
    MitmWorkItem* head;
    MitmWorkItem* tail;
    MitmMutex     lock;
} MitmQueue;

static void queue_init(MitmQueue* q) {
    q->head = q->tail = NULL;
    MQ_INIT(&q->lock);
}
static void queue_push(MitmQueue* q, MitmWorkItem* it) {
    it->next = NULL;
    MQ_LOCK(&q->lock);
    if (q->tail) q->tail->next = it; else q->head = it;
    q->tail = it;
    MQ_UNLOCK(&q->lock);
}
static MitmWorkItem* queue_pop_all(MitmQueue* q) {
    MQ_LOCK(&q->lock);
    MitmWorkItem* h = q->head;
    q->head = q->tail = NULL;
    MQ_UNLOCK(&q->lock);
    return h;
}
static void queue_free_chain(MitmWorkItem* h) {
    while (h) {
        MitmWorkItem* n = h->next;
        free(h->payload);
        free(h);
        h = n;
    }
}

/* ---------------------------------------------------------------- */
/* Globals                                                           */
/* ---------------------------------------------------------------- */
static volatile bool       g_running    = false;
static MitmQueue           g_queue;
static TlsProxy*           g_proxy      = NULL;
static PacketCapture*      g_capture    = NULL;
static ProtocolDispatcher* g_dispatcher = NULL;

#ifdef _WIN32
static uintptr_t g_proxy_thr = 0;
static uintptr_t g_capture_thr = 0;
#else
static pthread_t g_proxy_thr;
static pthread_t g_capture_thr;
static bool      g_has_proxy_thr = false;
static bool      g_has_capture_thr = false;
#endif

/* ---------------------------------------------------------------- */
/* Formatting helpers (mirror capture_main.c)                        */
/* ---------------------------------------------------------------- */
static const char* format_ipv4(uint32_t ip) {
    static char buf[4][32];
    static int idx = 0;
    char* b = buf[idx];
    idx = (idx + 1) % (int)(sizeof(buf) / sizeof(buf[0]));
    snprintf(b, sizeof(buf[0]), "%u.%u.%u.%u",
             (ip >> 24) & 0xFF, (ip >> 16) & 0xFF,
             (ip >> 8) & 0xFF, ip & 0xFF);
    return b;
}

static const char* format_bytes(uint64_t bytes) {
    static char buf[32];
    if (bytes >= 1073741824ULL)
        snprintf(buf, sizeof(buf), "%.2f GB", (double)bytes / 1073741824.0);
    else if (bytes >= 1048576ULL)
        snprintf(buf, sizeof(buf), "%.2f MB", (double)bytes / 1048576.0);
    else if (bytes >= 1024ULL)
        snprintf(buf, sizeof(buf), "%.2f KB", (double)bytes / 1024.0);
    else
        snprintf(buf, sizeof(buf), "%llu B", (unsigned long long)bytes);
    return buf;
}

/* ---------------------------------------------------------------- */
/* Callbacks (producer side: never touch SessionManager)             */
/* ---------------------------------------------------------------- */
static void proxy_plaintext_cb(const char* host, int dir,
                               uint32_t client_ip, uint16_t client_port,
                               uint32_t server_ip, uint16_t server_port,
                               const uint8_t* data, size_t len, void* ud) {
    (void)host;
    MitmQueue* q = (MitmQueue*)ud;
    MitmWorkItem* it = (MitmWorkItem*)calloc(1, sizeof *it);
    if (!it) return;
    it->kind = 1;
    it->app_protocol = "http";   /* decrypted TLS carries HTTP; reuse http decoder */
    it->transport = IP_PROTO_TCP;
    it->tcp_flags = 0;
    it->is_final = false;

    /* Map proxy direction onto the real client<->server 5-tuple so the
     * injected session looks like a genuine (browser <-> server:443) flow. */
    if (dir == TLS_PROXY_DIR_REQUEST) {
        it->src_ip = client_ip; it->src_port = client_port;
        it->dst_ip = server_ip; it->dst_port = server_port;
    } else {
        it->src_ip = server_ip; it->src_port = server_port;
        it->dst_ip = client_ip; it->dst_port = client_port;
    }
    if (len > 0) {
        it->payload = (uint8_t*)malloc(len);
        if (it->payload) { memcpy(it->payload, data, len); it->payload_len = len; }
    }
    queue_push(q, it);
}

static void capture_packet_cb(const CapturedPacket* packet, void* ud) {
    MitmQueue* q = (MitmQueue*)ud;
    MitmWorkItem* it = (MitmWorkItem*)calloc(1, sizeof *it);
    if (!it) return;
    it->kind        = 0;
    it->src_ip      = packet->src_ip;
    it->src_port    = packet->src_port;
    it->dst_ip      = packet->dst_ip;
    it->dst_port    = packet->dst_port;
    it->transport   = packet->ip_protocol;
    it->tcp_flags   = packet->tcp_flags;
    it->is_final    = (packet->ip_protocol != IP_PROTO_TCP);
    if (packet->payload_length > 0) {
        it->payload = (uint8_t*)malloc(packet->payload_length);
        if (it->payload) {
            memcpy(it->payload, packet->payload, packet->payload_length);
            it->payload_len = packet->payload_length;
        }
    }
    queue_push(q, it);
}

/* ---------------------------------------------------------------- */
/* Engine: the ONLY thread that touches the SessionManager           */
/* ---------------------------------------------------------------- */
static void engine_process(MitmWorkItem* batch) {
    SessionManager* mgr = protocol_dispatcher_get_session_manager(g_dispatcher);
    for (MitmWorkItem* it = batch; it; it = it->next) {
        if (it->kind == 0) {
            /* Real captured packet: let the dispatcher map by port. */
            CapturedPacket cp;
            memset(&cp, 0, sizeof cp);
            cp.src_ip          = it->src_ip;
            cp.src_port        = it->src_port;
            cp.dst_ip          = it->dst_ip;
            cp.dst_port        = it->dst_port;
            cp.ip_protocol     = it->transport;
            cp.tcp_flags       = it->tcp_flags;
            cp.is_ipv6         = 0;
            cp.payload         = it->payload;
            cp.payload_length  = it->payload_len;
            protocol_dispatcher_dispatch_ex(g_dispatcher, &cp, NULL);
        } else {
            /* Decrypted TLS: feed the SessionManager directly as "http". */
            PacketInfo pi;
            memset(&pi, 0, sizeof pi);
            pi.src_ip            = it->src_ip;
            pi.src_port          = it->src_port;
            pi.dst_ip            = it->dst_ip;
            pi.dst_port          = it->dst_port;
            pi.transport_protocol = it->transport;
            pi.tcp_flags         = it->tcp_flags;
            pi.app_protocol      = it->app_protocol;
            pi.payload           = it->payload;
            pi.payload_length    = it->payload_len;
            pi.is_final          = it->is_final;
            session_manager_process_packet(mgr, &pi);
        }
    }
}

/* ---------------------------------------------------------------- */
/* Output (flow table + protocol hierarchy + JSON)                   */
/* ---------------------------------------------------------------- */
typedef struct { int index; } FlowCtx;

static void print_flow_entry(const ProtocolSession* s, void* ud) {
    FlowCtx* ctx = (FlowCtx*)ud;
    uint32_t sip = s->initiator_ip;
    uint16_t sport = s->initiator_port;
    uint32_t dip = (s->key.src_ip == sip) ? s->key.dst_ip : s->key.src_ip;
    uint16_t dport = (s->key.src_port == sport) ? s->key.dst_port : s->key.src_port;
    const char* proto = (s->streams && s->streams->protocol_name[0])
                        ? s->streams->protocol_name : "???";
    const char* transport = (s->key.protocol == IP_PROTO_TCP) ? "TCP" : "UDP";
    time_t age = time(NULL) - s->created_time;
    time_t idle = time(NULL) - s->last_active_time;
    printf("  %-4d %-6s %-5s %15s:%-5u -> %15s:%-5u  pk=%-6llu  b=%-8s  req=%-4llu rsp=%-4llu age=%lds\n",
           ctx->index, proto, transport,
           format_ipv4(sip), sport, format_ipv4(dip), dport,
           (unsigned long long)s->packet_count,
           format_bytes(s->byte_count),
           (unsigned long long)s->req_packets,
           (unsigned long long)s->rsp_packets,
           (long)age, (long)idle);
    ctx->index++;
}

static void print_flow_table(void) {
    SessionManager* mgr = protocol_dispatcher_get_session_manager(g_dispatcher);
    size_t count = session_manager_session_count(mgr);
    printf("\n=== Flow Table (%zu sessions) ===\n", count);
    printf("  %-4s %-6s %-5s %15s:%-5s -> %15s:%-5s  %-8s %-6s %-6s %s\n",
           "#", "Proto", "Trans", "Src IP", "Port", "Dst IP", "Port",
           "Packets", "Req", "Rsp", "Age");
    FlowCtx ctx = {1};
    session_manager_foreach(mgr, print_flow_entry, &ctx);
    printf("\n");
}

typedef struct { char name[32]; uint64_t bytes; uint32_t sessions; } ProtoEnt;
typedef struct { ProtoEnt e[32]; uint32_t count; } ProtoCtx;

static void collect_proto(const ProtocolSession* s, void* ud) {
    ProtoCtx* ctx = (ProtoCtx*)ud;
    const char* pname = (s->streams && s->streams->protocol_name[0])
                        ? s->streams->protocol_name : "???";
    uint32_t i;
    for (i = 0; i < ctx->count; i++)
        if (strcmp(ctx->e[i].name, pname) == 0) break;
    if (i == ctx->count && ctx->count < 32) {
        memset(&ctx->e[i], 0, sizeof(ctx->e[i]));
        strncpy(ctx->e[i].name, pname, sizeof(ctx->e[i].name) - 1);
        ctx->count++;
    }
    if (i >= ctx->count) return;
    ctx->e[i].bytes += s->byte_count;
    ctx->e[i].sessions += 1;
}

static int proto_cmp(const void* a, const void* b) {
    const ProtoEnt* pa = (const ProtoEnt*)a;
    const ProtoEnt* pb = (const ProtoEnt*)b;
    if (pa->bytes > pb->bytes) return -1;
    if (pa->bytes < pb->bytes) return 1;
    return 0;
}

static void print_protocol_hierarchy(void) {
    SessionManager* mgr = protocol_dispatcher_get_session_manager(g_dispatcher);
    ProtoCtx ctx; memset(&ctx, 0, sizeof ctx);
    session_manager_foreach(mgr, collect_proto, &ctx);
    if (ctx.count == 0) return;
    qsort(ctx.e, ctx.count, sizeof(ProtoEnt), proto_cmp);
    uint64_t total = 0;
    for (uint32_t i = 0; i < ctx.count; i++) total += ctx.e[i].bytes;
    printf("\n=== Protocol Hierarchy ===\n");
    printf("  %-12s %10s %10s %8s\n", "Protocol", "Bytes", "%Bytes", "Sessions");
    for (uint32_t i = 0; i < ctx.count; i++) {
        double pct = total ? (100.0 * ctx.e[i].bytes / total) : 0;
        printf("  %-12s %10s %9.1f%% %8u\n",
               ctx.e[i].name, format_bytes(ctx.e[i].bytes), pct, ctx.e[i].sessions);
    }
    printf("  %-12s %10s %10s %8s\n", "Total", format_bytes(total), "", "");
    printf("\n");
}

static void print_snapshot(void) {
    print_flow_table();
    print_protocol_hierarchy();
}

/* Transaction completion callback (mirror capture_main.c). */
static void on_transaction_complete(ProtocolTransaction* txn, void* user_data) {
    (void)user_data;
    if (!txn) return;
    if (txn->state == TXN_STATE_MATCHED) {
        printf("  [TXN] Matched: txn_id=0x%04X, latency=%lds\n",
               txn->transaction_id,
               (long)(txn->response_time - txn->request_time));
    } else if (txn->state == TXN_STATE_TIMEOUT) {
        printf("  [TXN] Timeout: txn_id=0x%04X\n", txn->transaction_id);
    }
}

/* Session JSON logger (mirror capture_main.c). */
typedef struct { FILE* fp; int first; } JsonSessCtx;

static void json_log_session(const ProtocolSession* s, void* ud) {
    JsonSessCtx* ctx = (JsonSessCtx*)ud;
    if (!ctx || !ctx->fp) return;
    uint32_t sip = s->initiator_ip;
    uint16_t sport = s->initiator_port;
    uint32_t dip = (s->key.src_ip == sip) ? s->key.dst_ip : s->key.src_ip;
    uint16_t dport = (s->key.src_port == sport) ? s->key.dst_port : s->key.src_port;
    const char* proto = "???";
    if (s->streams) proto = s->streams->protocol_name;
    const char* transport = (s->key.protocol == IP_PROTO_TCP) ? "TCP" : "UDP";
    time_t age = time(NULL) - s->created_time;
    if (!ctx->first) fprintf(ctx->fp, ",\n");
    ctx->first = 0;
    fprintf(ctx->fp,
        "    {\"proto\":\"%s\",\"transport\":\"%s\","
        "\"src\":\"%s:%u\",\"dst\":\"%s:%u\","
        "\"packets\":%llu,\"bytes\":%llu,"
        "\"req\":%llu,\"rsp\":%llu,\"age_s\":%ld}",
        proto, transport,
        format_ipv4(sip), sport, format_ipv4(dip), dport,
        (unsigned long long)s->packet_count,
        (unsigned long long)s->byte_count,
        (unsigned long long)s->req_packets,
        (unsigned long long)s->rsp_packets,
        (long)age);
}

static void json_export(const char* path) {
    FILE* fp = fopen(path, "w");
    if (!fp) { fprintf(stderr, "Cannot open JSON output: %s\n", path); return; }
    SessionManager* mgr = protocol_dispatcher_get_session_manager(g_dispatcher);
    CaptureStats stats;
    if (g_capture) packet_capture_get_stats(g_capture, &stats);
    else memset(&stats, 0, sizeof stats);

    fprintf(fp, "{\n");
    fprintf(fp, "  \"capture_stats\": {\n");
    fprintf(fp, "    \"packets_received\": %llu,\n", (unsigned long long)stats.packets_received);
    fprintf(fp, "    \"bytes_received\": %llu,\n",   (unsigned long long)stats.bytes_received);
    fprintf(fp, "    \"tcp_packets\": %llu,\n",       (unsigned long long)stats.tcp_packets);
    fprintf(fp, "    \"udp_packets\": %llu,\n",       (unsigned long long)stats.udp_packets);
    fprintf(fp, "    \"packets_dropped\": %llu,\n",   (unsigned long long)stats.packets_dropped);
    fprintf(fp, "    \"dispatched\": %llu,\n",        (unsigned long long)g_dispatcher->dispatched_count);
    fprintf(fp, "    \"unknown\": %llu\n",            (unsigned long long)g_dispatcher->unknown_count);
    fprintf(fp, "  },\n");

    fprintf(fp, "  \"sessions\": [\n");
    JsonSessCtx jsctx; jsctx.fp = fp; jsctx.first = 1;
    if (mgr) session_manager_foreach(mgr, json_log_session, &jsctx);
    fprintf(fp, "\n  ]\n}\n");
    fclose(fp);
    printf("JSON summary written to: %s\n", path);
}

/* ---------------------------------------------------------------- */
/* Thread entry points                                               */
/* ---------------------------------------------------------------- */
#ifdef _WIN32
static void __cdecl run_proxy_thread(void* arg) {
    tls_proxy_run((TlsProxy*)arg);
}
static void __cdecl run_capture_thread(void* arg) {
    packet_capture_start((PacketCapture*)arg, 0);
}
#else
static void* run_proxy_thread(void* arg) {
    tls_proxy_run((TlsProxy*)arg);
    return NULL;
}
static void* run_capture_thread(void* arg) {
    packet_capture_start((PacketCapture*)arg, 0);
    return NULL;
}
#endif

/* ---------------------------------------------------------------- */
/* Signal / list / usage                                            */
/* ---------------------------------------------------------------- */
static void signal_handler(int sig) {
    (void)sig;
    printf("\nStopping...\n");
    g_running = false;
    if (g_proxy)   tls_proxy_stop(g_proxy);
    if (g_capture) packet_capture_stop(g_capture);
}

static void list_interfaces(void) {
    NetworkInterface ifaces[32];
    int count = packet_capture_list_interfaces(ifaces, 32);
    if (count < 0) { fprintf(stderr, "Failed to list interfaces\n"); return; }
    printf("Available interfaces:\n");
    for (int i = 0; i < count; i++) {
        uint32_t ip = ntohl(ifaces[i].ip_addr);
        printf("  [%d] %s\n", i, ifaces[i].name);
        if (ifaces[i].description[0]) printf("      %s\n", ifaces[i].description);
        if (ip != 0)
            printf("      IP: %u.%u.%u.%u\n",
                   (ip >> 24) & 0xFF, (ip >> 16) & 0xFF, (ip >> 8) & 0xFF, ip & 0xFF);
    }
    printf("Total: %d interfaces\n", count);
}

static void usage(const char* prog) {
    printf("Usage: %s [options]\n", prog);
    printf("  -P <port>    Enable TLS MITM proxy on this port (required for MITM)\n");
    printf("  -i <iface>   Network interface for live capture (name or index)\n");
    printf("  -l           List available interfaces\n");
    printf("  -f <filter>  BPF filter for capture (default: \"tcp or udp\")\n");
    printf("  -t <sec>     Flow-table/hierarchy print interval (default 10)\n");
    printf("  -L <file>    Also log decrypted plaintext to this file\n");
    printf("  -o <file>    JSON summary output on exit\n");
    printf("  -v           Verbose: print every decrypted chunk\n");
    printf("  -h           Show this help\n");
    printf("\nMerged capture + MITM: decrypted HTTPS is fed into the SAME\n");
    printf("decoder pipeline as raw captures, so it appears in one flow table.\n");
    printf("Install mitm_ca.crt into the client trust store and set the client\n");
    printf("HTTP proxy to 127.0.0.1:<port> to intercept HTTPS.\n");
}

/* ---------------------------------------------------------------- */
/* main                                                              */
/* ---------------------------------------------------------------- */
int main(int argc, char** argv) {
    /* Unbuffered stdout so real-time output survives redirect/kill. */
    setvbuf(stdout, NULL, _IONBF, 0);

    const char* device     = NULL;
    const char* filter     = "tcp or udp";
    const char* json_file  = NULL;
    const char* log_file   = NULL;
    int         proxy_port = 0;
    int         flow_interval = 10;
    bool        verbose    = false;
    bool        do_list    = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-P") == 0 && i + 1 < argc) {
            proxy_port = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-i") == 0 && i + 1 < argc) {
            device = argv[++i];
        } else if (strcmp(argv[i], "-l") == 0) {
            do_list = true;
        } else if (strcmp(argv[i], "-f") == 0 && i + 1 < argc) {
            filter = argv[++i];
        } else if (strcmp(argv[i], "-t") == 0 && i + 1 < argc) {
            flow_interval = atoi(argv[++i]);
            if (flow_interval < 1) flow_interval = 1;
        } else if (strcmp(argv[i], "-L") == 0 && i + 1 < argc) {
            log_file = argv[++i];
        } else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            json_file = argv[++i];
        } else if (strcmp(argv[i], "-v") == 0) {
            verbose = true;
        } else if (strcmp(argv[i], "-h") == 0) {
            usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Unknown argument: %s\n", argv[i]);
            usage(argv[0]);
            return 1;
        }
    }

    (void)verbose;
    set_language_mode(LANGUAGE_MODE_ENGLISH);
    memory_stats_init();

    if (do_list) {
        list_interfaces();
        return 0;
    }

    if (proxy_port <= 0 && !device) {
        fprintf(stderr, "Nothing to do: pass -P <port> for MITM and/or -i <iface> for capture.\n");
        usage(argv[0]);
        return 1;
    }

    g_dispatcher = protocol_dispatcher_create();
    if (!g_dispatcher) {
        fprintf(stderr, "Failed to create dispatcher\n");
        return 1;
    }
    protocol_dispatcher_register_defaults(g_dispatcher);
    protocol_dispatcher_set_txn_callback(g_dispatcher, on_transaction_complete, NULL);
    queue_init(&g_queue);

    printf("=== Unified Capture + TLS MITM ===\n");
    if (device) printf("Capture iface: %s (filter: %s)\n", device, filter);
    if (proxy_port > 0) printf("MITM proxy   : 127.0.0.1:%d (CA: mitm_ca.crt)\n", proxy_port);
    printf("Press Ctrl+C to stop\n\n");

    /* Optional live capture (best-effort; MITM-only mode if it fails). */
    if (device) {
        g_capture = packet_capture_create();
        if (!g_capture) {
            fprintf(stderr, "Failed to create capture engine\n");
        } else if (!packet_capture_open(g_capture, device, true)) {
            fprintf(stderr, "Failed to open device %s; running MITM-only\n", device);
            packet_capture_destroy(g_capture);
            g_capture = NULL;
        } else {
            packet_capture_set_filter(g_capture, filter);
            packet_capture_set_callback(g_capture, capture_packet_cb, &g_queue);
#ifdef _WIN32
            g_capture_thr = _beginthread(run_capture_thread, 0, g_capture);
#else
            if (pthread_create(&g_capture_thr, NULL, run_capture_thread, g_capture) == 0)
                g_has_capture_thr = true;
#endif
        }
    }

    /* TLS MITM proxy. */
    if (proxy_port > 0) {
        TlsProxyConfig cfg;
        memset(&cfg, 0, sizeof cfg);
        cfg.listen_port     = proxy_port;
        cfg.ca_cert_path    = "mitm_ca.crt";
        cfg.ca_key_path     = "mitm_ca.key";
        cfg.log_file        = log_file;
        cfg.on_plaintext    = proxy_plaintext_cb;
        cfg.user_data       = &g_queue;
        g_proxy = tls_proxy_create(&cfg);
        if (!g_proxy) {
            fprintf(stderr, "Failed to create TLS MITM proxy (port %d busy or "
                            "OpenSSL/CA error)\n", proxy_port);
        } else {
#ifdef _WIN32
            g_proxy_thr = _beginthread(run_proxy_thread, 0, g_proxy);
#else
            if (pthread_create(&g_proxy_thr, NULL, run_proxy_thread, g_proxy) == 0)
                g_has_proxy_thr = true;
#endif
            printf("MITM proxy running on 127.0.0.1:%d (install mitm_ca.crt into "
                   "the client trust store, then set HTTP proxy to it).\n", proxy_port);
        }
    }

    /* If nothing is actually running (proxy creation failed and/or the capture
     * device could not be opened), exit immediately instead of idling in the
     * engine loop waiting for a Ctrl+C that never resolves anything. */
    bool any_running = false;
    if (device && g_capture)          any_running = true;
    if (proxy_port > 0 && g_proxy)    any_running = true;
    if (!any_running) {
        fprintf(stderr, "Nothing is running: MITM proxy creation failed "
                        "(port busy?) and/or capture device could not be opened.\n");
        if (g_proxy)   tls_proxy_destroy(g_proxy);
        if (g_capture) packet_capture_destroy(g_capture);
        protocol_dispatcher_destroy(g_dispatcher);
        memory_stats_shutdown();
        return 1;
    }

    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    g_running = true;

    /* Engine loop: drain queue + periodic snapshot, all on this thread. */
    time_t last_print = 0, last_cleanup = 0;
    while (g_running) {
        MitmWorkItem* batch = queue_pop_all(&g_queue);
        if (batch) {
            engine_process(batch);
            queue_free_chain(batch);
        }
        time_t now = time(NULL);
        if (now - last_cleanup >= 5) {
            session_manager_cleanup(
                protocol_dispatcher_get_session_manager(g_dispatcher));
            last_cleanup = now;
        }
        if (flow_interval > 0 && now - last_print >= (time_t)flow_interval) {
            print_snapshot();
            last_print = now;
        }
        MITM_SLEEP(150);
    }

    /* Shutdown: give worker threads a moment to exit after the stop calls. */
#ifdef _WIN32
    if (g_proxy_thr)   WaitForSingleObject((HANDLE)g_proxy_thr, 2000);
    if (g_capture_thr) WaitForSingleObject((HANDLE)g_capture_thr, 2000);
#else
    if (g_has_proxy_thr)   pthread_join(g_proxy_thr, NULL);
    if (g_has_capture_thr) pthread_join(g_capture_thr, NULL);
#endif

    /* Final drain in case anything queued during shutdown. */
    MitmWorkItem* tail = queue_pop_all(&g_queue);
    if (tail) { engine_process(tail); queue_free_chain(tail); }

    printf("\n=== Final Snapshot ===\n");
    print_snapshot();

    if (json_file) json_export(json_file);

    if (g_proxy)   tls_proxy_destroy(g_proxy);
    if (g_capture) packet_capture_destroy(g_capture);
    protocol_dispatcher_destroy(g_dispatcher);
    memory_stats_shutdown();
    printf("=== Done ===\n");
    return 0;
}
