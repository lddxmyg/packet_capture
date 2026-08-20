#ifndef MEMORY_STATS_H
#define MEMORY_STATS_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// 内存分配分类标签
typedef enum {
    MEM_CATEGORY_UNKNOWN = 0,      // 未知分类
    MEM_CATEGORY_FRAMEWORK,        // 框架模块
    MEM_CATEGORY_DECODER_MANAGER,  // 解码器管理器
    MEM_CATEGORY_DECODER,          // 解码器基类
    MEM_CATEGORY_DUMMY_DECODER,    // 模拟解码器
    MEM_CATEGORY_PNG_DECODER,      // PNG解码器
    MEM_CATEGORY_GIF_DECODER,      // GIF解码器
    MEM_CATEGORY_AVI_DECODER,      // AVI解码器
    MEM_CATEGORY_MKV_DECODER,      // MKV解码器
    MEM_CATEGORY_AAC_DECODER,      // AAC解码器
    MEM_CATEGORY_FLV_DECODER,      // FLV解码器
    MEM_CATEGORY_MP3_DECODER,      // MP3解码器
    MEM_CATEGORY_M4A_DECODER,      // M4A解码器
    MEM_CATEGORY_OGG_DECODER,      // OGG解码器
    MEM_CATEGORY_JPEG_DECODER,     // JPEG解码器
    MEM_CATEGORY_BMP_DECODER,      // BMP解码器
    MEM_CATEGORY_TIFF_DECODER,     // TIFF解码器
    MEM_CATEGORY_WEBP_DECODER,     // WebP解码器
    MEM_CATEGORY_SVG_DECODER,      // SVG解码器
    MEM_CATEGORY_ICO_DECODER,      // ICO解码器
    MEM_CATEGORY_HEIC_DECODER,     // HEIC解码器
    MEM_CATEGORY_FLAC_DECODER,     // FLAC解码器
    MEM_CATEGORY_WAV_DECODER,      // WAV解码器
    MEM_CATEGORY_WMA_DECODER,      // WMA解码器
    MEM_CATEGORY_AMR_DECODER,      // AMR解码器
    MEM_CATEGORY_MOV_DECODER,      // MOV解码器
    MEM_CATEGORY_MP4_DECODER,      // MP4解码器
    MEM_CATEGORY_MPEG_DECODER,     // MPEG解码器
    MEM_CATEGORY_RMVB_DECODER,     // RMVB解码器
    MEM_CATEGORY_WEBM_DECODER,     // WebM解码器
    MEM_CATEGORY_WMV_DECODER,      // WMV解码器
    // IoT协议解码器分类
    MEM_CATEGORY_MODBUS_TCP_DECODER,    // Modbus TCP解码器
    MEM_CATEGORY_MODBUS_RTU_DECODER,    // Modbus RTU解码器
    MEM_CATEGORY_IEC104_DECODER,        // IEC 60870-5-104解码器
    MEM_CATEGORY_DNP3_DECODER,          // DNP3解码器
    MEM_CATEGORY_ETHERNET_IP_DECODER,   // EtherNet/IP解码器
    MEM_CATEGORY_PROFINET_DECODER,      // PROFINET解码器
    MEM_CATEGORY_ETHERCAT_DECODER,      // EtherCAT解码器
    MEM_CATEGORY_CANOPEN_DECODER,       // CANopen解码器
    MEM_CATEGORY_DEVICENET_DECODER,     // DeviceNet解码器
    MEM_CATEGORY_CC_LINK_DECODER,       // CC-Link解码器
    MEM_CATEGORY_POWERLINK_DECODER,     // POWERLINK解码器
    MEM_CATEGORY_OPCUA_DECODER,         // OPC UA解码器
    MEM_CATEGORY_PROFIBUS_DP_DECODER,   // Profibus DP解码器
    // 应用层协议解码器分类
    MEM_CATEGORY_HTTP_DECODER,          // HTTP解码器
    MEM_CATEGORY_DNS_DECODER,           // DNS解码器
    MEM_CATEGORY_FTP_DECODER,           // FTP解码器
    MEM_CATEGORY_SMTP_DECODER,          // SMTP解码器
    MEM_CATEGORY_POP3_DECODER,          // POP3解码器
    MEM_CATEGORY_SNMP_DECODER,          // SNMP解码器
    MEM_CATEGORY_SMB_DECODER,           // SMB解码器
    MEM_CATEGORY_IMAP_DECODER,          // IMAP解码器
    MEM_CATEGORY_TLS_DECODER,           // TLS解码器
    MEM_CATEGORY_DHCP_DECODER,          // DHCP解码器
    MEM_CATEGORY_TFTP_DECODER,          // TFTP解码器
    MEM_CATEGORY_TELNET_DECODER,        // TELNET解码器
    MEM_CATEGORY_SSH_DECODER,           // SSH解码器
    MEM_CATEGORY_RDP_DECODER,           // RDP解码器
    // 会话/流管理分类
    MEM_CATEGORY_SESSION_MANAGER,       // 会话管理器
    MEM_CATEGORY_PROTOCOL_SESSION,      // 协议会话
    MEM_CATEGORY_PROTOCOL_STREAM,       // 协议流
    // 可以继续添加其他解码器分类
    MEM_CATEGORY_COUNT             // 分类数量
} MemoryCategory;

// 内存分配信息结构
typedef struct MemoryAllocation {
    void* ptr;                     // 分配的内存指针
    size_t size;                   // 分配的大小
    MemoryCategory category;       // 分类标签
    const char* filename;          // 源文件名（可选）
    int line;                      // 源代码行号（可选）
    uint64_t timestamp;            // 时间戳（可选）
    struct MemoryAllocation* next; // 链表下一个节点
} MemoryAllocation;

// 内存统计信息
typedef struct {
    size_t total_allocated;        // 总分配字节数
    size_t total_freed;            // 总释放字节数
    size_t current_allocated;      // 当前分配字节数
    size_t peak_allocated;         // 峰值分配字节数
    uint64_t allocation_count;     // 分配次数
    uint64_t free_count;           // 释放次数
    size_t leak_count;             // 泄漏数量（如果启用跟踪）
} MemoryStatistics;

// 模块分组枚举（将多个分类归入逻辑模块）
#define MEM_MODULE_COUNT 7
typedef enum {
    MEM_MODULE_FRAMEWORK = 0,  // 框架核心: UNKNOWN, FRAMEWORK, DECODER_MANAGER, DECODER, DUMMY
    MEM_MODULE_IMAGE,          // 图像解码器: PNG, GIF, JPEG, BMP, TIFF, WebP, SVG, ICO, HEIC
    MEM_MODULE_AUDIO,          // 音频解码器: MP3, WAV, FLAC, AAC, OGG, M4A, WMA, AMR
    MEM_MODULE_VIDEO,          // 视频解码器: MP4, AVI, MOV, MKV, FLV, WMV, MPEG, RMVB, WebM
    MEM_MODULE_IOT,            // IoT协议: Modbus, IEC104, DNP3, EtherNet/IP, PROFINET, etc.
    MEM_MODULE_PROTOCOL,       // 应用协议: HTTP, DNS, FTP, SMTP, POP3, SNMP, SMB, etc.
    MEM_MODULE_SESSION         // 会话管理: SESSION_MANAGER, PROTOCOL_SESSION, PROTOCOL_STREAM
} MemoryModule;

// 模块级统计信息
typedef struct {
    MemoryStatistics by_module[MEM_MODULE_COUNT];
} MemoryModuleStats;

// 分类统计信息
typedef struct {
    MemoryStatistics overall;      // 总体统计
    MemoryStatistics by_category[MEM_CATEGORY_COUNT]; // 按分类统计
} MemoryStats;

// 初始化内存统计系统
bool memory_stats_init(void);

// 销毁内存统计系统，释放所有资源
void memory_stats_shutdown(void);

// 启用/禁用内存跟踪
void memory_stats_enable_tracking(bool enable);

// 启用/禁用内存泄漏检测
void memory_stats_enable_leak_detection(bool enable);

// 记录内存分配（内部使用）
void* memory_stats_record_alloc(size_t size, MemoryCategory category, const char* filename, int line);

// 记录内存释放（内部使用）
void memory_stats_record_free(void* ptr);

// 记录内存重分配（内部使用）
void* memory_stats_record_realloc(void* ptr, size_t new_size, MemoryCategory category, const char* filename, int line);

// 获取当前内存统计信息
void memory_stats_get_stats(MemoryStats* stats);

// 打印内存统计信息到stdout
void memory_stats_print_stats(void);

// 按分类打印内存统计信息
void memory_stats_print_by_category(void);

// 检测并报告内存泄漏
void memory_stats_report_leaks(void);

// 重置统计信息（但不释放当前跟踪的分配）
void memory_stats_reset_stats(void);

// 获取分类名称字符串
const char* memory_stats_category_name(MemoryCategory category);

// 设置当前线程的分类上下文（用于自动分类）
void memory_stats_push_category(MemoryCategory category);
void memory_stats_pop_category(void);
MemoryCategory memory_stats_get_current_category(void);

// 包装函数（可以直接使用）
void* media_malloc(size_t size);
void* media_calloc(size_t num, size_t size);
void* media_realloc(void* ptr, size_t size);
void media_free(void* ptr);

// 带分类的包装函数
void* media_malloc_category(size_t size, MemoryCategory category);
void* media_calloc_category(size_t num, size_t size, MemoryCategory category);
void* media_realloc_category(void* ptr, size_t size, MemoryCategory category);

// 带文件名和行号的包装函数（用于宏）
void* media_malloc_debug(size_t size, MemoryCategory category, const char* filename, int line);
void* media_calloc_debug(size_t num, size_t size, MemoryCategory category, const char* filename, int line);
void* media_realloc_debug(void* ptr, size_t size, MemoryCategory category, const char* filename, int line);
void media_free_debug(void* ptr, const char* filename, int line);

// 模块分组统计 API
MemoryModule memory_stats_category_to_module(MemoryCategory cat);
const char* memory_stats_module_name(MemoryModule mod);
void memory_stats_get_module_stats(MemoryModuleStats* out);

// 注意：在Windows上重载标准库函数可能导致编译错误
// 建议使用DECODER_MALLOC/DECODER_FREE等宏代替直接调用malloc/free

#ifdef __cplusplus
}
#endif

#endif // MEMORY_STATS_H