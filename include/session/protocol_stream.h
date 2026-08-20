#ifndef PROTOCOL_STREAM_H
#define PROTOCOL_STREAM_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

// 数据方向
typedef enum {
    STREAM_DIR_REQUEST  = 0,
    STREAM_DIR_RESPONSE = 1
} StreamDirection;

// 事务状态
typedef enum {
    TXN_STATE_PENDING,    // 等待响应
    TXN_STATE_MATCHED,    // 已匹配
    TXN_STATE_TIMEOUT     // 超时
} TransactionState;

// 协议事务记录
typedef struct ProtocolTransaction {
    uint32_t transaction_id;          // 事务ID (如DNS txid)
    TransactionState state;
    time_t request_time;              // 请求时间
    time_t response_time;             // 响应时间 (匹配后填充)
    struct ProtocolTransaction* next; // 链表
} ProtocolTransaction;

// 事务ID提取回调: 从解码器中提取事务ID, 返回true表示成功
typedef bool (*GetTransactionIdFunc)(Decoder* decoder, uint32_t* txn_id);

// 事务完成回调
typedef void (*OnTransactionCompleteFunc)(ProtocolTransaction* txn, void* user_data);

// 协议流 (一种协议的双向数据流)
typedef struct ProtocolStream {
    char protocol_name[32];                // 协议名称
    Decoder* decoders[2];                  // [REQUEST, RESPONSE]
    DecoderFactoryFunc decoder_factory;    // 解码器工厂函数

    // 事务管理
    ProtocolTransaction* transactions;     // 事务链表
    GetTransactionIdFunc get_txn_id;       // 事务ID提取回调
    OnTransactionCompleteFunc on_complete; // 事务完成回调
    void* user_data;                       // 回调用户数据

    struct ProtocolStream* next;           // 链表 (会话中的多条流)
} ProtocolStream;

// 创建协议流
ProtocolStream* protocol_stream_create(const char* protocol_name,
                                       DecoderFactoryFunc factory);

// 销毁协议流
void protocol_stream_destroy(ProtocolStream* stream);

// 向流中送入数据 (自动选择方向对应的解码器)
size_t protocol_stream_feed(ProtocolStream* stream, StreamDirection dir,
                            const uint8_t* data, size_t length, bool is_final);

// 设置事务ID提取回调
void protocol_stream_set_txn_callback(ProtocolStream* stream,
                                      GetTransactionIdFunc get_txn_id,
                                      OnTransactionCompleteFunc on_complete,
                                      void* user_data);

// 查找事务
ProtocolTransaction* protocol_stream_find_transaction(ProtocolStream* stream,
                                                      uint32_t txn_id);

// 清理超时事务
void protocol_stream_cleanup_transactions(ProtocolStream* stream,
                                          time_t timeout_seconds);

// 获取待处理事务数量
size_t protocol_stream_pending_count(const ProtocolStream* stream);

#ifdef __cplusplus
}
#endif

#endif /* PROTOCOL_STREAM_H */
