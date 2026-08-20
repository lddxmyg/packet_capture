/**
 * shm_writer.c — 共享内存写端
 *
 * 链入 packet_capture.exe，在定时器线程中每秒快照一次数据到共享内存。
 * 使用 Windows CreateFileMapping / MapViewOfFile / Named Mutex。
 */

#ifdef _WIN32

#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "shared_memory_protocol.h"
#include "shm_writer.h"
#include "session_manager.h"
#include "protocol_session.h"
#include "memory_stats.h"

/* ---- 内部结构 ---- */
struct ShmWriter {
    HANDLE   hMapFile;
    HANDLE   hMutex;
    void*    pBuf;
    uint64_t seq;
};

/* ---- 会话遍历上下文 ---- */
typedef struct {
    SharedSessionEntry* entries;
    uint32_t count;
    uint32_t max;
} ShmSessionCtx;

/* ---- 协议统计遍历上下文 ---- */
typedef struct {
    SharedProtocolEntry* entries;
    uint32_t count;
    uint32_t max;
} ShmProtoCtx;

/* 聚合会话为协议统计 */
static void copy_protocol_stats(const ProtocolSession* session, void* user_data) {
    ShmProtoCtx* ctx = (ShmProtoCtx*)user_data;
    if (ctx->count >= ctx->max) return;

    const char* pname = "???";
    if (session->streams && session->streams->protocol_name[0]) {
        pname = session->streams->protocol_name;
    }

    /* 查找或创建协议条目 */
    uint32_t i;
    for (i = 0; i < ctx->count; i++) {
        if (strcmp(ctx->entries[i].protocol_name, pname) == 0) {
            break;
        }
    }

    if (i == ctx->count) {
        /* 新协议 */
        if (ctx->count >= ctx->max) return;
        memset(&ctx->entries[i], 0, sizeof(ctx->entries[i]));
        strncpy(ctx->entries[i].protocol_name, pname,
                sizeof(ctx->entries[i].protocol_name) - 1);
        ctx->count++;
    }

    /* 累加 */
    ctx->entries[i].packet_count  += session->packet_count;
    ctx->entries[i].byte_count    += session->byte_count;
    ctx->entries[i].req_packets   += session->req_packets;
    ctx->entries[i].rsp_packets   += session->rsp_packets;
    ctx->entries[i].session_count += 1;
}

static void copy_session(const ProtocolSession* session, void* user_data) {
    ShmSessionCtx* ctx = (ShmSessionCtx*)user_data;
    if (ctx->count >= ctx->max) return;

    SharedSessionEntry* e = &ctx->entries[ctx->count];
    memset(e, 0, sizeof(*e));

    /* 5元组 */
    e->src_ip    = session->key.src_ip;
    e->dst_ip    = session->key.dst_ip;
    e->src_port  = session->key.src_port;
    e->dst_port  = session->key.dst_port;
    e->protocol  = session->key.protocol;
    e->state     = (uint8_t)session->state;

    /* 发起方 */
    e->initiator_ip   = session->initiator_ip;
    e->initiator_port = session->initiator_port;

    /* 协议名 */
    if (session->streams && session->streams->protocol_name[0]) {
        strncpy(e->protocol_name, session->streams->protocol_name,
                sizeof(e->protocol_name) - 1);
    } else {
        strncpy(e->protocol_name, "???", sizeof(e->protocol_name) - 1);
    }

    /* 流量统计 */
    e->packet_count = session->packet_count;
    e->byte_count   = session->byte_count;
    e->req_packets  = session->req_packets;
    e->rsp_packets  = session->rsp_packets;

    /* 时间 */
    e->created_time     = (int64_t)session->created_time;
    e->last_active_time = (int64_t)session->last_active_time;

    ctx->count++;
}

/* ---- 公开 API ---- */

ShmWriter* shm_writer_create(void) {
    ShmWriter* w = (ShmWriter*)calloc(1, sizeof(ShmWriter));
    if (!w) return NULL;

    DWORD size = (DWORD)SHM_TOTAL_SIZE;

    w->hMapFile = CreateFileMappingA(
        INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
        0, size, SHM_NAME);
    if (!w->hMapFile) {
        fprintf(stderr, "[SHM] CreateFileMapping failed: %lu\n", GetLastError());
        free(w);
        return NULL;
    }

    w->pBuf = MapViewOfFile(w->hMapFile, FILE_MAP_ALL_ACCESS, 0, 0, size);
    if (!w->pBuf) {
        fprintf(stderr, "[SHM] MapViewOfFile failed: %lu\n", GetLastError());
        CloseHandle(w->hMapFile);
        free(w);
        return NULL;
    }

    w->hMutex = CreateMutexA(NULL, FALSE, SHM_MUTEX_NAME);
    if (!w->hMutex) {
        fprintf(stderr, "[SHM] CreateMutex failed: %lu\n", GetLastError());
        UnmapViewOfFile(w->pBuf);
        CloseHandle(w->hMapFile);
        free(w);
        return NULL;
    }

    /* 初始化头部 */
    memset(w->pBuf, 0, size);
    SharedMemoryHeader* hdr = (SharedMemoryHeader*)w->pBuf;
    hdr->magic   = SHM_MAGIC;
    hdr->version = SHM_VERSION;
    hdr->writer_pid = GetCurrentProcessId();
    hdr->sessions_offset       = (uint32_t)sizeof(SharedMemoryHeader);
    hdr->memory_stats_offset   = (uint32_t)(sizeof(SharedMemoryHeader) +
                                  sizeof(SharedSessionEntry) * SHM_MAX_SESSIONS);
    hdr->protocol_stats_offset = (uint32_t)(hdr->memory_stats_offset +
                                  sizeof(SharedMemoryStatsBlock));
    hdr->total_size = (uint32_t)SHM_TOTAL_SIZE;

    w->seq = 0;
    printf("[SHM] Writer created (size=%u bytes)\n", (unsigned)SHM_TOTAL_SIZE);
    return w;
}

void shm_writer_destroy(ShmWriter* w) {
    if (!w) return;

    /* 清除 magic 表示写端已退出 */
    if (w->pBuf) {
        SharedMemoryHeader* hdr = (SharedMemoryHeader*)w->pBuf;
        hdr->magic = 0;
        UnmapViewOfFile(w->pBuf);
    }
    if (w->hMutex)   CloseHandle(w->hMutex);
    if (w->hMapFile) CloseHandle(w->hMapFile);
    free(w);
    printf("[SHM] Writer destroyed\n");
}

void shm_writer_update(ShmWriter* w,
                        const ProtocolDispatcher* disp,
                        const PacketCapture* cap) {
    if (!w || !w->pBuf || !disp) return;

    DWORD wait = WaitForSingleObject(w->hMutex, 100);
    if (wait != WAIT_OBJECT_0) return;  /* 超时则跳过本次更新 */

    SharedMemoryHeader* hdr = (SharedMemoryHeader*)w->pBuf;
    uint8_t* base = (uint8_t*)w->pBuf;

    /* 会话快照 */
    SharedSessionEntry* sessions =
        (SharedSessionEntry*)(base + hdr->sessions_offset);

    SessionManager* mgr = protocol_dispatcher_get_session_manager(
        (ProtocolDispatcher*)disp);

    ShmSessionCtx ctx;
    ctx.entries = sessions;
    ctx.count   = 0;
    ctx.max     = SHM_MAX_SESSIONS;

    if (mgr) {
        session_manager_foreach(mgr, copy_session, &ctx);
    }
    hdr->active_session_count = ctx.count;

    /* 分发统计 */
    hdr->dispatched_count = disp->dispatched_count;
    hdr->unknown_count    = disp->unknown_count;

    /* 抓包统计 */
    if (cap) {
        CaptureStats stats;
        packet_capture_get_stats(cap, &stats);
        hdr->packets_received = stats.packets_received;
        hdr->packets_dropped  = stats.packets_dropped;
        hdr->bytes_received   = stats.bytes_received;
        hdr->tcp_packets      = stats.tcp_packets;
        hdr->udp_packets      = stats.udp_packets;
        hdr->other_packets    = stats.other_packets;
    }

    /* 内存统计 */
    SharedMemoryStatsBlock* mem_block =
        (SharedMemoryStatsBlock*)(base + hdr->memory_stats_offset);

    MemoryStats mstats;
    memory_stats_get_stats(&mstats);

    mem_block->category_count = MEM_CATEGORY_COUNT;

    /* overall */
    mem_block->overall.total_allocated   = mstats.overall.total_allocated;
    mem_block->overall.total_freed       = mstats.overall.total_freed;
    mem_block->overall.current_allocated = mstats.overall.current_allocated;
    mem_block->overall.peak_allocated    = mstats.overall.peak_allocated;
    mem_block->overall.allocation_count  = mstats.overall.allocation_count;
    mem_block->overall.free_count        = mstats.overall.free_count;

    /* by_category */
    uint32_t cat_count = MEM_CATEGORY_COUNT;
    if (cat_count > SHM_MAX_CATEGORIES) cat_count = SHM_MAX_CATEGORIES;
    for (uint32_t i = 0; i < cat_count; i++) {
        mem_block->by_category[i].total_allocated   = mstats.by_category[i].total_allocated;
        mem_block->by_category[i].total_freed       = mstats.by_category[i].total_freed;
        mem_block->by_category[i].current_allocated = mstats.by_category[i].current_allocated;
        mem_block->by_category[i].peak_allocated    = mstats.by_category[i].peak_allocated;
        mem_block->by_category[i].allocation_count  = mstats.by_category[i].allocation_count;
        mem_block->by_category[i].free_count        = mstats.by_category[i].free_count;
    }

    /* by_module (v2 新增) */
    MemoryModuleStats mod_stats;
    memory_stats_get_module_stats(&mod_stats);
    mem_block->module_count = MEM_MODULE_COUNT;
    uint32_t mod_count = MEM_MODULE_COUNT;
    if (mod_count > SHM_MAX_MODULES) mod_count = SHM_MAX_MODULES;
    for (uint32_t i = 0; i < mod_count; i++) {
        mem_block->by_module[i].total_allocated   = mod_stats.by_module[i].total_allocated;
        mem_block->by_module[i].total_freed       = mod_stats.by_module[i].total_freed;
        mem_block->by_module[i].current_allocated = mod_stats.by_module[i].current_allocated;
        mem_block->by_module[i].peak_allocated    = mod_stats.by_module[i].peak_allocated;
        mem_block->by_module[i].allocation_count  = mod_stats.by_module[i].allocation_count;
        mem_block->by_module[i].free_count        = mod_stats.by_module[i].free_count;
    }

    /* 协议层级统计 (v3新增) */
    SharedProtocolStatsBlock* proto_block =
        (SharedProtocolStatsBlock*)(base + hdr->protocol_stats_offset);
    memset(proto_block, 0, sizeof(*proto_block));

    /* 聚合会话按协议统计 */
    ShmProtoCtx proto_ctx;
    proto_ctx.entries = proto_block->entries;
    proto_ctx.count   = 0;
    proto_ctx.max     = SHM_MAX_PROTOCOLS;

    if (mgr) {
        session_manager_foreach(mgr, copy_protocol_stats, &proto_ctx);
    }
    proto_block->protocol_count = proto_ctx.count;

    /* 快照序号和时间戳 */
    w->seq++;
    hdr->snapshot_seq       = w->seq;
    hdr->snapshot_timestamp = (int64_t)time(NULL);

    ReleaseMutex(w->hMutex);
}

#endif /* _WIN32 */
