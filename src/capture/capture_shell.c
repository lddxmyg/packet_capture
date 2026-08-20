/**
 * capture_shell.c — Cross-process monitoring shell
 *
 * Standalone executable that reads real-time data from packet_capture.exe
 * via Windows shared memory.
 * Commands: sessions, stats, memory, watch, top, session, protocols, bandwidth, help, quit
 */

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ctype.h>
#include <conio.h>   /* _getch: 逐字符输入, 拦截 Tab 实现补全 */
#include <io.h>      /* _isatty: 区分交互终端与管道输入 */

#include "shared_memory_protocol.h"

#pragma comment(lib, "ws2_32.lib")

/* ---- Shared memory reader ---- */
typedef struct {
    HANDLE hMapFile;
    HANDLE hMutex;
    HANDLE hSnapReq;   /* 快照请求事件: SetEvent 通知抓包进程按需写一次快照 */
    void*  pBuf;
} ShmReader;

static ShmReader* shm_reader_open(void) {
    ShmReader* r = (ShmReader*)calloc(1, sizeof(ShmReader));
    if (!r) return NULL;

    r->hMapFile = OpenFileMappingA(FILE_MAP_READ, FALSE, SHM_NAME);
    if (!r->hMapFile) { free(r); return NULL; }

    r->pBuf = MapViewOfFile(r->hMapFile, FILE_MAP_READ, 0, 0, 0);
    if (!r->pBuf) { CloseHandle(r->hMapFile); free(r); return NULL; }

    r->hMutex = OpenMutexA(SYNCHRONIZE, FALSE, SHM_MUTEX_NAME);

    /* 打开快照请求事件 (抓包进程未运行时为 NULL, shm_request_snapshot 会跳过) */
    r->hSnapReq = OpenEventA(EVENT_MODIFY_STATE, FALSE, SHM_SNAPSHOT_REQ_EVENT);
    return r;
}

static void shm_reader_close(ShmReader* r) {
    if (!r) return;
    if (r->hSnapReq)  CloseHandle(r->hSnapReq);
    if (r->pBuf)      UnmapViewOfFile(r->pBuf);
    if (r->hMutex)    CloseHandle(r->hMutex);
    if (r->hMapFile)  CloseHandle(r->hMapFile);
    free(r);
}

static int shm_lock(ShmReader* r) {
    if (!r->hMutex) return 1;
    return WaitForSingleObject(r->hMutex, 200) == WAIT_OBJECT_0;
}

static void shm_unlock(ShmReader* r) {
    if (r->hMutex) ReleaseMutex(r->hMutex);
}

static int shm_valid(ShmReader* r) {
    if (!r || !r->pBuf) return 0;
    const SharedMemoryHeader* hdr = (const SharedMemoryHeader*)r->pBuf;
    return hdr->magic == SHM_MAGIC && hdr->version >= 2;
}

/* 按需拉取新鲜快照: SetEvent 通知抓包进程写一次 shm, 然后轮询 snapshot_seq
   递增即说明新快照已就绪。捕获进程在抓包主循环 idle 回调(同线程)里消费事件,
   单线程访问会话表, 无并发竞争。 */
static void shm_request_snapshot(ShmReader* r) {
    if (!r || !r->hSnapReq) return;

    uint64_t prev = 0;
    if (shm_lock(r)) {
        const SharedMemoryHeader* hdr = (const SharedMemoryHeader*)r->pBuf;
        prev = hdr->snapshot_seq;
        shm_unlock(r);
    }
    if (!SetEvent(r->hSnapReq)) return;

    /* 轮询 seq, 最多约 1.5s (捕获主循环读超时 1s, 留余量) */
    for (int i = 0; i < 150; i++) {
        if (shm_lock(r)) {
            const SharedMemoryHeader* hdr = (const SharedMemoryHeader*)r->pBuf;
            uint64_t cur = hdr->snapshot_seq;
            shm_unlock(r);
            if (cur != prev) return;  /* 新快照就绪 */
        }
        Sleep(10);
    }
    /* 超时则用当前数据 (可能略旧) */
}

/* ---- Formatting helpers ---- */
static const char* fmt_ip(uint32_t ip) {
    /* 环形缓冲池：同一 printf 中多次调用 fmt_ip 会返回同一静态缓冲区的
       指针，后一次写入覆盖前一次，导致 src/dst 两个 IP 字段显示相同值。
       用 4 个槽位轮换，保证单次表达式内最多 4 次调用互不干扰。 */
    static char buf[4][32];
    static int idx = 0;
    char* b = buf[idx];
    idx = (idx + 1) % (int)(sizeof(buf) / sizeof(buf[0]));
    snprintf(b, sizeof(buf[0]), "%u.%u.%u.%u",
             (ip >> 24) & 0xFF, (ip >> 16) & 0xFF,
             (ip >> 8) & 0xFF, ip & 0xFF);
    return b;
}

static const char* fmt_bytes(uint64_t bytes) {
    /* 环形缓冲池：避免同一 printf 内多次调用互相覆盖（见 fmt_ip 注释） */
    static char buf[4][32];
    static int idx = 0;
    char* b = buf[idx];
    idx = (idx + 1) % (int)(sizeof(buf) / sizeof(buf[0]));
    if (bytes >= 1073741824ULL)
        snprintf(b, sizeof(buf[0]), "%.2f GB", (double)bytes / 1073741824.0);
    else if (bytes >= 1048576ULL)
        snprintf(b, sizeof(buf[0]), "%.2f MB", (double)bytes / 1048576.0);
    else if (bytes >= 1024ULL)
        snprintf(b, sizeof(buf[0]), "%.2f KB", (double)bytes / 1024.0);
    else
        snprintf(b, sizeof(buf[0]), "%llu B", (unsigned long long)bytes);
    return b;
}

static const char* fmt_rate(uint64_t per_sec) {
    /* 环形缓冲池：避免同一 printf 内多次调用互相覆盖（见 fmt_ip 注释） */
    static char buf[4][32];
    static int idx = 0;
    char* b = buf[idx];
    idx = (idx + 1) % (int)(sizeof(buf) / sizeof(buf[0]));
    if (per_sec >= 1000000ULL)
        snprintf(b, sizeof(buf[0]), "%.1f M/s", (double)per_sec / 1000000.0);
    else if (per_sec >= 1000ULL)
        snprintf(b, sizeof(buf[0]), "%.1f K/s", (double)per_sec / 1000.0);
    else
        snprintf(b, sizeof(buf[0]), "%llu/s", (unsigned long long)per_sec);
    return b;
}

static const char* fmt_duration(int64_t seconds) {
    /* 环形缓冲池：避免同一 printf 内多次调用互相覆盖（见 fmt_ip 注释） */
    static char buf[4][32];
    static int idx = 0;
    char* b = buf[idx];
    idx = (idx + 1) % (int)(sizeof(buf) / sizeof(buf[0]));
    if (seconds < 60)
        snprintf(b, sizeof(buf[0]), "%llds", (long long)seconds);
    else if (seconds < 3600)
        snprintf(b, sizeof(buf[0]), "%lldm%llds",
                 (long long)(seconds / 60), (long long)(seconds % 60));
    else
        snprintf(b, sizeof(buf[0]), "%lldh%lldm",
                 (long long)(seconds / 3600),
                 (long long)((seconds % 3600) / 60));
    return b;
}

/* ---- Category name table (mirrors memory_stats.h enum) ---- */
static const char* shm_category_name(uint32_t cat) {
    static const char* names[] = {
        "UNKNOWN","FRAMEWORK","DECODER_MGR","DECODER",
        "DUMMY","PNG","GIF","AVI","MKV","AAC","FLV","MP3","M4A","OGG",
        "JPEG","BMP","TIFF","WebP","SVG","ICO","HEIC","FLAC",
        "WAV","WMA","AMR","MOV","MP4","MPEG","RMVB","WebM","WMV",
        "ModbusTCP","ModbusRTU","IEC104","DNP3",
        "EtherNetIP","PROFINET","EtherCAT","CANopen",
        "DeviceNet","CC-Link","POWERLINK","OPC-UA","ProfibusDP",
        "HTTP","DNS","FTP","SMTP","POP3","SNMP",
        "SMB","IMAP","TLS","DHCP","TFTP","TELNET","SSH","RDP",
        "SESSION_MGR","PROTO_SESSION","PROTO_STREAM"
    };
    uint32_t count = (uint32_t)(sizeof(names) / sizeof(names[0]));
    return (cat < count) ? names[cat] : "???";
}

/* ---- commands: sessions [filter] ---- */
static void cmd_sessions(ShmReader* r, const char* filter) {
    if (!shm_lock(r)) { printf("  (lock timeout)\n"); return; }

    const SharedMemoryHeader* hdr = (const SharedMemoryHeader*)r->pBuf;
    const uint8_t* base = (const uint8_t*)r->pBuf;
    const SharedSessionEntry* sessions =
        (const SharedSessionEntry*)(base + hdr->sessions_offset);
    uint32_t count = hdr->active_session_count;
    time_t now = time(NULL);

    printf("\n=== Sessions (%u active, seq=%llu) ===\n",
           count, (unsigned long long)hdr->snapshot_seq);
    printf("  %-4s %-8s %-5s %15s:%-5s -> %15s:%-5s  %-8s %-10s %-6s %-6s %s\n",
           "#","Proto","Trans","Src IP","Port","Dst IP","Port",
           "Packets","Bytes","Req","Rsp","Age/Idle");
    printf("  %-4s %-8s %-5s %15s %-5s    %15s %-5s  %-8s %-10s %-6s %-6s %s\n",
           "----","--------","-----","---------------","-----",
           "---------------","-----","--------","----------",
           "------","------","--------");

    int idx = 1;
    for (uint32_t i = 0; i < count && i < SHM_MAX_SESSIONS; i++) {
        const SharedSessionEntry* e = &sessions[i];

        /* Filtering */
        if (filter && filter[0]) {
            const char* transport = (e->protocol == 6) ? "tcp" : "udp";
            char pname_lower[32] = {0};
            for (int j = 0; j < 31 && e->protocol_name[j]; j++)
                pname_lower[j] = (char)tolower((unsigned char)e->protocol_name[j]);

            char filter_lower[64] = {0};
            size_t flen = strlen(filter);
            if (flen > 63) flen = 63;
            for (size_t j = 0; j < flen; j++)
                filter_lower[j] = (char)tolower((unsigned char)filter[j]);

            if (strcmp(filter_lower, transport) != 0 &&
                strstr(pname_lower, filter_lower) == NULL)
                continue;
        }

        /* Determine initiator direction */
        uint32_t sip = e->initiator_ip;
        uint16_t sport = e->initiator_port;
        uint32_t dip = (e->src_ip == sip) ? e->dst_ip : e->src_ip;
        uint16_t dport = (e->src_port == sport) ? e->dst_port : e->src_port;

        const char* transport = (e->protocol == 6) ? "TCP" : "UDP";
        long age  = (long)(now - (time_t)e->created_time);
        long idle = (long)(now - (time_t)e->last_active_time);

        printf("  %-4d %-8s %-5s %15s:%-5u -> %15s:%-5u  %-8llu %-10s %-6llu %-6llu %lds/%lds\n",
               idx, e->protocol_name, transport,
               fmt_ip(sip), sport, fmt_ip(dip), dport,
               (unsigned long long)e->packet_count, fmt_bytes(e->byte_count),
               (unsigned long long)e->req_packets, (unsigned long long)e->rsp_packets,
               age, idle);
        idx++;
    }
    printf("\n");
    shm_unlock(r);
}

/* ---- command: top [N] [sort] ---- */
typedef struct { int idx; uint64_t val; } TopEntry;

static int top_cmp_desc(const void* a, const void* b) {
    const TopEntry* pa = (const TopEntry*)a;
    const TopEntry* pb = (const TopEntry*)b;
    if (pa->val > pb->val) return -1;
    if (pa->val < pb->val) return 1;
    return 0;
}

static void cmd_top(ShmReader* r, int top_n, int sort_by_bytes) {
    if (top_n < 1) top_n = 10;

    if (!shm_lock(r)) { printf("  (lock timeout)\n"); return; }

    const SharedMemoryHeader* hdr = (const SharedMemoryHeader*)r->pBuf;
    const uint8_t* base = (const uint8_t*)r->pBuf;
    const SharedSessionEntry* sessions =
        (const SharedSessionEntry*)(base + hdr->sessions_offset);
    uint32_t count = hdr->active_session_count;
    if (count > SHM_MAX_SESSIONS) count = SHM_MAX_SESSIONS;

    /* Build sorted index */
    TopEntry* entries = (TopEntry*)calloc(count, sizeof(TopEntry));
    if (!entries) { shm_unlock(r); return; }

    for (uint32_t i = 0; i < count; i++) {
        entries[i].idx = (int)i;
        entries[i].val = sort_by_bytes ? sessions[i].byte_count
                                       : sessions[i].packet_count;
    }

    qsort(entries, count, sizeof(TopEntry), top_cmp_desc);

    int show = (int)count < top_n ? (int)count : top_n;
    const char* sort_label = sort_by_bytes ? "bytes" : "packets";

    printf("\n=== Top %d Sessions (by %s) ===\n", show, sort_label);
    printf("  %-4s %-8s %-5s %15s:%-5s -> %15s:%-5s  %-10s %-10s\n",
           "Rank","Proto","Trans","Src IP","Port","Dst IP","Port",
           "Packets","Bytes");
    printf("  %-4s %-8s %-5s %15s %-5s    %15s %-5s  %-10s %-10s\n",
           "----","--------","-----","---------------","-----",
           "---------------","-----","----------","----------");

    for (int i = 0; i < show; i++) {
        const SharedSessionEntry* e = &sessions[entries[i].idx];
        uint32_t sip = e->initiator_ip;
        uint16_t sport = e->initiator_port;
        uint32_t dip = (e->src_ip == sip) ? e->dst_ip : e->src_ip;
        uint16_t dport = (e->src_port == sport) ? e->dst_port : e->src_port;
        const char* transport = (e->protocol == 6) ? "TCP" : "UDP";

        printf("  %-4d %-8s %-5s %15s:%-5u -> %15s:%-5u  %-10llu %-10s\n",
               i + 1, e->protocol_name, transport,
               fmt_ip(sip), sport, fmt_ip(dip), dport,
               (unsigned long long)e->packet_count, fmt_bytes(e->byte_count));
    }

    free(entries);
    printf("\n");
    shm_unlock(r);
}

/* ---- command: session <N> (drill-down) ---- */
static void cmd_session_detail(ShmReader* r, int n) {
    if (n < 1) { printf("  Usage: session <number>\n"); return; }

    if (!shm_lock(r)) { printf("  (lock timeout)\n"); return; }

    const SharedMemoryHeader* hdr = (const SharedMemoryHeader*)r->pBuf;
    const uint8_t* base = (const uint8_t*)r->pBuf;
    const SharedSessionEntry* sessions =
        (const SharedSessionEntry*)(base + hdr->sessions_offset);
    uint32_t count = hdr->active_session_count;
    if (count > SHM_MAX_SESSIONS) count = SHM_MAX_SESSIONS;

    if (n > (int)count) {
        printf("  Session #%d not found (max: %u active sessions)\n", n, count);
        shm_unlock(r);
        return;
    }

    const SharedSessionEntry* e = &sessions[n - 1];

    uint32_t sip = e->initiator_ip;
    uint16_t sport = e->initiator_port;
    uint32_t dip = (e->src_ip == sip) ? e->dst_ip : e->src_ip;
    uint16_t dport = (e->src_port == sport) ? e->dst_port : e->src_port;
    const char* transport = (e->protocol == 6) ? "TCP" : "UDP";
    time_t now = time(NULL);
    long age  = (long)(now - (time_t)e->created_time);
    long idle = (long)(now - (time_t)e->last_active_time);

    printf("\n=== Session #%d Detail ===\n", n);
    printf("  Protocol:    %s over %s\n", e->protocol_name, transport);
    printf("  Initiator:   %s:%u  (first packet source)\n", fmt_ip(sip), sport);
    printf("  Peer:        %s:%u\n", fmt_ip(dip), dport);
    printf("  5-tuple:     %s:%u <-> %s:%u  (proto=%u)\n",
           fmt_ip(e->src_ip), e->src_port,
           fmt_ip(e->dst_ip), e->dst_port, e->protocol);
    printf("  State:       %s\n",
           e->state == 0 ? "ACTIVE" :
           e->state == 1 ? "CLOSING" : "CLOSED");
    printf("\n");
    printf("  --- Traffic ---\n");
    printf("  Packets:     %llu  (req=%llu, rsp=%llu)\n",
           (unsigned long long)e->packet_count,
           (unsigned long long)e->req_packets,
           (unsigned long long)e->rsp_packets);
    printf("  Bytes:       %llu (%s)\n",
           (unsigned long long)e->byte_count, fmt_bytes(e->byte_count));

    if (e->packet_count > 0) {
        double avg_pkt = (double)e->byte_count / (double)e->packet_count;
        printf("  Avg pkt:     %.0f bytes\n", avg_pkt);
    }

    if (e->req_packets > 0 && e->rsp_packets > 0 && age > 0) {
        double tps = (double)(e->req_packets + e->rsp_packets) / (double)age;
        printf("  Throughput:  %.2f tps\n", tps);
    }

    printf("\n");
    printf("  --- Timing ---\n");
    printf("  Created:     %s", ctime((const time_t*)&e->created_time));
    printf("  Last active: %s", ctime((const time_t*)&e->last_active_time));
    printf("  Age:         %s\n", fmt_duration(age));
    printf("  Idle:        %lds\n", idle);
    printf("\n");
    shm_unlock(r);
}

/* ---- command: protocols ---- */
static void cmd_protocols(ShmReader* r) {
    if (!shm_lock(r)) { printf("  (lock timeout)\n"); return; }

    const SharedMemoryHeader* hdr = (const SharedMemoryHeader*)r->pBuf;
    const uint8_t* base = (const uint8_t*)r->pBuf;

    /* Check for protocol stats block (v3+) */
    if (hdr->version < 3 || hdr->protocol_stats_offset == 0) {
        printf("\n  Protocol stats not available (requires capture v3+).\n");
        printf("  Restart packet_capture if recently upgraded.\n\n");
        shm_unlock(r);
        return;
    }

    const SharedProtocolStatsBlock* pb =
        (const SharedProtocolStatsBlock*)(base + hdr->protocol_stats_offset);
    uint32_t count = pb->protocol_count;
    if (count > SHM_MAX_PROTOCOLS) count = SHM_MAX_PROTOCOLS;

    /* Build sorted copy */
    typedef struct { uint32_t idx; uint64_t bytes; } SortEntry;
    SortEntry* sorted = (SortEntry*)calloc(count, sizeof(SortEntry));
    if (!sorted) { shm_unlock(r); return; }

    for (uint32_t i = 0; i < count; i++) {
        sorted[i].idx = i;
        sorted[i].bytes = pb->entries[i].byte_count;
    }

    /* Simple insertion sort by bytes descending */
    for (uint32_t i = 1; i < count; i++) {
        SortEntry k = sorted[i];
        int j = (int)i - 1;
        while (j >= 0 && sorted[j].bytes < k.bytes) {
            sorted[j + 1] = sorted[j];
            j--;
        }
        sorted[j + 1] = k;
    }

    /* Compute totals */
    uint64_t total_pkts = 0, total_bytes = 0;
    for (uint32_t i = 0; i < count; i++) {
        total_pkts  += pb->entries[i].packet_count;
        total_bytes += pb->entries[i].byte_count;
    }

    printf("\n=== Protocol Distribution (%u types) ===\n", count);
    printf("  %-14s %10s %9s %10s %9s %8s\n",
           "Protocol", "Packets", "%Pkts", "Bytes", "%Bytes", "Sessions");
    printf("  %-14s %10s %9s %10s %9s %8s\n",
           "--------------", "----------", "---------",
           "----------", "---------", "--------");

    for (uint32_t si = 0; si < count; si++) {
        uint32_t i = sorted[si].idx;
        const SharedProtocolEntry* e = &pb->entries[i];
        double pkt_pct  = total_pkts  ? (100.0 * e->packet_count / total_pkts)  : 0;
        double byte_pct = total_bytes ? (100.0 * e->byte_count   / total_bytes) : 0;

        printf("  %-14s %10llu %8.1f%% %10s %8.1f%% %8u\n",
               e->protocol_name,
               (unsigned long long)e->packet_count, pkt_pct,
               fmt_bytes(e->byte_count), byte_pct,
               e->session_count);
    }

    printf("  %-14s %10s %9s %10s %9s %8s\n",
           "--------------", "----------", "---------",
           "----------", "---------", "--------");
    printf("  %-14s %10llu %9s %10s %9s %8s\n",
           "Total", (unsigned long long)total_pkts, "",
           fmt_bytes(total_bytes), "", "");
    printf("\n");

    free(sorted);
    shm_unlock(r);
}

/* ---- command: bandwidth (real-time display) ---- */
static uint64_t g_prev_packets = 0;
static uint64_t g_prev_bytes   = 0;
static int64_t  g_prev_ts      = 0;

static void cmd_bandwidth(ShmReader* r) {
    if (!shm_lock(r)) { printf("  (lock timeout)\n"); return; }

    const SharedMemoryHeader* hdr = (const SharedMemoryHeader*)r->pBuf;

    uint64_t pkt_rate  = 0;
    uint64_t byte_rate = 0;

    if (g_prev_ts > 0 && hdr->snapshot_timestamp > g_prev_ts) {
        int64_t elapsed = hdr->snapshot_timestamp - g_prev_ts;
        if (elapsed > 0) {
            pkt_rate  = (hdr->packets_received - g_prev_packets) / (uint64_t)elapsed;
            byte_rate = (hdr->bytes_received   - g_prev_bytes)   / (uint64_t)elapsed;
        }
    }

    g_prev_packets = hdr->packets_received;
    g_prev_bytes   = hdr->bytes_received;
    g_prev_ts      = hdr->snapshot_timestamp;

    double loss_pct = 0;
    uint64_t total = hdr->packets_received + hdr->packets_dropped;
    if (total > 0) loss_pct = 100.0 * hdr->packets_dropped / total;

    printf("\n=== Real-time Bandwidth ===\n");
    printf("  Total packets: %12llu  |  Rate: %s pps\n",
           (unsigned long long)hdr->packets_received, fmt_rate(pkt_rate));
    printf("  Total bytes:   %12s  |  Rate: %sB/s\n",
           fmt_bytes(hdr->bytes_received), fmt_rate(byte_rate));
    printf("  TCP: %llu   UDP: %llu   Other: %llu\n",
           (unsigned long long)hdr->tcp_packets,
           (unsigned long long)hdr->udp_packets,
           (unsigned long long)hdr->other_packets);
    printf("  Dropped: %llu (%.2f%%)   Dispatched: %llu   Unknown: %llu\n",
           (unsigned long long)hdr->packets_dropped, loss_pct,
           (unsigned long long)hdr->dispatched_count,
           (unsigned long long)hdr->unknown_count);
    printf("  Active sessions: %u   Snapshot seq: %llu\n",
           hdr->active_session_count,
           (unsigned long long)hdr->snapshot_seq);

    /* Per-protocol bandwidth */
    if (hdr->version >= 3 && hdr->protocol_stats_offset > 0) {
        const SharedProtocolStatsBlock* pb =
            (const SharedProtocolStatsBlock*)((const uint8_t*)r->pBuf + hdr->protocol_stats_offset);
        uint32_t pc = pb->protocol_count;
        if (pc > SHM_MAX_PROTOCOLS) pc = SHM_MAX_PROTOCOLS;

        if (pc > 0) {
            printf("\n  %-14s %8s %10s %10s\n",
                   "Protocol", "Sessions", "Packets", "Bytes");
            printf("  %-14s %8s %10s %10s\n",
                   "--------------", "--------", "----------", "----------");
            for (uint32_t i = 0; i < pc; i++) {
                printf("  %-14s %8u %10llu %10s\n",
                       pb->entries[i].protocol_name,
                       pb->entries[i].session_count,
                       (unsigned long long)pb->entries[i].packet_count,
                       fmt_bytes(pb->entries[i].byte_count));
            }
        }
    }
    printf("\n");
    shm_unlock(r);
}

/* ---- command: stats ---- */
static void cmd_stats(ShmReader* r) {
    if (!shm_lock(r)) { printf("  (lock timeout)\n"); return; }

    const SharedMemoryHeader* hdr = (const SharedMemoryHeader*)r->pBuf;

    printf("\n=== Capture Statistics (seq=%llu) ===\n",
           (unsigned long long)hdr->snapshot_seq);
    printf("  Writer PID:       %u\n", hdr->writer_pid);
    printf("  SHM version:      %u\n", hdr->version);
    printf("  Packets received: %llu\n", (unsigned long long)hdr->packets_received);
    printf("  Packets dropped:  %llu\n", (unsigned long long)hdr->packets_dropped);
    printf("  Bytes received:   %llu (%s)\n",
           (unsigned long long)hdr->bytes_received, fmt_bytes(hdr->bytes_received));
    printf("  TCP packets:      %llu\n", (unsigned long long)hdr->tcp_packets);
    printf("  UDP packets:      %llu\n", (unsigned long long)hdr->udp_packets);
    printf("  Other packets:    %llu\n", (unsigned long long)hdr->other_packets);
    printf("  Dispatched:       %llu\n", (unsigned long long)hdr->dispatched_count);
    printf("  Unknown:          %llu\n", (unsigned long long)hdr->unknown_count);
    printf("  Active sessions:  %u\n", hdr->active_session_count);

    time_t ts = (time_t)hdr->snapshot_timestamp;
    if (ts > 0) {
        struct tm* t = localtime(&ts);
        char tbuf[64];
        strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S", t);
        printf("  Snapshot time:    %s\n", tbuf);
    }
    printf("\n");
    shm_unlock(r);
}

/* ---- command: memory [detail] ---- */
static void cmd_memory(ShmReader* r, int detail) {
    if (!shm_lock(r)) { printf("  (lock timeout)\n"); return; }

    const SharedMemoryHeader* hdr = (const SharedMemoryHeader*)r->pBuf;
    const uint8_t* base = (const uint8_t*)r->pBuf;
    const SharedMemoryStatsBlock* mem =
        (const SharedMemoryStatsBlock*)(base + hdr->memory_stats_offset);

    printf("\n=== Memory Statistics ===\n");
    printf("  Current:  %llu (%s)\n",
           (unsigned long long)mem->overall.current_allocated,
           fmt_bytes(mem->overall.current_allocated));
    printf("  Peak:     %llu (%s)\n",
           (unsigned long long)mem->overall.peak_allocated,
           fmt_bytes(mem->overall.peak_allocated));
    printf("  Total allocated: %llu\n", (unsigned long long)mem->overall.total_allocated);
    printf("  Total freed:     %llu (%s)\n",
           (unsigned long long)mem->overall.total_freed,
           fmt_bytes(mem->overall.total_freed));
    printf("  Alloc count:     %llu\n", (unsigned long long)mem->overall.allocation_count);
    printf("  Free count:      %llu\n", (unsigned long long)mem->overall.free_count);

    /* By-module summary */
    uint32_t mod_count = mem->module_count;
    if (mod_count > SHM_MAX_MODULES) mod_count = SHM_MAX_MODULES;
    if (mod_count > 0) {
        printf("\n  --- By Module ---\n");
        printf("  %-12s %12s %12s %12s %10s %10s\n",
               "Module","Current","Peak","Freed","Allocs","Frees");
        printf("  %-12s %12s %12s %12s %10s %10s\n",
               "------------","------------","------------","------------",
               "----------","----------");
        for (uint32_t i = 0; i < mod_count; i++) {
            const SharedModuleStatsEntry* e = &mem->by_module[i];
            if (e->allocation_count == 0) continue;
            printf("  %-12s %12s %12s %12s %10llu %10llu\n",
                   (i == 0 ? "Framework" : i == 1 ? "Image" :
                    i == 2 ? "Audio" : i == 3 ? "Video" :
                    i == 4 ? "IoT" : i == 5 ? "Protocol" : "Session"),
                   fmt_bytes(e->current_allocated),
                   fmt_bytes(e->peak_allocated),
                   fmt_bytes(e->total_freed),
                   (unsigned long long)e->allocation_count,
                   (unsigned long long)e->free_count);
        }
    }

    /* Category detail */
    if (detail) {
        uint32_t cat_count = mem->category_count;
        if (cat_count > SHM_MAX_CATEGORIES) cat_count = SHM_MAX_CATEGORIES;

        printf("\n  --- By Category ---\n");
        printf("  %-16s %12s %12s %12s %10s %10s\n",
               "Category","Current","Peak","Freed","Allocs","Frees");
        printf("  %-16s %12s %12s %12s %10s %10s\n",
               "----------------","------------","------------","------------",
               "----------","----------");
        for (uint32_t i = 0; i < cat_count; i++) {
            const SharedMemoryStatsEntry* e = &mem->by_category[i];
            if (e->allocation_count == 0 && e->free_count == 0) continue;
            printf("  %-16s %12s %12s %12s %10llu %10llu\n",
                   shm_category_name(i),
                   fmt_bytes(e->current_allocated),
                   fmt_bytes(e->peak_allocated),
                   fmt_bytes(e->total_freed),
                   (unsigned long long)e->allocation_count,
                   (unsigned long long)e->free_count);
        }
    }
    printf("\n");
    shm_unlock(r);
}

/* ---- command: help ---- */
static void cmd_help(void) {
    printf("\nCapture Shell Commands:\n");
    printf("  sessions [filter]  List active sessions (filter: tcp, udp, or protocol)\n");
    printf("  top [N] [bytes]    Top N sessions by packets (or 'bytes')\n");
    printf("  session <N>        Detail view of session #N\n");
    printf("  protocols          Protocol hierarchy and distribution\n");
    printf("  bandwidth          Real-time bandwidth and per-protocol rates\n");
    printf("  stats              Capture statistics snapshot\n");
    printf("  memory [detail]    Memory overview (detail: by category)\n");
    printf("  watch [seconds]    Auto-refresh (default 2s, Ctrl+C to stop)\n");
    printf("  clear              Clear screen\n");
    printf("  help               Show this help\n");
    printf("  quit / exit        Exit shell\n\n");
}

/* ---- command: watch ---- */
static volatile int g_watch_running = 0;

static BOOL WINAPI watch_ctrl_handler(DWORD type) {
    if (type == CTRL_C_EVENT) { g_watch_running = 0; return TRUE; }
    return FALSE;
}

static void cmd_watch(ShmReader* r, int interval) {
    if (interval < 1) interval = 2;

    printf("Watch mode (refresh every %ds, Ctrl+C to stop)...\n", interval);
    g_watch_running = 1;
    SetConsoleCtrlHandler(watch_ctrl_handler, TRUE);

    while (g_watch_running) {
        system("cls");
        if (!shm_valid(r)) {
            printf("[!] Capture process not running or shared memory invalid.\n");
        } else {
            shm_request_snapshot(r);  /* 每次刷新前拉一次新鲜快照 */
            cmd_bandwidth(r);
            cmd_protocols(r);
            cmd_top(r, 5, 1); /* top 5 by bytes */
        }
        printf("-- watch (every %ds, Ctrl+C to stop) --\n", interval);

        for (int i = 0; i < interval * 10 && g_watch_running; i++) {
            Sleep(100);
        }
    }

    SetConsoleCtrlHandler(watch_ctrl_handler, FALSE);
    printf("\nWatch stopped.\n");
}

/* ---- Prefix matching for command dispatch ---- */
typedef struct {
    const char* name;
    int         min_len;      /* minimum unique prefix length */
    int         has_args;     /* 0=single-word, 1=accepts args */
} CmdDef;

static const CmdDef g_commands[] = {
    {"help",      2, 0},  /* he */
    {"clear",     2, 0},  /* cl */
    {"quit",      1, 0},  /* q */
    {"exit",      1, 0},  /* e */
    {"stats",     2, 0},  /* st */
    {"protocols", 1, 0},  /* p */
    {"bandwidth", 1, 0},  /* b */
    {"sessions",  2, 1},  /* se */
    {"session",   5, 1},  /* sessi (or session) */
    {"top",       1, 1},  /* t */
    {"memory",    1, 1},  /* m */
    {"watch",     1, 1},  /* w */
};

/* Try prefix match; returns CmdDef* or NULL if ambiguous / no match.
 * If *out_arg is set, it points past the command word in the original line. */
static const CmdDef* cmd_prefix_match(const char* line, const char** out_arg) {
    /* Extract first word */
    const char* p = line;
    while (*p && !isspace((unsigned char)*p)) p++;
    size_t word_len = p - line;

    if (word_len == 0) return NULL;

    /* Set arg pointer (skip whitespace) */
    const char* arg = p;
    while (*arg && isspace((unsigned char)*arg)) arg++;
    if (out_arg) *out_arg = (*arg) ? arg : NULL;

    const CmdDef* match = NULL;
    int match_count = 0;

    for (size_t i = 0; i < sizeof(g_commands) / sizeof(g_commands[0]); i++) {
        size_t cmd_len = strlen(g_commands[i].name);

        /* Accept: input is long enough AND is a prefix */
        if (word_len >= (size_t)g_commands[i].min_len &&
            word_len <= cmd_len &&
            strncmp(line, g_commands[i].name, word_len) == 0) {
            match = &g_commands[i];
            match_count++;
        }
    }

    if (match_count == 1) return match;

    /* Ambiguous or no match */
    if (match_count > 1) {
        printf("Ambiguous: ");
        for (size_t i = 0; i < sizeof(g_commands) / sizeof(g_commands[0]); i++) {
            if (word_len >= (size_t)g_commands[i].min_len &&
                word_len <= strlen(g_commands[i].name) &&
                strncmp(line, g_commands[i].name, word_len) == 0) {
                printf("%s ", g_commands[i].name);
            }
        }
        printf("\n");
    }
    return NULL;
}

/* ---- Trim whitespace ---- */
static char* trim(char* s) {
    while (*s && isspace((unsigned char)*s)) s++;
    char* end = s + strlen(s) - 1;
    while (end > s && isspace((unsigned char)*end)) *end-- = '\0';
    return s;
}

/* ====================== Tab 补全 / 行编辑 ======================
 * 用 _getch() 逐字符读入, 拦截 Tab 触发命令/参数联想补全。
 * 上/下方向键翻历史, 左右移动光标, Home/End 跳行首行尾。
 * 非交互终端(管道/重定向)时自动回退到原 fgets 逐行模式。 */

#define SHELL_MAX_LINE    256
#define SHELL_MAX_CAND    64
#define SHELL_MAX_CAND_LEN 96
#define SHELL_HIST_MAX    32

static char  g_line[SHELL_MAX_LINE];
static int   g_len      = 0;   /* 当前行长度 */
static int   g_pos      = 0;   /* 光标偏移 */
static int   g_drawn_len = 0;  /* 屏幕上已绘制长度(用于整行覆盖) */

static char  g_history[SHELL_HIST_MAX][SHELL_MAX_LINE];
static int   g_hist_count = 0;
static int   g_hist_pos   = -1;

/* 大小写不敏感前缀比较 */
static int case_prefix(const char* s, const char* prefix, size_t plen) {
    for (size_t i = 0; i < plen; i++)
        if (tolower((unsigned char)s[i]) != tolower((unsigned char)prefix[i]))
            return 0;
    return 1;
}

/* 整行重绘: 覆盖旧行, 重新打印提示符+文本, 再把光标移回 g_pos */
static void line_redraw(void) {
    int clear = 10 + (g_len > g_drawn_len ? g_len : g_drawn_len);
    printf("\r%*s\r", clear, "");
    printf("capture> %s", g_line);
    g_drawn_len = g_len;
    for (int i = g_len; i > g_pos; i--) putchar('\b');
    fflush(stdout);
}

static void line_insert_char(int c) {
    if (g_len >= SHELL_MAX_LINE - 1) { putchar('\a'); return; }
    memmove(g_line + g_pos + 1, g_line + g_pos, (size_t)(g_len - g_pos) + 1);
    g_line[g_pos] = (char)c;
    g_pos++; g_len++;
    line_redraw();
}

static void line_backspace(void) {
    if (g_pos <= 0) { putchar('\a'); return; }
    memmove(g_line + g_pos - 1, g_line + g_pos, (size_t)(g_len - g_pos) + 1);
    g_pos--; g_len--;
    line_redraw();
}

/* Delete 键: 删除光标处字符 */
static void line_delete(void) {
    if (g_pos >= g_len) { putchar('\a'); return; }
    memmove(g_line + g_pos, g_line + g_pos + 1, (size_t)(g_len - g_pos));
    g_len--;
    line_redraw();
}

/* ---- 历史记录 ---- */
static void hist_add(const char* line) {
    if (!line || line[0] == '\0') return;
    if (g_hist_count > 0 && strcmp(g_history[g_hist_count - 1], line) == 0) return;
    if (g_hist_count < SHELL_HIST_MAX) {
        strncpy(g_history[g_hist_count], line, SHELL_MAX_LINE - 1);
        g_history[g_hist_count][SHELL_MAX_LINE - 1] = '\0';
        g_hist_count++;
    } else {
        for (int i = 0; i < SHELL_HIST_MAX - 1; i++)
            memcpy(g_history[i], g_history[i + 1], SHELL_MAX_LINE);
        strncpy(g_history[SHELL_HIST_MAX - 1], line, SHELL_MAX_LINE - 1);
        g_history[SHELL_HIST_MAX - 1][SHELL_MAX_LINE - 1] = '\0';
    }
}

static void hist_load(int idx) {
    strcpy(g_line, g_history[idx]);
    g_len = (int)strlen(g_line);
    g_pos = g_len;
}

static void hist_up(void) {
    if (g_hist_count == 0) return;
    if (g_hist_pos == -1) g_hist_pos = g_hist_count - 1;
    else if (g_hist_pos > 0) g_hist_pos--;
    else return;
    hist_load(g_hist_pos);
    line_redraw();
}

static void hist_down(void) {
    if (g_hist_pos == -1) return;
    if (g_hist_pos < g_hist_count - 1) { g_hist_pos++; hist_load(g_hist_pos); }
    else { g_hist_pos = -1; g_line[0] = '\0'; g_len = 0; g_pos = 0; }
    line_redraw();
}

/* ---- 补全候选收集 ----
 * 定位光标所在词(token_index: 0=命令, 1,2..=参数), 按当前输入前缀筛选候选。 */
static size_t current_token(int cursor, int* token_index, size_t* wlen) {
    if (cursor < 0) cursor = 0;
    if (cursor > g_len) cursor = g_len;
    int start = cursor;
    while (start > 0 && !isspace((unsigned char)g_line[start - 1])) start--;
    int end = cursor;
    while (end < g_len && !isspace((unsigned char)g_line[end])) end++;
    int idx = 0, i = 0;
    while (i < start) {
        while (i < start && isspace((unsigned char)g_line[i])) i++;
        if (i >= start) break;
        idx++;
        while (i < start && !isspace((unsigned char)g_line[i])) i++;
    }
    *token_index = idx;
    *wlen = (size_t)(end - start);
    return (size_t)start;
}

static int completion_candidates(ShmReader* r,
                                 char cands[SHELL_MAX_CAND][SHELL_MAX_CAND_LEN]) {
    int tidx = 0; size_t wl = 0;
    size_t woff = current_token(g_pos, &tidx, &wl);
    const char* ws = g_line + woff;
    int n = 0;

    /* 命令名联想 */
    if (tidx == 0) {
        for (size_t i = 0; i < sizeof(g_commands) / sizeof(g_commands[0]); i++) {
            if (case_prefix(g_commands[i].name, ws, wl)) {
                strncpy(cands[n], g_commands[i].name, SHELL_MAX_CAND_LEN - 1);
                cands[n][SHELL_MAX_CAND_LEN - 1] = '\0';
                n++;
                if (n >= SHELL_MAX_CAND) return n;
            }
        }
        return n;
    }

    /* 参数联想: 先解析出命令 */
    const CmdDef* def = cmd_prefix_match(g_line, NULL);
    if (!def || !def->has_args) return n;
    int arg_index = tidx - 1;

    if (strcmp(def->name, "memory") == 0) {
        if (case_prefix("detail", ws, wl)) { strcpy(cands[n], "detail"); n++; }
    } else if (strcmp(def->name, "top") == 0) {
        if (case_prefix("bytes", ws, wl)) { strcpy(cands[n], "bytes"); n++; }
    } else if (strcmp(def->name, "session") == 0 && arg_index == 0) {
        if (r && shm_valid(r) && shm_lock(r)) {
            const SharedMemoryHeader* hdr = (const SharedMemoryHeader*)r->pBuf;
            uint32_t count = hdr->active_session_count;
            shm_unlock(r);
            for (uint32_t i = 1; i <= count && n < SHELL_MAX_CAND; i++) {
                char num[16];
                snprintf(num, sizeof(num), "%u", i);
                if (case_prefix(num, ws, wl)) {
                    strncpy(cands[n], num, SHELL_MAX_CAND_LEN - 1);
                    cands[n][SHELL_MAX_CAND_LEN - 1] = '\0';
                    n++;
                }
            }
        }
    } else if (strcmp(def->name, "sessions") == 0 && arg_index == 0) {
        static const char* fixed[] = { "tcp", "udp" };
        for (size_t i = 0; i < 2 && n < SHELL_MAX_CAND; i++)
            if (case_prefix(fixed[i], ws, wl)) { strcpy(cands[n], fixed[i]); n++; }
        /* 活跃会话里的协议名(去重) */
        if (r && shm_valid(r) && shm_lock(r)) {
            const SharedMemoryHeader* hdr = (const SharedMemoryHeader*)r->pBuf;
            const uint8_t* base = (const uint8_t*)r->pBuf;
            const SharedSessionEntry* ses =
                (const SharedSessionEntry*)(base + hdr->sessions_offset);
            uint32_t count = hdr->active_session_count;
            char seen[32][32];
            int seen_n = 0;
            for (uint32_t i = 0; i < count && i < SHM_MAX_SESSIONS; i++) {
                char low[32] = { 0 };
                size_t plen = strlen(ses[i].protocol_name);
                if (plen > 31) plen = 31;
                for (size_t j = 0; j < plen; j++)
                    low[j] = (char)tolower((unsigned char)ses[i].protocol_name[j]);
                int dup = 0;
                for (int k = 0; k < seen_n; k++)
                    if (strcmp(seen[k], low) == 0) { dup = 1; break; }
                if (dup || low[0] == '\0') continue;
                if (seen_n < 32) { strcpy(seen[seen_n], low); seen_n++; }
                if (case_prefix(low, ws, wl) && n < SHELL_MAX_CAND) {
                    strncpy(cands[n], low, SHELL_MAX_CAND_LEN - 1);
                    cands[n][SHELL_MAX_CAND_LEN - 1] = '\0';
                    n++;
                }
            }
            shm_unlock(r);
        }
    }
    return n;
}

/* Tab 触发: 1 个候选→直接补全; 多个→先补最长公共前缀, 已是公共前缀则列出全部 */
static void do_completion(ShmReader* r) {
    char cands[SHELL_MAX_CAND][SHELL_MAX_CAND_LEN];
    int n = completion_candidates(r, cands);
    if (n == 0) { putchar('\a'); fflush(stdout); return; }

    int tidx = 0; size_t wl = 0;
    size_t woff = current_token(g_pos, &tidx, &wl);

    if (n == 1) {
        const char* cand = cands[0];
        size_t clen = strlen(cand);
        /* 防止替换后行超长: 截断候选到剩余空间 */
        if ((size_t)g_len - wl + clen >= SHELL_MAX_LINE) {
            size_t room = (SHELL_MAX_LINE - 1) - ((size_t)g_len - wl);
            if (room <= wl) { putchar('\a'); fflush(stdout); return; }
            clen = room;
        }
        memmove(g_line + woff + clen, g_line + woff + wl, (size_t)(g_len - woff - wl) + 1);
        memcpy(g_line + woff, cand, clen);
        g_len = (int)((size_t)g_len - wl + clen);
        g_pos = (int)(woff + clen);
        if (tidx == 0) {  /* 命令名补全后补一个空格, 方便直接输参数 */
            if (g_pos < SHELL_MAX_LINE - 1) {
                memmove(g_line + g_pos + 1, g_line + g_pos, (size_t)(g_len - g_pos) + 1);
                g_line[g_pos] = ' ';
                g_pos++; g_len++;
            }
        }
        line_redraw();
        return;
    }

    /* 多个候选: 补到最长公共前缀 */
    size_t lcp = strlen(cands[0]);
    for (int i = 1; i < n; i++) {
        size_t j = 0;
        while (j < lcp && j < strlen(cands[i]) &&
               tolower((unsigned char)cands[0][j]) == tolower((unsigned char)cands[i][j]))
            j++;
        lcp = j;
    }
    if (lcp > wl) {
        if ((size_t)g_len - wl + lcp >= SHELL_MAX_LINE) {
            size_t room = (SHELL_MAX_LINE - 1) - ((size_t)g_len - wl);
            lcp = (room > wl) ? room : wl;
        }
        memmove(g_line + woff + lcp, g_line + woff + wl, (size_t)(g_len - woff - wl) + 1);
        memcpy(g_line + woff, cands[0], lcp);
        g_len = (int)((size_t)g_len - wl + lcp);
        g_pos = (int)(woff + lcp);
        line_redraw();
        return;
    }

    /* 已是公共前缀, 再按一次列出全部候选 */
    printf("\n");
    for (int i = 0; i < n; i++) printf("  %s\n", cands[i]);
    line_redraw();
}

/* 交互式读一行: 支持 Tab 补全 / 历史 / 光标移动; 管道输入回退 fgets */
static const char* shell_readline(ShmReader* r) {
    g_len = 0; g_pos = 0; g_drawn_len = 0; g_line[0] = '\0';

    if (!_isatty(_fileno(stdin))) {
        static char fb[SHELL_MAX_LINE];
        printf("capture> "); fflush(stdout);
        if (!fgets(fb, sizeof(fb), stdin)) return NULL;
        return fb;
    }

    line_redraw();
    for (;;) {
        int c = _getch();
        if (c == EOF || c == -1) return NULL;

        if (c == 0 || c == 0xE0) {   /* 扩展键: 方向键等 */
            int k = _getch();
            switch (k) {
                case 0x48: hist_up(); break;                            /* ↑ */
                case 0x50: hist_down(); break;                          /* ↓ */
                case 0x4B: if (g_pos > 0) { g_pos--; line_redraw(); } break;  /* ← */
                case 0x4D: if (g_pos < g_len) { g_pos++; line_redraw(); } break;  /* → */
                case 0x47: g_pos = 0; line_redraw(); break;             /* Home */
                case 0x4F: g_pos = g_len; line_redraw(); break;         /* End */
                case 0x53: line_delete(); break;                        /* Delete */
            }
            continue;
        }

        if (c == '\r' || c == '\n') {   /* Enter */
            g_line[g_len] = '\0';
            printf("\n");
            hist_add(g_line);
            return g_line;
        }
        if (c == '\t') { do_completion(r); continue; }                  /* Tab */
        if (c == 8 || c == 0x7F) { line_backspace(); continue; }        /* Backspace/DEL */
        if (c == 27 || c == 3) { g_line[0] = '\0'; g_len = 0; g_pos = 0; line_redraw(); continue; } /* Esc/Ctrl+C: 清行 */
        if (c >= 0x20 && c < 0x7F) { line_insert_char(c); continue; }   /* 可打印字符 */
    }
}

/* ---- main ---- */
int main(int argc, char* argv[]) {
    (void)argc; (void)argv;

    printf("=== Capture Monitor Shell ===\n");
    printf("Type 'help' for commands.\n\n");

    ShmReader* reader = shm_reader_open();
    if (!reader) {
        printf("[!] Cannot open shared memory. Is packet_capture running?\n");
        printf("    Waiting for capture process...\n");
    }

    for (;;) {
        const char* line = shell_readline(reader);
        if (!line) break;

        char* raw = trim((char*)line);
        if (raw[0] == '\0') continue;

        /* Retry connection */
        if (!reader) {
            reader = shm_reader_open();
            if (!reader && strcmp(raw, "quit") != 0 && strcmp(raw, "exit") != 0
                && strcmp(raw, "help") != 0 && strcmp(raw, "clear") != 0) {
                printf("[!] Shared memory not available. Is packet_capture running?\n");
                continue;
            }
        }

        /* Prefix matching dispatch */
        const char* arg = NULL;
        const CmdDef* def = cmd_prefix_match(raw, &arg);

        if (!def || !def->name) {
            printf("Unknown command: '%s'. Type 'help' for usage.\n", raw);
            continue;
        }

        const char* name = def->name;
        int valid = shm_valid(reader);
        if (!valid && strcmp(name, "help") != 0 && strcmp(name, "clear") != 0
            && strcmp(name, "quit") != 0 && strcmp(name, "exit") != 0) {
            printf("[!] Shared memory invalid. Capture may have stopped.\n");
            shm_reader_close(reader); reader = NULL;
            continue;
        }

        /* 按需拉取一次新鲜快照 (抓包进程按请求写, 非定时轮询);
           help/clear/quit/exit 不读数据, 跳过。 */
        if (strcmp(name, "stats") == 0 || strcmp(name, "protocols") == 0 ||
            strcmp(name, "bandwidth") == 0 || strcmp(name, "sessions") == 0 ||
            strcmp(name, "session") == 0 || strcmp(name, "top") == 0 ||
            strcmp(name, "memory") == 0) {
            shm_request_snapshot(reader);
        }

        /* Dispatch */
        if (strcmp(name, "quit") == 0 || strcmp(name, "exit") == 0) {
            break;
        } else if (strcmp(name, "help") == 0) {
            cmd_help();
        } else if (strcmp(name, "clear") == 0) {
            system("cls");
        } else if (strcmp(name, "stats") == 0) {
            cmd_stats(reader);
        } else if (strcmp(name, "protocols") == 0) {
            cmd_protocols(reader);
        } else if (strcmp(name, "bandwidth") == 0) {
            cmd_bandwidth(reader);
        } else if (strcmp(name, "sessions") == 0) {
            cmd_sessions(reader, arg);
        } else if (strcmp(name, "session") == 0) {
            cmd_session_detail(reader, arg ? atoi(arg) : 0);
        } else if (strcmp(name, "top") == 0) {
            int top_n = 10;
            int by_bytes = 0;
            const char* a = arg;
            if (a && isdigit((unsigned char)*a)) {
                top_n = atoi(a);
                while (*a && isdigit((unsigned char)*a)) a++;
                while (*a && isspace((unsigned char)*a)) a++;
            }
            if (a && (strncmp(a, "bytes", 5) == 0 || strncmp(a, "b", 1) == 0))
                by_bytes = 1;
            cmd_top(reader, top_n, by_bytes);
        } else if (strcmp(name, "memory") == 0) {
            int detail = (arg && strncmp(arg, "detail", 6) == 0) ? 1 : 0;
            cmd_memory(reader, detail);
        } else if (strcmp(name, "watch") == 0) {
            cmd_watch(reader, arg ? atoi(arg) : 0);
        } else {
            printf("Unknown command: '%s'. Type 'help' for usage.\n", raw);
        }
    }

    shm_reader_close(reader);
    printf("Bye.\n");
    return 0;
}

#else
/* Non-Windows stub */
#include <stdio.h>
int main(void) {
    fprintf(stderr, "capture_shell is only supported on Windows.\n");
    return 1;
}
#endif
