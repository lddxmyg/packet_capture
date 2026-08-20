#include "memory_stats.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>

#ifdef _WIN32
    #include <windows.h>
#else
    #include <pthread.h>
#endif

// 内部全局状态
typedef struct {
    MemoryStats stats;                    // 统计信息
    MemoryAllocation* allocations;        // 分配记录链表
    bool tracking_enabled;                // 是否启用跟踪
    bool leak_detection_enabled;          // 是否启用泄漏检测
    bool initialized;                     // 是否已初始化

    // 线程安全的锁
    #ifdef _WIN32
        CRITICAL_SECTION lock;
    #else
        pthread_mutex_t lock;
    #endif

    // 分类上下文栈（用于自动分类）
    MemoryCategory category_stack[32];
    int category_stack_top;
} MemoryStatsState;

static MemoryStatsState g_state = {0};

// 内部辅助函数
static void lock_state(void) {
    #ifdef _WIN32
        EnterCriticalSection(&g_state.lock);
    #else
        pthread_mutex_lock(&g_state.lock);
    #endif
}

static void unlock_state(void) {
    #ifdef _WIN32
        LeaveCriticalSection(&g_state.lock);
    #else
        pthread_mutex_unlock(&g_state.lock);
    #endif
}

static uint64_t get_timestamp(void) {
    #ifdef _WIN32
        return GetTickCount64();
    #else
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    #endif
}

// 初始化内存统计系统
bool memory_stats_init(void) {
    if (g_state.initialized) {
        return true;
    }

    memset(&g_state, 0, sizeof(g_state));
    g_state.tracking_enabled = true;
    g_state.leak_detection_enabled = true;
    g_state.category_stack_top = -1;

    // 初始化锁
    #ifdef _WIN32
        InitializeCriticalSection(&g_state.lock);
    #else
        pthread_mutex_init(&g_state.lock, NULL);
    #endif

    g_state.initialized = true;
    return true;
}

// 销毁内存统计系统
void memory_stats_shutdown(void) {
    if (!g_state.initialized) {
        return;
    }

    lock_state();

    // 报告泄漏（如果启用）
    if (g_state.leak_detection_enabled && g_state.allocations != NULL) {
        printf("[Memory Stats] Warning: Memory leaks detected during shutdown\n");
        memory_stats_report_leaks();
    }

    // 释放所有分配记录
    MemoryAllocation* current = g_state.allocations;
    while (current != NULL) {
        MemoryAllocation* next = current->next;
        free(current);
        current = next;
    }

    g_state.allocations = NULL;

    unlock_state();

    // 销毁锁
    #ifdef _WIN32
        DeleteCriticalSection(&g_state.lock);
    #else
        pthread_mutex_destroy(&g_state.lock);
    #endif

    g_state.initialized = false;
}

// 启用/禁用内存跟踪
void memory_stats_enable_tracking(bool enable) {
    lock_state();
    g_state.tracking_enabled = enable;
    unlock_state();
}

// 启用/禁用内存泄漏检测
void memory_stats_enable_leak_detection(bool enable) {
    lock_state();
    g_state.leak_detection_enabled = enable;
    unlock_state();
}

// 记录内存分配
void* memory_stats_record_alloc(size_t size, MemoryCategory category, const char* filename, int line) {
    if (!g_state.initialized || !g_state.tracking_enabled) {
        return malloc(size);
    }

    void* ptr = malloc(size);
    if (ptr == NULL) {
        return NULL;
    }

    lock_state();

    // 创建分配记录
    MemoryAllocation* alloc = (MemoryAllocation*)malloc(sizeof(MemoryAllocation));
    if (alloc != NULL) {
        alloc->ptr = ptr;
        alloc->size = size;
        alloc->category = category;
        alloc->filename = filename;
        alloc->line = line;
        alloc->timestamp = get_timestamp();
        alloc->next = g_state.allocations;
        g_state.allocations = alloc;
    }

    // 更新统计信息
    MemoryStatistics* overall = &g_state.stats.overall;
    MemoryStatistics* category_stats = &g_state.stats.by_category[category];

    overall->total_allocated += size;
    overall->current_allocated += size;
    overall->allocation_count++;

    category_stats->total_allocated += size;
    category_stats->current_allocated += size;
    category_stats->allocation_count++;

    if (overall->current_allocated > overall->peak_allocated) {
        overall->peak_allocated = overall->current_allocated;
    }

    if (category_stats->current_allocated > category_stats->peak_allocated) {
        category_stats->peak_allocated = category_stats->current_allocated;
    }

    unlock_state();

    return ptr;
}

// 记录内存释放
void memory_stats_record_free(void* ptr) {
    if (!g_state.initialized || !g_state.tracking_enabled || ptr == NULL) {
        free(ptr);
        return;
    }

    lock_state();

    // 查找分配记录
    MemoryAllocation** prev = &g_state.allocations;
    MemoryAllocation* current = g_state.allocations;

    while (current != NULL) {
        if (current->ptr == ptr) {
            // 找到分配记录
            *prev = current->next;

            // 更新统计信息
            MemoryStatistics* overall = &g_state.stats.overall;
            MemoryStatistics* category_stats = &g_state.stats.by_category[current->category];

            overall->total_freed += current->size;
            overall->current_allocated -= current->size;
            overall->free_count++;

            category_stats->total_freed += current->size;
            category_stats->current_allocated -= current->size;
            category_stats->free_count++;

            // 释放分配记录
            free(current);

            unlock_state();
            free(ptr);
            return;
        }

        prev = &current->next;
        current = current->next;
    }

    // 未找到分配记录（可能是通过系统malloc分配的）
    unlock_state();
    free(ptr);
}

// 记录内存重分配
void* memory_stats_record_realloc(void* ptr, size_t new_size, MemoryCategory category, const char* filename, int line) {
    if (!g_state.initialized || !g_state.tracking_enabled) {
        return realloc(ptr, new_size);
    }

    if (ptr == NULL) {
        // 相当于malloc
        return memory_stats_record_alloc(new_size, category, filename, line);
    }

    if (new_size == 0) {
        // 相当于free
        memory_stats_record_free(ptr);
        return NULL;
    }

    lock_state();

    // 查找旧分配记录
    MemoryAllocation** prev = &g_state.allocations;
    MemoryAllocation* current = g_state.allocations;
    size_t old_size = 0;
    MemoryCategory old_category = MEM_CATEGORY_UNKNOWN;

    while (current != NULL) {
        if (current->ptr == ptr) {
            // 找到旧记录
            old_size = current->size;
            old_category = current->category;

            // 移除旧记录
            *prev = current->next;
            free(current);
            break;
        }

        prev = &current->next;
        current = current->next;
    }

    // 执行realloc
    void* new_ptr = realloc(ptr, new_size);
    if (new_ptr == NULL) {
        unlock_state();
        return NULL;
    }

    // 创建新分配记录
    MemoryAllocation* alloc = (MemoryAllocation*)malloc(sizeof(MemoryAllocation));
    if (alloc != NULL) {
        alloc->ptr = new_ptr;
        alloc->size = new_size;
        alloc->category = (current != NULL) ? old_category : category;
        alloc->filename = filename;
        alloc->line = line;
        alloc->timestamp = get_timestamp();
        alloc->next = g_state.allocations;
        g_state.allocations = alloc;
    }

    // 更新统计信息
    MemoryStatistics* overall = &g_state.stats.overall;
    MemoryStatistics* category_stats = &g_state.stats.by_category[alloc->category];

    if (current != NULL) {
        // 更新现有分配
        overall->total_allocated += (new_size - old_size);
        overall->current_allocated += (new_size - old_size);

        category_stats->total_allocated += (new_size - old_size);
        category_stats->current_allocated += (new_size - old_size);

        if (new_size > old_size) {
            overall->allocation_count++;
            category_stats->allocation_count++;
        }
    } else {
        // 新的分配（原指针未跟踪）
        overall->total_allocated += new_size;
        overall->current_allocated += new_size;
        overall->allocation_count++;

        category_stats->total_allocated += new_size;
        category_stats->current_allocated += new_size;
        category_stats->allocation_count++;
    }

    if (overall->current_allocated > overall->peak_allocated) {
        overall->peak_allocated = overall->current_allocated;
    }

    if (category_stats->current_allocated > category_stats->peak_allocated) {
        category_stats->peak_allocated = category_stats->current_allocated;
    }

    unlock_state();

    return new_ptr;
}

// 获取当前内存统计信息
void memory_stats_get_stats(MemoryStats* stats) {
    if (!g_state.initialized || stats == NULL) {
        return;
    }

    lock_state();
    memcpy(stats, &g_state.stats, sizeof(MemoryStats));
    unlock_state();
}

// 打印内存统计信息
void memory_stats_print_stats(void) {
    if (!g_state.initialized) {
        printf("[Memory Stats] Not initialized\n");
        return;
    }

    lock_state();

    MemoryStatistics* overall = &g_state.stats.overall;

    printf("\n=== Memory Statistics ===\n");
    printf("Total allocated: %zu bytes\n", overall->total_allocated);
    printf("Total freed: %zu bytes\n", overall->total_freed);
    printf("Currently allocated: %zu bytes\n", overall->current_allocated);
    printf("Peak allocated: %zu bytes\n", overall->peak_allocated);
    printf("Allocation count: %llu\n", (unsigned long long)overall->allocation_count);
    printf("Free count: %llu\n", (unsigned long long)overall->free_count);

    if (overall->allocation_count > overall->free_count) {
        printf("Possible leaks: %llu allocations not freed\n",
               (unsigned long long)(overall->allocation_count - overall->free_count));
    }

    unlock_state();
}

// 按分类打印内存统计信息
void memory_stats_print_by_category(void) {
    if (!g_state.initialized) {
        return;
    }

    lock_state();

    printf("\n=== Memory Statistics by Category ===\n");
    printf("%-25s %12s %12s %12s %12s\n",
           "Category", "Current(bytes)", "Peak(bytes)", "Allocations", "Frees");
    printf("%-25s %12s %12s %12s %12s\n",
           "------", "----------", "----------", "--------", "----");

    for (int i = 0; i < MEM_CATEGORY_COUNT; i++) {
        MemoryStatistics* stats = &g_state.stats.by_category[i];
        if (stats->allocation_count > 0 || stats->current_allocated > 0) {
            printf("%-25s %12zu %12zu %12llu %12llu\n",
                   memory_stats_category_name((MemoryCategory)i),
                   stats->current_allocated,
                   stats->peak_allocated,
                   (unsigned long long)stats->allocation_count,
                   (unsigned long long)stats->free_count);
        }
    }

    unlock_state();
}

// 检测并报告内存泄漏
void memory_stats_report_leaks(void) {
    if (!g_state.initialized || !g_state.leak_detection_enabled) {
        return;
    }

    lock_state();

    MemoryAllocation* current = g_state.allocations;
    size_t leak_count = 0;
    size_t leak_bytes = 0;

    if (current != NULL) {
        printf("\n=== Memory Leak Report ===\n");

        while (current != NULL) {
            printf("Leak: %p, size: %zu bytes, category: %s",
                   current->ptr, current->size,
                   memory_stats_category_name(current->category));

            if (current->filename != NULL) {
                printf(", location: %s:%d", current->filename, current->line);
            }

            printf("\n");

            leak_count++;
            leak_bytes += current->size;
            current = current->next;
        }

        printf("Total: %zu leaks, %zu bytes\n", leak_count, leak_bytes);
    } else {
        printf("[Memory Stats] No memory leaks detected\n");
    }

    unlock_state();
}

// 重置统计信息
void memory_stats_reset_stats(void) {
    if (!g_state.initialized) {
        return;
    }

    lock_state();

    // 释放所有分配记录
    MemoryAllocation* current = g_state.allocations;
    while (current != NULL) {
        MemoryAllocation* next = current->next;
        free(current);
        current = next;
    }

    g_state.allocations = NULL;

    // 重置统计信息
    memset(&g_state.stats, 0, sizeof(g_state.stats));

    unlock_state();
}

// 获取分类名称字符串
const char* memory_stats_category_name(MemoryCategory category) {
    static const char* category_names[MEM_CATEGORY_COUNT] = {
        "Unknown",
        "Framework module",
        "Decoder manager",
        "Decoder base class",
        "Dummy decoder",
        "PNG decoder",
        "GIF decoder",
        "AVI decoder",
        "MKV decoder",
        "AAC decoder",
        "FLV decoder",
        "MP3 decoder",
        "M4A decoder",
        "OGG decoder",
        "JPEG decoder",
        "BMP decoder",
        "TIFF decoder",
        "WebP decoder",
        "SVG decoder",
        "ICO decoder",
        "HEIC decoder",
        "FLAC decoder",
        "WAV decoder",
        "WMA decoder",
        "AMR decoder",
        "MOV decoder",
        "MP4 decoder",
        "MPEG decoder",
        "RMVB decoder",
        "WebM decoder",
        "WMV decoder",
        // IoT protocol decoders
        "Modbus TCP decoder",
        "Modbus RTU decoder",
        "IEC104 decoder",
        "DNP3 decoder",
        "EtherNet/IP decoder",
        "PROFINET decoder",
        "EtherCAT decoder",
        "CANopen decoder",
        "DeviceNet decoder",
        "CC-Link decoder",
        "POWERLINK decoder",
        "OPC UA decoder",
        "Profibus DP decoder",
        // Application protocol decoders
        "HTTP decoder",
        "DNS decoder",
        "FTP decoder",
        "SMTP decoder",
        "POP3 decoder",
        "SNMP decoder",
        "SMB decoder",
        "IMAP decoder",
        "TLS decoder",
        "DHCP decoder",
        "TFTP decoder",
        "TELNET decoder",
        "SSH decoder",
        "RDP decoder",
        // Session/stream management
        "Session manager",
        "Protocol session",
        "Protocol stream"
    };

    if (category >= 0 && category < MEM_CATEGORY_COUNT) {
        return category_names[category] ? category_names[category] : "Unknown";
    }

    return "Invalid category";
}

// 分类上下文栈操作
void memory_stats_push_category(MemoryCategory category) {
    if (!g_state.initialized) {
        return;
    }

    lock_state();

    if (g_state.category_stack_top < 31) {
        g_state.category_stack_top++;
        g_state.category_stack[g_state.category_stack_top] = category;
    }

    unlock_state();
}

void memory_stats_pop_category(void) {
    if (!g_state.initialized) {
        return;
    }

    lock_state();

    if (g_state.category_stack_top >= 0) {
        g_state.category_stack_top--;
    }

    unlock_state();
}

MemoryCategory memory_stats_get_current_category(void) {
    if (!g_state.initialized) {
        return MEM_CATEGORY_UNKNOWN;
    }

    lock_state();

    MemoryCategory category = MEM_CATEGORY_UNKNOWN;
    if (g_state.category_stack_top >= 0) {
        category = g_state.category_stack[g_state.category_stack_top];
    }

    unlock_state();
    return category;
}

// 包装函数实现
void* media_malloc(size_t size) {
    return memory_stats_record_alloc(size, MEM_CATEGORY_UNKNOWN, NULL, 0);
}

void* media_calloc(size_t num, size_t size) {
    void* ptr = media_malloc(num * size);
    if (ptr != NULL) {
        memset(ptr, 0, num * size);
    }
    return ptr;
}

void* media_realloc(void* ptr, size_t size) {
    return memory_stats_record_realloc(ptr, size, MEM_CATEGORY_UNKNOWN, NULL, 0);
}

void media_free(void* ptr) {
    memory_stats_record_free(ptr);
}

// 带分类的包装函数
void* media_malloc_category(size_t size, MemoryCategory category) {
    return memory_stats_record_alloc(size, category, NULL, 0);
}

void* media_calloc_category(size_t num, size_t size, MemoryCategory category) {
    void* ptr = media_malloc_category(num * size, category);
    if (ptr != NULL) {
        memset(ptr, 0, num * size);
    }
    return ptr;
}

void* media_realloc_category(void* ptr, size_t size, MemoryCategory category) {
    return memory_stats_record_realloc(ptr, size, category, NULL, 0);
}

// 调试版本包装函数
void* media_malloc_debug(size_t size, MemoryCategory category, const char* filename, int line) {
    return memory_stats_record_alloc(size, category, filename, line);
}

void* media_calloc_debug(size_t num, size_t size, MemoryCategory category, const char* filename, int line) {
    void* ptr = media_malloc_debug(num * size, category, filename, line);
    if (ptr != NULL) {
        memset(ptr, 0, num * size);
    }
    return ptr;
}

void* media_realloc_debug(void* ptr, size_t size, MemoryCategory category, const char* filename, int line) {
    return memory_stats_record_realloc(ptr, size, category, filename, line);
}

void media_free_debug(void* ptr, const char* filename, int line) {
    (void)filename; // 未使用
    (void)line;     // 未使用
    memory_stats_record_free(ptr);
}

// 将分类映射到模块
MemoryModule memory_stats_category_to_module(MemoryCategory cat) {
    switch (cat) {
    /* Framework */
    case MEM_CATEGORY_UNKNOWN:
    case MEM_CATEGORY_FRAMEWORK:
    case MEM_CATEGORY_DECODER_MANAGER:
    case MEM_CATEGORY_DECODER:
    case MEM_CATEGORY_DUMMY_DECODER:
        return MEM_MODULE_FRAMEWORK;

    /* Image */
    case MEM_CATEGORY_PNG_DECODER:
    case MEM_CATEGORY_GIF_DECODER:
    case MEM_CATEGORY_JPEG_DECODER:
    case MEM_CATEGORY_BMP_DECODER:
    case MEM_CATEGORY_TIFF_DECODER:
    case MEM_CATEGORY_WEBP_DECODER:
    case MEM_CATEGORY_SVG_DECODER:
    case MEM_CATEGORY_ICO_DECODER:
    case MEM_CATEGORY_HEIC_DECODER:
        return MEM_MODULE_IMAGE;

    /* Audio */
    case MEM_CATEGORY_MP3_DECODER:
    case MEM_CATEGORY_WAV_DECODER:
    case MEM_CATEGORY_FLAC_DECODER:
    case MEM_CATEGORY_AAC_DECODER:
    case MEM_CATEGORY_OGG_DECODER:
    case MEM_CATEGORY_M4A_DECODER:
    case MEM_CATEGORY_WMA_DECODER:
    case MEM_CATEGORY_AMR_DECODER:
        return MEM_MODULE_AUDIO;

    /* Video */
    case MEM_CATEGORY_MP4_DECODER:
    case MEM_CATEGORY_AVI_DECODER:
    case MEM_CATEGORY_MOV_DECODER:
    case MEM_CATEGORY_MKV_DECODER:
    case MEM_CATEGORY_FLV_DECODER:
    case MEM_CATEGORY_WMV_DECODER:
    case MEM_CATEGORY_MPEG_DECODER:
    case MEM_CATEGORY_RMVB_DECODER:
    case MEM_CATEGORY_WEBM_DECODER:
        return MEM_MODULE_VIDEO;

    /* IoT */
    case MEM_CATEGORY_MODBUS_TCP_DECODER:
    case MEM_CATEGORY_MODBUS_RTU_DECODER:
    case MEM_CATEGORY_IEC104_DECODER:
    case MEM_CATEGORY_DNP3_DECODER:
    case MEM_CATEGORY_ETHERNET_IP_DECODER:
    case MEM_CATEGORY_PROFINET_DECODER:
    case MEM_CATEGORY_ETHERCAT_DECODER:
    case MEM_CATEGORY_CANOPEN_DECODER:
    case MEM_CATEGORY_DEVICENET_DECODER:
    case MEM_CATEGORY_CC_LINK_DECODER:
    case MEM_CATEGORY_POWERLINK_DECODER:
    case MEM_CATEGORY_OPCUA_DECODER:
    case MEM_CATEGORY_PROFIBUS_DP_DECODER:
        return MEM_MODULE_IOT;

    /* Protocol */
    case MEM_CATEGORY_HTTP_DECODER:
    case MEM_CATEGORY_DNS_DECODER:
    case MEM_CATEGORY_FTP_DECODER:
    case MEM_CATEGORY_SMTP_DECODER:
    case MEM_CATEGORY_POP3_DECODER:
    case MEM_CATEGORY_SNMP_DECODER:
    case MEM_CATEGORY_SMB_DECODER:
    case MEM_CATEGORY_IMAP_DECODER:
    case MEM_CATEGORY_TLS_DECODER:
    case MEM_CATEGORY_DHCP_DECODER:
    case MEM_CATEGORY_TFTP_DECODER:
    case MEM_CATEGORY_TELNET_DECODER:
    case MEM_CATEGORY_SSH_DECODER:
    case MEM_CATEGORY_RDP_DECODER:
        return MEM_MODULE_PROTOCOL;

    /* Session */
    case MEM_CATEGORY_SESSION_MANAGER:
    case MEM_CATEGORY_PROTOCOL_SESSION:
    case MEM_CATEGORY_PROTOCOL_STREAM:
        return MEM_MODULE_SESSION;

    default:
        return MEM_MODULE_FRAMEWORK;
    }
}

// 返回模块名称字符串
const char* memory_stats_module_name(MemoryModule mod) {
    static const char* names[MEM_MODULE_COUNT] = {
        "Framework",
        "Image",
        "Audio",
        "Video",
        "IoT",
        "Protocol",
        "Session"
    };
    if (mod >= 0 && mod < MEM_MODULE_COUNT) {
        return names[mod];
    }
    return "Unknown";
}

// 按模块聚合统计
void memory_stats_get_module_stats(MemoryModuleStats* out) {
    if (!out) return;
    memset(out, 0, sizeof(MemoryModuleStats));

    if (!g_state.initialized) return;

    lock_state();

    for (int i = 0; i < MEM_CATEGORY_COUNT; i++) {
        const MemoryStatistics* cat = &g_state.stats.by_category[i];
        if (cat->allocation_count == 0 && cat->current_allocated == 0) continue;

        MemoryModule mod = memory_stats_category_to_module((MemoryCategory)i);
        MemoryStatistics* m = &out->by_module[mod];

        m->total_allocated   += cat->total_allocated;
        m->total_freed       += cat->total_freed;
        m->current_allocated += cat->current_allocated;
        m->allocation_count  += cat->allocation_count;
        m->free_count        += cat->free_count;

        /* peak 取各分类 peak 之和（近似值，实际峰值可能更低） */
        m->peak_allocated    += cat->peak_allocated;
    }

    unlock_state();
}