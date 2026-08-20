#ifndef SESSION_MANAGER_H
#define SESSION_MANAGER_H

#include "protocol_session.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// 默认哈希表大小
#define SESSION_HASH_TABLE_SIZE 256

// 默认会话超时 (秒)
#define SESSION_DEFAULT_TIMEOUT 10

// 数据包信息
typedef struct {
    uint32_t src_ip;
    uint32_t dst_ip;
    uint16_t src_port;
    uint16_t dst_port;
    uint8_t  transport_protocol;   // 6=TCP, 17=UDP
    uint8_t  tcp_flags;            // TCP标志位 (FIN/RST/SYN等)
    const char* app_protocol;      // 应用层协议名 (如 "dns", "http")
    const uint8_t* payload;
    size_t payload_length;
    bool is_final;                 // 是否为最后一个分片
} PacketInfo;

// 协议注册信息
typedef struct ProtocolRegistration {
    char protocol_name[32];
    DecoderFactoryFunc factory;
    GetTransactionIdFunc get_txn_id;       // 可选: 事务ID提取
    OnTransactionCompleteFunc on_complete; // 可选: 事务完成回调
    void* user_data;                       // 回调用户数据
    struct ProtocolRegistration* next;
} ProtocolRegistration;

// 会话管理器
typedef struct {
    ProtocolSession* buckets[SESSION_HASH_TABLE_SIZE]; // 哈希表
    size_t session_count;                               // 活跃会话数
    time_t session_timeout;                             // 会话超时时间
    ProtocolRegistration* registrations;                // 已注册协议
} SessionManager;

// 创建会话管理器
SessionManager* session_manager_create(void);

// 销毁会话管理器
void session_manager_destroy(SessionManager* mgr);

// 注册协议 (含可选的事务回调)
bool session_manager_register_protocol(SessionManager* mgr,
                                       const char* protocol_name,
                                       DecoderFactoryFunc factory,
                                       GetTransactionIdFunc get_txn_id,
                                       OnTransactionCompleteFunc on_complete,
                                       void* user_data);

// 处理数据包 (核心入口)
bool session_manager_process_packet(SessionManager* mgr,
                                    const PacketInfo* packet);

// 处理数据包 (扩展版: 额外返回是否为新会话/首次见到)
// is_new_session 为 NULL 时等价于 session_manager_process_packet
bool session_manager_process_packet_ex(SessionManager* mgr,
                                       const PacketInfo* packet,
                                       bool* is_new_session);

// 查找会话
ProtocolSession* session_manager_find_session(SessionManager* mgr,
                                              const SessionKey* key);

// 清理超时会话
size_t session_manager_cleanup(SessionManager* mgr);

// 设置会话超时时间
void session_manager_set_timeout(SessionManager* mgr, time_t timeout_seconds);

// 获取活跃会话数
size_t session_manager_session_count(const SessionManager* mgr);

// 遍历所有会话的回调
typedef void (*SessionForeachFunc)(const ProtocolSession* session, void* user_data);

// 遍历所有活跃会话
void session_manager_foreach(const SessionManager* mgr,
                             SessionForeachFunc callback,
                             void* user_data);

#ifdef __cplusplus
}
#endif

#endif /* SESSION_MANAGER_H */
