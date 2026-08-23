#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <time.h>

#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <arpa/inet.h>
#include <pthread.h>
#include <unistd.h>
#endif

#include "packet_capture.h"
#include "protocol_dispatcher.h"
#include "memory_stats.h"
#include "language_mode.h"
#include "shm_writer.h"

// ============================================================
// Global state
// ============================================================
static PacketCapture*     g_capture    = NULL;
static ProtocolDispatcher* g_dispatcher = NULL;
static volatile bool      g_running    = false;
static ShmWriter*         g_shm_writer = NULL;

// Configurable options
static int  g_flow_interval  = 10;      /* -t seconds */
static bool g_verbose        = false;   /* -v flag */
static const char* g_json_file = NULL;  /* -o file */
static FILE* g_json_fp       = NULL;

// Bandwidth tracking
static uint64_t g_last_packets  = 0;
static uint64_t g_last_bytes    = 0;
static time_t   g_last_bw_time  = 0;

// 周期清理超时/关闭会话的间隔 (秒)。
// UDP 无 FIN/RST, 会话只能依赖超时回收; TCP 关闭后的会话也由这里统一回收。
#define SESSION_CLEANUP_INTERVAL 5
static time_t g_last_cleanup_time = 0;

/* 周期打印实时视图的时间戳 (秒); 0 表示尚未初始化 */
static time_t g_last_print_time = 0;

// ============================================================
// Signal handling
// ============================================================
static void signal_handler(int sig) {
    (void)sig;
    printf("\nStopping capture...\n");
    g_running = false;
    if (g_capture) {
        packet_capture_stop(g_capture);
    }
}

// ============================================================
// IP formatting helpers
// ============================================================
static const char* format_ipv4(uint32_t ip) {
    /* 环形缓冲池：同一 printf 中多次调用 format_ipv4 会返回同一静态缓冲区的
       指针，后一次写入会覆盖前一次，导致两个 IP 字段显示相同值。
       这里用 4 个槽位轮换，保证单次表达式内最多 4 次调用互不干扰。 */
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

// ============================================================
// Protocol hierarchy aggregation context
// ============================================================
typedef struct {
    char     name[32];
    uint64_t packets;
    uint64_t bytes;
    uint64_t reqs;
    uint64_t rsps;
    uint32_t sessions;
} ProtoEntry;

typedef struct {
    ProtoEntry entries[32];
    uint32_t   count;
} ProtoCtx;

static void collect_proto_stats(const ProtocolSession* session, void* user_data) {
    ProtoCtx* ctx = (ProtoCtx*)user_data;
    const char* pname = "???";
    if (session->streams && session->streams->protocol_name[0]) {
        pname = session->streams->protocol_name;
    }

    /* find or create */
    uint32_t i;
    for (i = 0; i < ctx->count; i++) {
        if (strcmp(ctx->entries[i].name, pname) == 0) break;
    }
    if (i == ctx->count && ctx->count < 32) {
        memset(&ctx->entries[i], 0, sizeof(ctx->entries[i]));
        strncpy(ctx->entries[i].name, pname, sizeof(ctx->entries[i].name) - 1);
        ctx->count++;
    }
    if (i >= ctx->count) return;

    ctx->entries[i].packets  += session->packet_count;
    ctx->entries[i].bytes    += session->byte_count;
    ctx->entries[i].reqs     += session->req_packets;
    ctx->entries[i].rsps     += session->rsp_packets;
    ctx->entries[i].sessions += 1;
}

/* Sort by bytes descending */
static int proto_cmp_desc(const void* a, const void* b) {
    const ProtoEntry* pa = (const ProtoEntry*)a;
    const ProtoEntry* pb = (const ProtoEntry*)b;
    if (pa->bytes > pb->bytes) return -1;
    if (pa->bytes < pb->bytes) return 1;
    return 0;
}

// ============================================================
// Flow table printing
// ============================================================
typedef struct {
    int index;
} FlowTableCtx;

static void print_flow_entry(const ProtocolSession* session, void* user_data) {
    FlowTableCtx* ctx = (FlowTableCtx*)user_data;

    uint32_t sip = session->initiator_ip;
    uint16_t sport = session->initiator_port;
    uint32_t dip = (session->key.src_ip == sip)
                      ? session->key.dst_ip : session->key.src_ip;
    uint16_t dport = (session->key.src_port == sport)
                        ? session->key.dst_port : session->key.src_port;

    const char* proto_name = "???";
    if (session->streams) proto_name = session->streams->protocol_name;

    const char* transport = (session->key.protocol == IP_PROTO_TCP) ? "TCP" : "UDP";

    time_t age  = time(NULL) - session->created_time;
    time_t idle = time(NULL) - session->last_active_time;

    printf("  %-4d %-6s %-5s %15s:%-5u -> %15s:%-5u  pk=%-6llu  b=%-8s  req=%-4llu rsp=%-4llu age=%lds idle=%lds\n",
           ctx->index, proto_name, transport,
           format_ipv4(sip), sport, format_ipv4(dip), dport,
           (unsigned long long)session->packet_count,
           format_bytes(session->byte_count),
           (unsigned long long)session->req_packets,
           (unsigned long long)session->rsp_packets,
           (long)age, (long)idle);
    ctx->index++;
}

static void print_flow_table(void) {
    if (!g_dispatcher) return;

    SessionManager* mgr = protocol_dispatcher_get_session_manager(g_dispatcher);
    size_t count = session_manager_session_count(mgr);

    printf("\n");
    printf("=== Flow Table (%zu sessions) ===\n", count);
    printf("  %-4s %-6s %-5s %15s:%-5s -> %15s:%-5s  %-8s %-10s %-6s %-6s %s\n",
           "#", "Proto", "Trans", "Src IP", "Port", "Dst IP", "Port",
           "Packets", "Bytes", "Req", "Rsp", "Age/Idle");
    printf("  %-4s %-6s %-5s %15s %-5s    %15s %-5s  %-8s %-10s %-6s %-6s %s\n",
           "----", "------", "-----",
           "---------------", "-----", "---------------", "-----",
           "--------", "----------", "------", "------", "--------");

    FlowTableCtx ctx = {1};
    if (mgr) session_manager_foreach(mgr, print_flow_entry, &ctx);
    printf("\n");
}

// ============================================================
// Protocol hierarchy printing
// ============================================================
static void print_protocol_hierarchy(void) {
    if (!g_dispatcher) return;

    SessionManager* mgr = protocol_dispatcher_get_session_manager(g_dispatcher);

    ProtoCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    if (mgr) session_manager_foreach(mgr, collect_proto_stats, &ctx);

    if (ctx.count == 0) return;

    /* Sort by bytes descending */
    qsort(ctx.entries, ctx.count, sizeof(ProtoEntry), proto_cmp_desc);

    /* Compute totals */
    uint64_t total_pkts = 0, total_bytes = 0;
    for (uint32_t i = 0; i < ctx.count; i++) {
        total_pkts  += ctx.entries[i].packets;
        total_bytes += ctx.entries[i].bytes;
    }

    printf("\n=== Protocol Hierarchy ===\n");
    printf("  %-12s %10s %10s %10s %10s %8s\n",
           "Protocol", "Packets", "%Pkts", "Bytes", "%Bytes", "Sessions");
    printf("  %-12s %10s %10s %10s %10s %8s\n",
           "------------", "----------", "----------",
           "----------", "----------", "--------");

    for (uint32_t i = 0; i < ctx.count; i++) {
        ProtoEntry* e = &ctx.entries[i];
        double pkt_pct = total_pkts  ? (100.0 * e->packets / total_pkts) : 0;
        double byte_pct = total_bytes ? (100.0 * e->bytes   / total_bytes) : 0;

        printf("  %-12s %10llu %9.1f%% %10s %9.1f%% %8u\n",
               e->name,
               (unsigned long long)e->packets, pkt_pct,
               format_bytes(e->bytes), byte_pct,
               e->sessions);
    }

    printf("  %-12s %10s %10s %10s %10s %8s\n",
           "------------", "----------", "----------",
           "----------", "----------", "--------");
    printf("  %-12s %10llu %10s %10s %10s %8s\n",
           "Total", (unsigned long long)total_pkts, "",
           format_bytes(total_bytes), "", "");
    printf("\n");
}

// ============================================================
// Bandwidth display
// ============================================================
static void print_bandwidth(void) {
    if (!g_dispatcher) return;

    SessionManager* mgr = protocol_dispatcher_get_session_manager(g_dispatcher);

    CaptureStats stats;
    if (g_capture) packet_capture_get_stats(g_capture, &stats);

    time_t now = time(NULL);

    uint64_t pkt_rate  = 0;
    uint64_t byte_rate = 0;

    if (g_last_bw_time > 0 && now > g_last_bw_time) {
        time_t elapsed = now - g_last_bw_time;
        pkt_rate  = (stats.packets_received - g_last_packets) / (uint64_t)elapsed;
        byte_rate = (stats.bytes_received   - g_last_bytes)   / (uint64_t)elapsed;
    }

    g_last_packets = stats.packets_received;
    g_last_bytes   = stats.bytes_received;
    g_last_bw_time = now;

    size_t session_count = mgr ? session_manager_session_count(mgr) : 0;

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

// ============================================================
// JSON log helpers
// ============================================================
typedef struct {
    FILE* fp;
    int   first;
} JsonSessCtx;

static void json_log_session(const ProtocolSession* session, void* user_data) {
    JsonSessCtx* ctx = (JsonSessCtx*)user_data;
    if (!ctx || !ctx->fp) return;

    uint32_t sip = session->initiator_ip;
    uint16_t sport = session->initiator_port;
    uint32_t dip = (session->key.src_ip == sip)
                      ? session->key.dst_ip : session->key.src_ip;
    uint16_t dport = (session->key.src_port == sport)
                        ? session->key.dst_port : session->key.src_port;

    const char* proto = "???";
    if (session->streams) proto = session->streams->protocol_name;
    const char* transport = (session->key.protocol == IP_PROTO_TCP) ? "TCP" : "UDP";

    time_t age = time(NULL) - session->created_time;

    /* 首个条目前不加逗号, 其余前置逗号, 避免尾逗号导致非法 JSON */
    if (!ctx->first) fprintf(ctx->fp, ",\n");
    ctx->first = 0;

    fprintf(ctx->fp, "    {\"proto\":\"%s\",\"transport\":\"%s\","
                "\"src\":\"%s:%u\",\"dst\":\"%s:%u\","
                "\"packets\":%llu,\"bytes\":%llu,"
                "\"req\":%llu,\"rsp\":%llu,\"age_s\":%ld}",
            proto, transport,
            format_ipv4(sip), sport, format_ipv4(dip), dport,
            (unsigned long long)session->packet_count,
            (unsigned long long)session->byte_count,
            (unsigned long long)session->req_packets,
            (unsigned long long)session->rsp_packets,
            (long)age);
}

static void json_export(void) {
    if (!g_json_file || !g_json_fp) return;
    FILE* fp = g_json_fp;

    SessionManager* mgr = protocol_dispatcher_get_session_manager(g_dispatcher);
    CaptureStats stats;
    if (g_capture) packet_capture_get_stats(g_capture, &stats);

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
    JsonSessCtx jsctx;
    jsctx.fp = fp;
    jsctx.first = 1;
    if (mgr) {
        session_manager_foreach(mgr, json_log_session, &jsctx);
    }
    /* 条目间已用前置逗号分隔, 无尾逗号; 0 个会话也是合法 JSON */
    fprintf(fp, "\n  ]\n}\n");
}

// ============================================================
// 按需快照 (pull 模型, 替代原定时器线程)
//   原实现用独立定时器线程每秒 cleanup + 写 shm 快照, 与抓包线程并发
//   访问会话哈希表, 链表节点被一边遍历一边 free -> use-after-free 段错误。
//   现改为 pull 模型: shell 需要查看时 SetEvent(SHM_SNAPSHOT_REQ_EVENT)
//   通知本进程; 本进程在抓包主循环的 idle 回调里(抓包线程, 与修改会话表
//   的是同一线程)消费该事件并 shm_writer_update 写一次快照。
//   全程单线程访问会话表, 无并发竞争, 无需锁。
//   会话回收: 在本 idle 回调内周期调用 session_manager_cleanup (抓包线程);
//   UDP 会话依赖超时回收, TCP 关闭(RST/双向 FIN)会话标记 CLOSED 后由
//   cleanup 统一回收, 期间 SHM 快照可见 CLOSING/CLOSED 状态。
// ============================================================
#ifdef _WIN32
static HANDLE g_snap_req_event = NULL;
#endif

/* 抓包主循环每轮调用的空闲回调 (抓包线程, 与修改会话表的是同一线程) */
static void capture_idle(void* user_data) {
    (void)user_data;

    /* 周期清理超时/关闭会话 (UDP 无 FIN/RST 即时回收, 依赖超时; TCP 关闭会话
       在状态置 CLOSED 后也由这里回收)。与抓包同线程, 无并发竞争。 */
    time_t now = time(NULL);
    if (now - g_last_cleanup_time >= SESSION_CLEANUP_INTERVAL) {
        if (g_dispatcher) {
            session_manager_cleanup(
                protocol_dispatcher_get_session_manager(g_dispatcher));
        }
        g_last_cleanup_time = now;
    }

    /* 周期打印实时流量表/带宽/协议层级, 让 -t 间隔真正生效
       (脱离独立 Shell 也能在抓包进程控制台看到实时视图)。
       与抓包同线程, 无并发竞争。 */
    if (g_flow_interval > 0) {
        if (g_last_print_time == 0) {
            g_last_print_time = now;
        } else if (now - g_last_print_time >= (time_t)g_flow_interval) {
            print_flow_table();
            print_bandwidth();
            print_protocol_hierarchy();
            g_last_print_time = now;
        }
    }

#ifdef _WIN32
    /* 响应 shell 的按需快照请求 */
    if (g_snap_req_event && g_shm_writer && g_dispatcher) {
        /* 非阻塞检查事件; auto-reset 事件消费后自动复位 */
        if (WaitForSingleObject(g_snap_req_event, 0) == WAIT_OBJECT_0) {
            shm_writer_update(g_shm_writer, g_dispatcher, g_capture);
        }
    }
#endif
}

// ============================================================
// Transaction callback
// ============================================================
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

// ============================================================
// Packet callback
// ============================================================
static void packet_handler(const CapturedPacket* packet, void* user_data) {
    ProtocolDispatcher* disp = (ProtocolDispatcher*)user_data;

    bool is_new = false;
    const char* protocol = protocol_dispatcher_dispatch_ex(disp, packet, &is_new);

    if (g_verbose && protocol) {
        const char* transport = (packet->ip_protocol == IP_PROTO_TCP) ? "TCP" : "UDP";
        printf("[PKT] %s %s:%u -> %s:%u  proto=%s  len=%zu  flags=0x%02X\n",
               transport,
               packet->is_ipv6 ? "[v6]" : format_ipv4(packet->src_ip),
               packet->src_port,
               packet->is_ipv6 ? "[v6]" : format_ipv4(packet->dst_ip),
               packet->dst_port,
               protocol, packet->payload_length, packet->tcp_flags);
    } else if (is_new && protocol) {
        const char* transport = (packet->ip_protocol == IP_PROTO_TCP) ? "TCP" : "UDP";
        printf("[NEW] [%s] %s:%u -> %s:%u (%s)\n",
               protocol,
               packet->is_ipv6 ? "[v6]" : format_ipv4(packet->src_ip),
               packet->src_port,
               packet->is_ipv6 ? "[v6]" : format_ipv4(packet->dst_ip),
               packet->dst_port, transport);
    }
}

// ============================================================
// Help and interface listing
// ============================================================
static void print_usage(const char* prog) {
    printf("Usage: %s [options]\n", prog);
    printf("Options:\n");
    printf("  -i <interface>   Network interface (name or index)\n");
    printf("  -r <pcap_file>   Read from pcap file (offline analysis)\n");
    printf("  -l               List available interfaces\n");
    printf("  -f <filter>      BPF filter (default: \"tcp or udp\")\n");
    printf("  -n <count>       Stop after N packets (0=infinite)\n");
    printf("  -t <seconds>     Flow table interval (default: 10)\n");
    printf("  -v               Verbose: print every packet\n");
    printf("  -o <file>        JSON summary output on exit\n");
    printf("  -p               Disable promiscuous mode\n");
    printf("  -h               Show this help\n");
}

static void list_interfaces(void) {
    NetworkInterface ifaces[32];
    int count = packet_capture_list_interfaces(ifaces, 32);

    if (count < 0) {
        fprintf(stderr, "Failed to list interfaces\n");
        return;
    }

    printf("Available interfaces:\n");
    for (int i = 0; i < count; i++) {
        uint32_t ip = ntohl(ifaces[i].ip_addr);
        printf("  [%d] %s\n", i, ifaces[i].name);
        if (ifaces[i].description[0]) {
            printf("      %s\n", ifaces[i].description);
        }
        if (ip != 0) {
            printf("      IP: %u.%u.%u.%u\n",
                   (ip >> 24) & 0xFF, (ip >> 16) & 0xFF,
                   (ip >> 8) & 0xFF, ip & 0xFF);
        }
    }
    printf("Total: %d interfaces\n", count);
}

// ============================================================
// main
// ============================================================
int main(int argc, char* argv[]) {
    const char* device     = NULL;
    const char* pcap_file  = NULL;
    const char* filter     = "tcp or udp";
    int         max_packets = 0;
    bool        do_list     = false;
    bool        promisc     = true;

    /* Parse arguments */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-l") == 0) {
            do_list = true;
        } else if (strcmp(argv[i], "-i") == 0 && i + 1 < argc) {
            device = argv[++i];
        } else if (strcmp(argv[i], "-r") == 0 && i + 1 < argc) {
            pcap_file = argv[++i];
        } else if (strcmp(argv[i], "-f") == 0 && i + 1 < argc) {
            filter = argv[++i];
        } else if (strcmp(argv[i], "-n") == 0 && i + 1 < argc) {
            max_packets = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-t") == 0 && i + 1 < argc) {
            g_flow_interval = atoi(argv[++i]);
            if (g_flow_interval < 1) g_flow_interval = 1;
        } else if (strcmp(argv[i], "-v") == 0) {
            g_verbose = true;
        } else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            g_json_file = argv[++i];
        } else if (strcmp(argv[i], "-p") == 0) {
            promisc = false;
        } else if (strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        }
    }

    set_language_mode(LANGUAGE_MODE_ENGLISH);

    if (do_list) {
        list_interfaces();
        return 0;
    }

    /* Open JSON output file early if specified */
    if (g_json_file) {
        g_json_fp = fopen(g_json_file, "w");
        if (!g_json_fp) {
            fprintf(stderr, "Cannot open JSON output: %s\n", g_json_file);
            return 1;
        }
    }

    /* Interactive interface selection (skip if using pcap file) */
    NetworkInterface ifaces[32];
    int iface_count = 0;
    char selected_device[256] = {0};

    if (!device && !pcap_file) {
        iface_count = packet_capture_list_interfaces(ifaces, 32);
        if (iface_count <= 0) {
            fprintf(stderr, "No interfaces found. Run as administrator "
                    "or use -r to read a pcap file.\n");
            return 1;
        }

        list_interfaces();
        printf("\nSelect interface [0-%d]: ", iface_count - 1);
        fflush(stdout);

        int idx = -1;
        if (scanf("%d", &idx) != 1 || idx < 0 || idx >= iface_count) {
            fprintf(stderr, "Invalid selection\n");
            return 1;
        }
        strncpy(selected_device, ifaces[idx].name, sizeof(selected_device) - 1);
        device = selected_device;
    }

    printf("=== Packet Capture & Protocol Decoder ===\n");
    if (pcap_file) {
        printf("Pcap file:   %s\n", pcap_file);
    } else {
        printf("Interface:   %s\n", device);
        printf("Promiscuous: %s\n", promisc ? "yes" : "no");
    }
    printf("Filter:      %s\n", filter);
    printf("Flow table:  every %ds\n", g_flow_interval);
    printf("Verbose:     %s\n", g_verbose ? "yes" : "no");
    if (g_json_file) printf("JSON output: %s\n", g_json_file);
    printf("Press Ctrl+C to stop\n\n");

    /* Init memory stats */
    memory_stats_init();

    /* Create dispatcher */
    g_dispatcher = protocol_dispatcher_create();
    if (!g_dispatcher) {
        fprintf(stderr, "Failed to create dispatcher\n");
        if (g_json_fp) fclose(g_json_fp);
        return 1;
    }

    protocol_dispatcher_set_txn_callback(g_dispatcher,
                                         on_transaction_complete, NULL);
    protocol_dispatcher_register_defaults(g_dispatcher);

    /* Create capture engine */
    PacketCapture* capture = packet_capture_create();
    if (!capture) {
        fprintf(stderr, "Failed to create capture engine\n");
        protocol_dispatcher_destroy(g_dispatcher);
        if (g_json_fp) fclose(g_json_fp);
        return 1;
    }

    if (pcap_file) {
        if (!packet_capture_open_file(capture, pcap_file)) {
            fprintf(stderr, "Failed to open pcap file: %s\n", pcap_file);
            packet_capture_destroy(capture);
            protocol_dispatcher_destroy(g_dispatcher);
            if (g_json_fp) fclose(g_json_fp);
            return 1;
        }
    } else {
        if (!packet_capture_open(capture, device, promisc)) {
            fprintf(stderr, "Failed to open device: %s\n", device);
            packet_capture_destroy(capture);
            protocol_dispatcher_destroy(g_dispatcher);
            if (g_json_fp) fclose(g_json_fp);
            return 1;
        }
    }

    if (!packet_capture_set_filter(capture, filter)) {
        fprintf(stderr, "Warning: Failed to set filter\n");
    }

    packet_capture_set_callback(capture, packet_handler, g_dispatcher);

    g_capture = capture;
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    g_running = true;

    /* 创建按需快照请求事件 (auto-reset, 非信号态)。shell 拉取时 SetEvent,
       抓包主循环 idle 回调消费并写一次 shm 快照 (同线程, 无并发)。 */
#ifdef _WIN32
    g_snap_req_event = CreateEventA(NULL, FALSE, FALSE, SHM_SNAPSHOT_REQ_EVENT);
#endif

    /* 创建 SHM writer (shell 通过共享内存被动读取) */
    g_shm_writer = shm_writer_create();

    /* 设置空闲回调: 抓包主循环每轮调用, 在抓包线程内响应 shell 快照拉取 */
    packet_capture_set_idle_callback(capture, capture_idle, NULL);

    /* Main capture loop (blocking) */
    packet_capture_start(capture, max_packets);

    /* Shutdown */
#ifdef _WIN32
    if (g_snap_req_event) {
        CloseHandle(g_snap_req_event);
        g_snap_req_event = NULL;
    }
#endif
    shm_writer_destroy(g_shm_writer);
    g_shm_writer = NULL;

    /* Final statistics */
    printf("\n");
    printf("============================================================\n");
    printf("  FINAL CAPTURE STATISTICS\n");
    printf("============================================================\n");

    CaptureStats stats;
    packet_capture_get_stats(capture, &stats);
    printf("  Packets received:  %llu\n", (unsigned long long)stats.packets_received);
    printf("  TCP packets:       %llu\n", (unsigned long long)stats.tcp_packets);
    printf("  UDP packets:       %llu\n", (unsigned long long)stats.udp_packets);
    printf("  Other packets:     %llu\n", (unsigned long long)stats.other_packets);
    printf("  Bytes received:    %llu (%s)\n",
           (unsigned long long)stats.bytes_received,
           format_bytes(stats.bytes_received));
    printf("  Packets dropped:   %llu\n", (unsigned long long)stats.packets_dropped);
    printf("  Dispatched:        %llu\n", (unsigned long long)g_dispatcher->dispatched_count);
    printf("  Unknown protocol:  %llu\n", (unsigned long long)g_dispatcher->unknown_count);
    printf("  Active sessions:   %zu\n",
           session_manager_session_count(
               protocol_dispatcher_get_session_manager(g_dispatcher)));
    printf("============================================================\n");

    /* Final protocol hierarchy */
    print_protocol_hierarchy();

    /* Final flow table */
    print_flow_table();

    /* JSON export */
    if (g_json_fp) {
        json_export();
        fclose(g_json_fp);
        printf("JSON summary written to: %s\n", g_json_file);
    }

    /* Cleanup */
    packet_capture_destroy(capture);
    protocol_dispatcher_destroy(g_dispatcher);
    g_dispatcher = NULL;
    memory_stats_shutdown();

    printf("=== Done ===\n");
    return 0;
}
