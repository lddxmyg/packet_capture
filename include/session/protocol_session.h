#ifndef PROTOCOL_SESSION_H
#define PROTOCOL_SESSION_H

#include "protocol_stream.h"
#include <stdint.h>
#include <stdbool.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

// 会话状态
typedef enum {
    SESSION_STATE_ACTIVE,
    SESSION_STATE_CLOSING,
    SESSION_STATE_CLOSED
} SessionState;

// 会话键 (归一化5元组)
typedef struct {
    uint32_t src_ip;       // 较小IP在前
    uint32_t dst_ip;       // 较大IP在后
    uint16_t src_port;     // 对应src_ip的端口
    uint16_t dst_port;     // 对应dst_ip的端口
    uint8_t  protocol;     // 传输层协议 (6=TCP, 17=UDP)
} SessionKey;

// 协议会话
typedef struct ProtocolSession {
    SessionKey key;
    SessionState state;
    time_t created_time;
    time_t last_active_time;

    // 原始方向记录 (用于判断请求/响应方向)
    uint32_t initiator_ip;    // 发起方IP (第一个包的src_ip)
    uint16_t initiator_port;  // 发起方端口

    // 协议流链表
    ProtocolStream* streams;

    // 流量统计
    uint64_t packet_count;     // 总包数
    uint64_t byte_count;       // 总字节数
    uint64_t req_packets;      // 请求方向包数
    uint64_t rsp_packets;      // 响应方向包数
    bool     is_new;           // 是否为新建会话 (首次分发后置false)

    // TCP连接状态跟踪
    uint8_t  fin_count;        // 收到的FIN包数量 (>=4表示四次挥手完成)
    bool     has_rst;          // 是否收到RST

    // 哈希表链表
    struct ProtocolSession* next;
} ProtocolSession;

// 构建归一化会话键
SessionKey session_key_build(uint32_t src_ip, uint32_t dst_ip,
                             uint16_t src_port, uint16_t dst_port,
                             uint8_t protocol);

// 比较会话键
bool session_key_equal(const SessionKey* a, const SessionKey* b);

// 计算会话键哈希
uint32_t session_key_hash(const SessionKey* key);

// 创建会话
ProtocolSession* protocol_session_create(const SessionKey* key,
                                         uint32_t initiator_ip,
                                         uint16_t initiator_port);

// 销毁会话
void protocol_session_destroy(ProtocolSession* session);

// 查找或创建协议流
ProtocolStream* protocol_session_get_stream(ProtocolSession* session,
                                            const char* protocol_name,
                                            DecoderFactoryFunc factory);

// 判断数据包方向
StreamDirection protocol_session_get_direction(const ProtocolSession* session,
                                               uint32_t src_ip,
                                               uint16_t src_port);

// 更新活跃时间
void protocol_session_touch(ProtocolSession* session);

// 检查会话是否超时
bool protocol_session_is_expired(const ProtocolSession* session,
                                 time_t timeout_seconds);

#ifdef __cplusplus
}
#endif

#endif /* PROTOCOL_SESSION_H */
