/*
 * capture_main.c - Unified packet-capture + TLS MITM proxy.
 *
 * This is the single analysis pipeline that merges the original passive
 * packet-capture program with the TLS interception proxy (previously shipped
 * as a separate tls_proxy / capture_mitm tool):
 *
 *   - The Npcap capture engine feeds raw packets into a thread-safe queue.
 *   - The TLS MITM proxy decrypts HTTPS and feeds the recovered plaintext
 *     (tagged with the real client/server 5-tuple) into the SAME queue.
 *   - A single engine thread (the only owner of the SessionManager) drains
 *     the queue and runs every item through the exact same decoder pipeline
 *     (protocol_dispatcher -> SessionManager -> ProtocolStream -> decoders).
 *     Decrypted HTTPS therefore shows up in the same flow table / protocol
 *     hierarchy / JSON export as real captures.
 *
 * Threading invariant (inherited from the capture program): the SessionManager
 * is accessed by exactly one thread. The capture thread and proxy worker
 * threads never touch it directly; they only enqueue.
 *
 * Usage: packet_capture.exe [-P <proxy_port>] [-i <iface> | -r <pcap>]
 *                           [-l] [-f <filter>] [-n <count>] [-t <sec>]
 *                           [-L <logfile>] [-o <json>] [-v] [-p]
 *   -P  : enable TLS MITM proxy on this port (decrypts HTTPS)
 *   -i  : live capture interface (name or index)
 *   -r  : read from a pcap file (offline analysis)
 *   -l  : list available interfaces
 *   -f  : BPF filter (default "tcp or udp")
 *   -n  : stop after N packets (0 = infinite)
 *   -t  : flow-table/bandwidth/hierarchy print interval (default 10)
 *   -L  : also log decrypted plaintext to this file
 *   -o  : JSON summary output on exit
 *   -v  : verbose: print every packet / decrypted chunk
 *   -p  : disable promiscuous mode (live capture)
 *   -h  : help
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
#ifdef HAVE_OPENSSL
#  include "tls_proxy.h"
#endif
#include "shm_writer.h"
#include "memory_stats.h"
#include "language_mode.h"

/* ---------------------------------------------------------------- */
/* Portable mutex + thread helpers                                   */
/* ---------------------------------------------------------------- */
#ifdef _WIN32
typedef CRITICAL_SECTION CapMutex;
#  define MQ_INIT(m)   InitializeCriticalSection(m)
#  define MQ_LOCK(m)   EnterCriticalSection(m)
#  define MQ_UNLOCK(m) LeaveCriticalSection(m)
#  define MQ_DESTROY(m) DeleteCriticalSection(m)
#  define CAP_SLEEP(ms) Sleep(ms)
#else
typedef pthread_mutex_t CapMutex;
#  define MQ_INIT(m)   pthread_mutex_init(m, NULL)
#  define MQ_LOCK(m)   pthread_mutex_lock(m)
#  define MQ_UNLOCK(m) pthread_mutex_unlock(m)
#  define MQ_DESTROY(m) pthread_mutex_destroy(m)
#  define CAP_SLEEP(ms) usleep((useconds_t)(ms) * 1000)
#endif

/* ---------------------------------------------------------------- */
/* Work queue (capture packets + decrypted TLS chunks)               */
/* ---------------------------------------------------------------- */
typedef struct CapWorkItem {
    int       kind;            /* 0 = captured packet, 1 = decrypted TLS */
    uint32_t  src_ip, dst_ip;
    uint16_t  src_port, dst_port;
    uint8_t   transport;       /* IP_PROTO_TCP / UDP */
    uint8_t   tcp_flags;
    const char* app_protocol;  /* for decrypted TLS (set to "http") */
    char      host[256];       /* target host (decrypted TLS) */
    uint8_t*  payload;         /* owned copy */
    size_t    payload_len;
    bool      is_final;
    struct CapWorkItem* next;
} CapWorkItem;

typedef struct {
    CapWorkItem* head;
    CapWorkItem* tail;
    CapMutex     lock;
} CapQueue;

static void queue_init(CapQueue* q) {
    q->head = q->tail = NULL;
    MQ_INIT(&q->lock);
}
static void queue_push(CapQueue* q, CapWorkItem* it) {
    it->next = NULL;
    MQ_LOCK(&q->lock);
    if (q->tail) q->tail->next = it; else q->head = it;
    q->tail = it;
    MQ_UNLOCK(&q->lock);
}
static CapWorkItem* queue_pop_all(CapQueue* q) {
    MQ_LOCK(&q->lock);
    CapWorkItem* h = q->head;
    q->head = q->tail = NULL;
    MQ_UNLOCK(&q->lock);
    return h;
}
static void queue_free_chain(CapWorkItem* h) {
    while (h) {
        CapWorkItem* n = h->next;
        free(h->payload);
        free(h);
        h = n;
    }
}

/* ---------------------------------------------------------------- */
/* Globals                                                           */
/* ---------------------------------------------------------------- */
static volatile bool       g_running    = false;
static volatile bool       g_capture_done = false; /* capture thread exited */
static CapQueue            g_queue;
#ifdef HAVE_OPENSSL
static TlsProxy*           g_proxy      = NULL;
#endif
static PacketCapture*      g_capture    = NULL;
static ProtocolDispatcher* g_dispatcher = NULL;
static ShmWriter*          g_shm_writer = NULL;

static bool      g_verbose        = false;
static int       g_max_packets    = 0;   /* -n: stop after N packets */
static const char* g_json_file    = NULL;
static bool      g_capture_mode   = false; /* -i or -r given */

#ifdef _WIN32
#ifdef HAVE_OPENSSL
static uintptr_t g_proxy_thr = 0;
#endif
static uintptr_t g_capture_thr = 0;
static HANDLE    g_snap_req_event = NULL;
#else
#ifdef HAVE_OPENSSL
static pthread_t g_proxy_thr;
static bool      g_has_proxy_thr = false;
#endif
static pthread_t g_capture_thr;
static bool      g_has_capture_thr = false;
#endif

/* Bandwidth tracking (mirror original capture_main). */
static uint64_t g_last_packets = 0;
static uint64_t g_last_bytes   = 0;
static time_t   g_last_bw_time = 0;

#define SESSION_CLEANUP_INTERVAL 5

/* ---------------------------------------------------------------- */
/* Formatting helpers                                                */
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

static const char* format_rate(uint64_t per_sec) {
    static char buf[32];
    if (per_sec >= 1000000ULL)
        snprintf(buf, sizeof(buf), "%.1fM", (double)per_sec / 1000000.0);
    else if (per_sec >= 1000ULL)
        snprintf(buf, sizeof(buf), "%.1fK", (double)per_sec / 1000.0);
    else
        snprintf(buf, sizeof(buf), "%llu", (unsigned long long)per_sec);
    return buf;
}

/* ---------------------------------------------------------------- */
/* Callbacks (producer side: never touch SessionManager)             */
/* ---------------------------------------------------------------- */
#ifdef HAVE_OPENSSL
static void proxy_plaintext_cb(const char* host, int dir,
                               uint32_t client_ip, uint16_t client_port,
                               uint32_t server_ip, uint16_t server_port,
                               const uint8_t* data, size_t len, void* ud) {
    CapQueue* q = (CapQueue*)ud;
    CapWorkItem* it = (CapWorkItem*)calloc(1, sizeof *it);
    if (!it) return;
    it->kind = 1;
    it->app_protocol = "http";   /* decrypted TLS carries HTTP; reuse http decoder */
    it->transport = IP_PROTO_TCP;
    it->tcp_flags = 0;
    it->is_final = false;
    if (host) {
        strncpy(it->host, host, sizeof(it->host) - 1);
        it->host[sizeof(it->host) - 1] = '\0';
    }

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
#endif /* HAVE_OPENSSL */

static void capture_packet_cb(const CapturedPacket* packet, void* ud) {
    CapQueue* q = (CapQueue*)ud;
    CapWorkItem* it = (CapWorkItem*)calloc(1, sizeof *it);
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
static void engine_process(CapWorkItem* batch) {
    SessionManager* mgr = protocol_dispatcher_get_session_manager(g_dispatcher);
    for (CapWorkItem* it = batch; it; it = it->next) {
        if (it->kind == 0) {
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
            bool is_new = false;
            const char* proto = protocol_dispatcher_dispatch_ex(g_dispatcher,
                                                                &cp, &is_new);
            if (g_verbose && proto) {
                const char* t = (cp.ip_protocol == IP_PROTO_TCP) ? "TCP" : "UDP";
                printf("[PKT] %s %s:%u -> %s:%u  proto=%s  len=%zu  flags=0x%02X\n",
                       t, format_ipv4(cp.src_ip), cp.src_port,
                       format_ipv4(cp.dst_ip), cp.dst_port,
                       proto, cp.payload_length, cp.tcp_flags);
            } else if (g_verbose && is_new && proto) {
                const char* t = (cp.ip_protocol == IP_PROTO_TCP) ? "TCP" : "UDP";
                printf("[NEW] [%s] %s:%u -> %s:%u (%s)\n",
                       proto, format_ipv4(cp.src_ip), cp.src_port,
                       format_ipv4(cp.dst_ip), cp.dst_port, t);
            }
        } else {
            PacketInfo pi;
            memset(&pi, 0, sizeof pi);
            pi.src_ip             = it->src_ip;
            pi.src_port           = it->src_port;
            pi.dst_ip             = it->dst_ip;
            pi.dst_port           = it->dst_port;
            pi.transport_protocol = it->transport;
            pi.tcp_flags          = it->tcp_flags;
            pi.app_protocol       = it->app_protocol;
            pi.payload            = it->payload;
            pi.payload_length     = it->payload_len;
            pi.is_final           = it->is_final;
            if (g_verbose) {
                const char* tag = (it->src_port == 443 || it->src_port == 0)
                                  ? "<<RESP" : ">>REQ ";
                printf("[TLS] %s %s (%zu bytes) client:%u -> server:%u\n",
                       tag, it->host[0] ? it->host : "?",
                       it->payload_len, it->src_port, it->dst_port);
            }
            session_manager_process_packet(mgr, &pi);
        }
    }
}

/* ---------------------------------------------------------------- */
/* Output (flow table + bandwidth + protocol hierarchy + JSON)       */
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
    printf("  %-4d %-6s %-5s %15s:%-5u -> %15s:%-5u  pk=%-6llu  b=%-8s  req=%-4llu rsp=%-4llu age=%lds idle=%lds\n",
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
    printf("  %-4s %-6s %-5s %15s:%-5s -> %15s:%-5s  %-8s %-10s %-6s %-6s %s\n",
           "#", "Proto", "Trans", "Src IP", "Port", "Dst IP", "Port",
           "Packets", "Bytes", "Req", "Rsp", "Age/Idle");
    printf("  %-4s %-6s %-5s %15s %-5s    %15s %-5s  %-8s %-10s %-6s %-6s %s\n",
           "----", "------", "-----",
           "---------------", "-----", "---------------", "-----",
           "--------", "----------", "------", "------", "--------");
    FlowCtx ctx = {1};
    session_manager_foreach(mgr, print_flow_entry, &ctx);
    printf("\n");
}

typedef struct { char name[32]; uint64_t packets, bytes; uint64_t reqs, rsps; uint32_t sessions; } ProtoEnt;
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
    ctx->e[i].packets += s->packet_count;
    ctx->e[i].bytes   += s->byte_count;
    ctx->e[i].reqs    += s->req_packets;
    ctx->e[i].rsps    += s->rsp_packets;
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
    uint64_t total_pkts = 0, total_bytes = 0;
    for (uint32_t i = 0; i < ctx.count; i++) {
        total_pkts += ctx.e[i].packets;
        total_bytes += ctx.e[i].bytes;
    }
    printf("\n=== Protocol Hierarchy ===\n");
    printf("  %-12s %10s %10s %10s %10s %8s\n",
           "Protocol", "Packets", "%Pkts", "Bytes", "%Bytes", "Sessions");
    for (uint32_t i = 0; i < ctx.count; i++) {
        double pkt_pct  = total_pkts  ? (100.0 * ctx.e[i].packets / total_pkts) : 0;
        double byte_pct = total_bytes ? (100.0 * ctx.e[i].bytes / total_bytes) : 0;
        printf("  %-12s %10llu %9.1f%% %10s %9.1f%% %8u\n",
               ctx.e[i].name,
               (unsigned long long)ctx.e[i].packets, pkt_pct,
               format_bytes(ctx.e[i].bytes), byte_pct, ctx.e[i].sessions);
    }
    printf("  %-12s %10llu %10s %10s %10s %8s\n",
           "Total", (unsigned long long)total_pkts, "",
           format_bytes(total_bytes), "", "");
    printf("\n");
}

static void print_bandwidth(void) {
    if (!g_capture) return;
    CaptureStats stats;
    packet_capture_get_stats(g_capture, &stats);
    time_t now = time(NULL);
    uint64_t pkt_rate = 0, byte_rate = 0;
    if (g_last_bw_time > 0 && now > g_last_bw_time) {
        time_t elapsed = now - g_last_bw_time;
        if (elapsed > 0) {
            pkt_rate  = (stats.packets_received - g_last_packets) / (uint64_t)elapsed;
            byte_rate = (stats.bytes_received - g_last_bytes) / (uint64_t)elapsed;
        }
    }
    g_last_packets = stats.packets_received;
    g_last_bytes   = stats.bytes_received;
    g_last_bw_time = now;

    SessionManager* mgr = protocol_dispatcher_get_session_manager(g_dispatcher);
    size_t session_count = session_manager_session_count(mgr);
    printf("\n=== Bandwidth ===\n");
    printf("  Packets: %llu total  |  %s pps  |  TCP=%llu  UDP=%llu\n",
           (unsigned long long)stats.packets_received,
           format_rate(pkt_rate),
           (unsigned long long)stats.tcp_packets,
           (unsigned long long)stats.udp_packets);
    printf("  Bytes:   %s total  |  %sB/s  |  Dropped=%llu\n",
           format_bytes(stats.bytes_received),
           format_rate(byte_rate),
           (unsigned long long)stats.packets_dropped);
    printf("  Sessions: %zu active  |  Dispatched=%llu  Unknown=%llu\n",
           session_count,
           (unsigned long long)g_dispatcher->dispatched_count,
           (unsigned long long)g_dispatcher->unknown_count);
    printf("\n");
}

static void print_snapshot(void) {
    print_flow_table();
    print_bandwidth();
    print_protocol_hierarchy();
}

/* Transaction completion callback (mirror original capture_main). */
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

/* Session JSON logger (mirror original capture_main). */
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
#ifdef HAVE_OPENSSL
#  ifdef _WIN32
static void __cdecl run_proxy_thread(void* arg) {
    tls_proxy_run((TlsProxy*)arg);
}
#  else
static void* run_proxy_thread(void* arg) {
    tls_proxy_run((TlsProxy*)arg);
    return NULL;
}
#  endif
#endif /* HAVE_OPENSSL */

#ifdef _WIN32
static void __cdecl run_capture_thread(void* arg) {
    PacketCapture* cap = (PacketCapture*)arg;
    packet_capture_start(cap, g_max_packets);
    g_capture_done = true;
}
#else
static void* run_capture_thread(void* arg) {
    PacketCapture* cap = (PacketCapture*)arg;
    packet_capture_start(cap, g_max_packets);
    g_capture_done = true;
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
#ifdef HAVE_OPENSSL
    if (g_proxy)   tls_proxy_stop(g_proxy);
#endif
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
#ifdef HAVE_OPENSSL
    printf("  -P <port>     TLS MITM proxy port (auto-starts on 8080 when\n");
    printf("                capturing; 0 = disable proxy, capture only)\n");
#endif
    printf("  -i <iface>    Network interface for live capture (name or index)\n");
    printf("  -r <pcap>     Read from a pcap file (offline analysis)\n");
    printf("  -l            List available interfaces\n");
    printf("  -f <filter>   BPF filter (default: \"tcp or udp\")\n");
    printf("  -n <count>    Stop after N packets (0=infinite)\n");
    printf("  -L <file>     Also log decrypted plaintext to this file\n");
    printf("  -o <file>     JSON summary output on exit\n");
    printf("  -v            Verbose: print every packet / decrypted chunk\n");
    printf("  -p            Disable promiscuous mode (live capture)\n");
    printf("  -h            Show this help\n");
    printf("\nLive session view is pulled on demand: run capture_shell.exe in\n");
    printf("another terminal (commands: sessions, top, session <N>, protocols,\n");
    printf("bandwidth, watch).\n");
#ifdef HAVE_OPENSSL
    printf("\nDecrypted HTTPS (via -P) is fed into the SAME decoder pipeline as\n");
    printf("raw captures, so it appears in one flow table.\n");
    printf("Install mitm_ca.crt into the client trust store and set the client\n");
    printf("HTTP proxy to 127.0.0.1:<port> to intercept HTTPS.\n");
#else
    printf("\nBuilt without OpenSSL: TLS MITM proxy (-P) is unavailable.\n");
#endif
}

/* ---------------------------------------------------------------- */
/* main                                                              */
/* ---------------------------------------------------------------- */
int main(int argc, char** argv) {
    /* Unbuffered stdout so real-time output survives redirect/kill. */
    setvbuf(stdout, NULL, _IONBF, 0);

    const char* device     = NULL;
    const char* pcap_file  = NULL;
    const char* filter     = "tcp or udp";
    const char* json_file  = NULL;
    const char* log_file   = NULL;
    int         proxy_port = 0;
    int         max_packets = 0;
    bool        verbose    = false;
    bool        do_list    = false;
    bool        promisc    = true;
    bool        proxy_explicit = false;   /* user passed -P explicitly */

    for (int i = 1; i < argc; i++) {
#ifdef HAVE_OPENSSL
        if (strcmp(argv[i], "-P") == 0 && i + 1 < argc) {
            proxy_port = atoi(argv[++i]);
            proxy_explicit = true;
        } else
#endif
        if (strcmp(argv[i], "-i") == 0 && i + 1 < argc) {
            device = argv[++i];
        } else if (strcmp(argv[i], "-r") == 0 && i + 1 < argc) {
            pcap_file = argv[++i];
        } else if (strcmp(argv[i], "-l") == 0) {
            do_list = true;
        } else if (strcmp(argv[i], "-f") == 0 && i + 1 < argc) {
            filter = argv[++i];
        } else if (strcmp(argv[i], "-n") == 0 && i + 1 < argc) {
            max_packets = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-L") == 0 && i + 1 < argc) {
            log_file = argv[++i];
        } else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            json_file = argv[++i];
        } else if (strcmp(argv[i], "-v") == 0) {
            verbose = true;
        } else if (strcmp(argv[i], "-p") == 0) {
            promisc = false;
        } else if (strcmp(argv[i], "-h") == 0) {
            usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Unknown argument: %s\n", argv[i]);
            usage(argv[0]);
            return 1;
        }
    }
    g_verbose = verbose;
    g_max_packets = max_packets;
    g_json_file = json_file;
#ifndef HAVE_OPENSSL
    (void)log_file;   /* -L accepted but unused without the proxy */
    (void)proxy_port;
    (void)proxy_explicit;
#endif
    if (device || pcap_file) g_capture_mode = true;

    set_language_mode(LANGUAGE_MODE_ENGLISH);
    memory_stats_init();

    if (do_list) {
        list_interfaces();
        return 0;
    }

    /* Interactive interface selection (original behavior): only when the
     * user gave no capture source AND no explicit -P; -P alone is a valid
     * proxy-only mode and must not block on a prompt. */
    if (!device && !pcap_file && !proxy_explicit) {
        NetworkInterface ifaces[32];
        int iface_count = packet_capture_list_interfaces(ifaces, 32);
        if (iface_count <= 0) {
            fprintf(stderr, "No interfaces found. Use -i <iface>, -r <pcap>, "
                            "or -P <port> (MITM proxy).\n");
            return 1;
        }
        list_interfaces();
#ifdef HAVE_OPENSSL
        printf("\nSelect interface [0-%d] (TLS decrypt proxy will auto-start "
               "on port 8080): ", iface_count - 1);
#else
        printf("\nSelect interface [0-%d]: ", iface_count - 1);
#endif
        fflush(stdout);
        int idx = -1;
        if (scanf("%d", &idx) != 1 || idx < 0 || idx >= iface_count) {
            fprintf(stderr, "Invalid selection\n");
            return 1;
        }
        static char selected_device[256];
        strncpy(selected_device, ifaces[idx].name, sizeof(selected_device) - 1);
        device = selected_device;
        g_capture_mode = true;
    }

#ifdef HAVE_OPENSSL
    /* Default proxy: whenever we are capturing (interactive or -i/-r) and the
     * user did not pass -P explicitly, auto-start the decrypting proxy on 8080
     * so TLS traffic can be decoded into plaintext right away. Pass -P 0 to
     * disable the proxy and keep the original capture-only behavior. */
    if (!proxy_explicit && (device || pcap_file) && proxy_port == 0) {
        proxy_port = 8080;
    }
#endif

    if (!device && !pcap_file && proxy_port <= 0) {
        fprintf(stderr, "Nothing to do. Use -P <port> (MITM), -i <iface>, "
                        "or -r <pcap>.\n");
        usage(argv[0]);
        return 1;
    }

#ifdef HAVE_OPENSSL
    printf("=== Packet Capture + TLS MITM (unified) ===\n");
#else
    printf("=== Packet Capture & Protocol Decoder ===\n");
#endif
    if (pcap_file)  printf("Pcap file:   %s\n", pcap_file);
    if (device)     printf("Interface:   %s (promiscuous: %s)\n",
                           device, promisc ? "yes" : "no");
#ifdef HAVE_OPENSSL
    if (proxy_port > 0)
        printf("MITM proxy:  127.0.0.1:%d (CA: mitm_ca.crt)%s\n", proxy_port,
               proxy_explicit ? "" : "  [auto-enabled; -P 0 to disable]");
#endif
    printf("Filter:      %s\n", filter);
    printf("Live view:   run capture_shell.exe (sessions/top/bandwidth)\n");
    printf("Verbose:     %s\n", verbose ? "yes" : "no");
    if (json_file)  printf("JSON output: %s\n", json_file);
    printf("Press Ctrl+C to stop\n\n");

    g_dispatcher = protocol_dispatcher_create();
    if (!g_dispatcher) {
        fprintf(stderr, "Failed to create dispatcher\n");
        return 1;
    }
    protocol_dispatcher_register_defaults(g_dispatcher);
    protocol_dispatcher_set_txn_callback(g_dispatcher, on_transaction_complete, NULL);
    queue_init(&g_queue);

    /* Optional live capture / pcap file (best-effort). */
    if (device || pcap_file) {
        g_capture = packet_capture_create();
        if (!g_capture) {
            fprintf(stderr, "Failed to create capture engine\n");
        } else {
            bool ok = pcap_file
                        ? packet_capture_open_file(g_capture, pcap_file)
                        : packet_capture_open(g_capture, device, promisc);
            if (!ok) {
                fprintf(stderr, "Failed to open %s\n",
                        pcap_file ? pcap_file : device);
                packet_capture_destroy(g_capture);
                g_capture = NULL;
            } else {
                if (!packet_capture_set_filter(g_capture, filter))
                    fprintf(stderr, "Warning: Failed to set filter\n");
                packet_capture_set_callback(g_capture, capture_packet_cb, &g_queue);
#ifdef _WIN32
                g_capture_thr = _beginthread(run_capture_thread, 0, g_capture);
#else
                if (pthread_create(&g_capture_thr, NULL, run_capture_thread,
                                   g_capture) == 0)
                    g_has_capture_thr = true;
#endif
            }
        }
    }

#ifdef HAVE_OPENSSL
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
                   "the client trust store, then set HTTP proxy to it).\n",
                   proxy_port);
        }
    }
#endif /* HAVE_OPENSSL */

    /* If nothing is actually running (proxy creation failed and/or the capture
     * device could not be opened), exit immediately instead of idling. */
    bool any_running = false;
    if (g_capture)                     any_running = true;
#ifdef HAVE_OPENSSL
    if (proxy_port > 0 && g_proxy)     any_running = true;
#endif
    if (!any_running) {
        fprintf(stderr, "Nothing is running: MITM proxy creation failed "
                        "(port busy?) and/or capture device could not be opened.\n");
#ifdef HAVE_OPENSSL
        if (g_proxy)   tls_proxy_destroy(g_proxy);
#endif
        if (g_capture) packet_capture_destroy(g_capture);
        protocol_dispatcher_destroy(g_dispatcher);
        memory_stats_shutdown();
        return 1;
    }

#ifdef _WIN32
    /* Snapshot request event for the capture_shell companion (pull model). */
    g_snap_req_event = CreateEventA(NULL, FALSE, FALSE, SHM_SNAPSHOT_REQ_EVENT);
#endif
    g_shm_writer = shm_writer_create();

    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    g_running = true;

    /* Engine loop: drain queue + periodic cleanup + SHM, all on this thread
     * (the only SessionManager owner). No periodic flow-table printing here:
     * real-time views are pulled on demand by capture_shell via SHM. */
    time_t last_cleanup = 0;
    while (g_running) {
        CapWorkItem* batch = queue_pop_all(&g_queue);
        if (batch) {
            engine_process(batch);
            queue_free_chain(batch);
        }
        time_t now = time(NULL);
        if (now - last_cleanup >= SESSION_CLEANUP_INTERVAL) {
            session_manager_cleanup(
                protocol_dispatcher_get_session_manager(g_dispatcher));
            last_cleanup = now;
        }
#ifdef _WIN32
        /* Serve capture_shell snapshot pulls (non-blocking, same thread). */
        if (g_snap_req_event && g_shm_writer && g_dispatcher) {
            if (WaitForSingleObject(g_snap_req_event, 0) == WAIT_OBJECT_0) {
                shm_writer_update(g_shm_writer, g_dispatcher, g_capture);
            }
        }
#endif
        /* Offline pcap finished and no proxy running: nothing left to do. */
        if (g_capture_done
#ifdef HAVE_OPENSSL
            && !g_proxy
#endif
        ) {
            printf("Capture finished (pcap end or max_packets reached).\n");
            break;
        }
        CAP_SLEEP(150);
    }

    /* Shutdown: give worker threads a moment to exit after the stop calls. */
#ifdef _WIN32
#ifdef HAVE_OPENSSL
    if (g_proxy_thr)   WaitForSingleObject((HANDLE)g_proxy_thr, 2000);
#endif
    if (g_capture_thr) WaitForSingleObject((HANDLE)g_capture_thr, 2000);
#else
#ifdef HAVE_OPENSSL
    if (g_has_proxy_thr)   pthread_join(g_proxy_thr, NULL);
#endif
    if (g_has_capture_thr) pthread_join(g_capture_thr, NULL);
#endif

    /* Final drain in case anything queued during shutdown. */
    CapWorkItem* tail = queue_pop_all(&g_queue);
    if (tail) { engine_process(tail); queue_free_chain(tail); }

    printf("\n=== Final Snapshot ===\n");
    print_snapshot();

    if (json_file) json_export(json_file);

#ifdef _WIN32
    if (g_snap_req_event) { CloseHandle(g_snap_req_event); g_snap_req_event = NULL; }
#endif
    if (g_shm_writer) { shm_writer_destroy(g_shm_writer); g_shm_writer = NULL; }
#ifdef HAVE_OPENSSL
    if (g_proxy)   tls_proxy_destroy(g_proxy);
#endif
    if (g_capture) packet_capture_destroy(g_capture);
    protocol_dispatcher_destroy(g_dispatcher);
    memory_stats_shutdown();
    printf("=== Done ===\n");
    return 0;
}
