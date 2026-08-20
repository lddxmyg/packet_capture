#ifndef PROTOCOL_DISPATCHER_H
#define PROTOCOL_DISPATCHER_H

#include "session_manager.h"
#include "packet_capture.h"
#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// 最大端口映射数
#define MAX_PORT_MAPPINGS 128

// 端口-协议映射条目
typedef struct {
    uint16_t port;                         // 知名端口
    const char* protocol_name;             // 协议名
    DecoderFactoryFunc factory;            // 解码器工厂
    GetTransactionIdFunc get_txn_id;       // 可选: 事务ID提取
} PortMapping;

// 协议分发器
typedef struct {
    SessionManager* session_mgr;           // 会话管理器 (拥有)
    PortMapping mappings[MAX_PORT_MAPPINGS];
    size_t mapping_count;

    // 事务完成回调 (全局)
    OnTransactionCompleteFunc on_txn_complete;
    void* txn_user_data;

    // 统计
    uint64_t dispatched_count;
    uint64_t unknown_count;
} ProtocolDispatcher;

// 创建分发器 (内部创建SessionManager)
ProtocolDispatcher* protocol_dispatcher_create(void);

// 销毁分发器
void protocol_dispatcher_destroy(ProtocolDispatcher* disp);

// 注册端口-协议映射
bool protocol_dispatcher_register(ProtocolDispatcher* disp,
                                  uint16_t port,
                                  const char* protocol_name,
                                  DecoderFactoryFunc factory,
                                  GetTransactionIdFunc get_txn_id);

// 注册所有内置协议 (DNS, HTTP, FTP, SSH, ...)
void protocol_dispatcher_register_defaults(ProtocolDispatcher* disp);

// 设置事务完成回调
void protocol_dispatcher_set_txn_callback(ProtocolDispatcher* disp,
                                          OnTransactionCompleteFunc callback,
                                          void* user_data);

// 主分发入口: 根据目的端口识别协议, 送入SessionManager
// 返回识别到的协议名, 未识别返回NULL
const char* protocol_dispatcher_dispatch(ProtocolDispatcher* disp,
                                         const CapturedPacket* packet);

// 扩展分发入口: 额外返回是否为新会话
const char* protocol_dispatcher_dispatch_ex(ProtocolDispatcher* disp,
                                            const CapturedPacket* packet,
                                            bool* is_new_session);

// 便捷函数: 直接作为PacketCapture的回调使用
// user_data 应为 ProtocolDispatcher*
void protocol_dispatcher_packet_callback(const CapturedPacket* packet,
                                         void* user_data);

// 根据端口查找协议名
const char* protocol_dispatcher_lookup(const ProtocolDispatcher* disp,
                                       uint16_t port);

// 清理超时会话
size_t protocol_dispatcher_cleanup(ProtocolDispatcher* disp);

// 获取内部SessionManager (用于高级操作)
SessionManager* protocol_dispatcher_get_session_manager(ProtocolDispatcher* disp);

#ifdef __cplusplus
}
#endif

#endif /* PROTOCOL_DISPATCHER_H */
