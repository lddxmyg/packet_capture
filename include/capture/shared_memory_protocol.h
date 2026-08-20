#ifndef SHARED_MEMORY_PROTOCOL_H
#define SHARED_MEMORY_PROTOCOL_H

/**
 * Cross-process shared memory protocol definition
 *
 * packet_capture.exe (writer) and capture_shell.exe (reader) share this header.
 * All data is value-copied, no pointers — cross-process safe.
 *
 * Layout:
 *   [SharedMemoryHeader]              Fixed header
 *   [SharedSessionEntry x 1024]       Session array
 *   [SharedMemoryStatsBlock]          Memory stats
 *   [SharedProtocolStatsBlock]        Protocol hierarchy stats (v3)
 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Constants ---- */
#define SHM_MAGIC           0x50434150  /* "PCAP" */
#define SHM_VERSION         3           /* bumped for protocol stats */
#define SHM_NAME            "Local\\PacketCaptureShm"
#define SHM_MUTEX_NAME      "Local\\PacketCaptureShm_Mutex"
/* shell 按需拉取快照用: shell SetEvent 通知抓包进程写一次快照, 抓包进程在
   主循环(同一线程)里消费并 shm_writer_update, 避免后台线程并发访问会话表。 */
#define SHM_SNAPSHOT_REQ_EVENT "Local\\PacketCaptureShm_SnapReq"
#define SHM_MAX_SESSIONS    1024
#define SHM_MAX_CATEGORIES  80  /* >= MEM_CATEGORY_COUNT */
#define SHM_MAX_MODULES     8   /* >= MEM_MODULE_COUNT */
#define SHM_MAX_PROTOCOLS   32  /* max protocol types for hierarchy */

/* ---- Session states (mirrors SessionState) ---- */
#define SHM_SESSION_ACTIVE  0
#define SHM_SESSION_CLOSING 1
#define SHM_SESSION_CLOSED  2

/* ---- Flat session entry ---- */
typedef struct {
    /* 5-tuple */
    uint32_t src_ip;
    uint32_t dst_ip;
    uint16_t src_port;
    uint16_t dst_port;
    uint8_t  protocol;       /* 6=TCP, 17=UDP */
    uint8_t  state;          /* SHM_SESSION_xxx */

    /* Initiator */
    uint32_t initiator_ip;
    uint16_t initiator_port;
    uint16_t _pad0;

    /* Protocol name */
    char     protocol_name[32];

    /* Traffic counters */
    uint64_t packet_count;
    uint64_t byte_count;
    uint64_t req_packets;
    uint64_t rsp_packets;

    /* Timestamps */
    int64_t  created_time;
    int64_t  last_active_time;
} SharedSessionEntry;

/* ---- Per-category memory stats ---- */
typedef struct {
    uint64_t total_allocated;
    uint64_t total_freed;
    uint64_t current_allocated;
    uint64_t peak_allocated;
    uint64_t allocation_count;
    uint64_t free_count;
} SharedMemoryStatsEntry;

/* ---- Per-module memory stats (same layout) ---- */
typedef SharedMemoryStatsEntry SharedModuleStatsEntry;

/* ---- Memory stats block ---- */
typedef struct {
    uint32_t category_count;
    uint32_t _pad0;
    SharedMemoryStatsEntry overall;
    SharedMemoryStatsEntry by_category[SHM_MAX_CATEGORIES];
    /* Module-level stats */
    uint32_t module_count;
    uint32_t _pad1;
    SharedModuleStatsEntry by_module[SHM_MAX_MODULES];
} SharedMemoryStatsBlock;

/* ---- Protocol hierarchy entry ---- */
typedef struct {
    char     protocol_name[32];     /* e.g. "http", "dns", "tls" */
    uint64_t packet_count;          /* total packets for this protocol */
    uint64_t byte_count;            /* total bytes */
    uint64_t req_packets;           /* request-direction packets */
    uint64_t rsp_packets;           /* response-direction packets */
    uint32_t session_count;         /* active sessions */
    uint32_t _pad0;
} SharedProtocolEntry;

/* ---- Protocol hierarchy stats block ---- */
typedef struct {
    uint32_t protocol_count;        /* number of entries used */
    uint32_t _pad0;
    SharedProtocolEntry entries[SHM_MAX_PROTOCOLS];
} SharedProtocolStatsBlock;

/* ---- Shared memory header ---- */
typedef struct {
    /* Identity */
    uint32_t magic;              /* SHM_MAGIC */
    uint32_t version;            /* SHM_VERSION */
    uint32_t writer_pid;         /* writer process ID */
    uint32_t _pad0;

    /* Snapshot */
    uint64_t snapshot_seq;
    int64_t  snapshot_timestamp; /* time_t */

    /* Session summary */
    uint32_t active_session_count;
    uint32_t _pad1;
    uint64_t dispatched_count;
    uint64_t unknown_count;

    /* Capture stats (mirrors CaptureStats) */
    uint64_t packets_received;
    uint64_t packets_dropped;
    uint64_t bytes_received;
    uint64_t tcp_packets;
    uint64_t udp_packets;
    uint64_t other_packets;

    /* Data area offsets (relative to shared memory start) */
    uint32_t sessions_offset;
    uint32_t memory_stats_offset;
    uint32_t protocol_stats_offset;   /* new in v3 */
    uint32_t total_size;
} SharedMemoryHeader;

/* Compute total shared memory size */
#define SHM_TOTAL_SIZE \
    (sizeof(SharedMemoryHeader) + \
     sizeof(SharedSessionEntry) * SHM_MAX_SESSIONS + \
     sizeof(SharedMemoryStatsBlock) + \
     sizeof(SharedProtocolStatsBlock))

#ifdef __cplusplus
}
#endif

#endif /* SHARED_MEMORY_PROTOCOL_H */
