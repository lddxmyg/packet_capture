#ifndef DECODER_DNS_H
#define DECODER_DNS_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// DNS解码器创建函数
Decoder* dns_decoder_create(void);

// 从DNS解码器中提取事务ID (header.id)
// 用于 ProtocolStream 的 GetTransactionIdFunc 回调
bool dns_get_transaction_id(Decoder* decoder, uint32_t* txn_id);

// 便捷函数: 为DNS流注册事务ID提取回调
// 需要包含 protocol_stream.h 后使用
struct ProtocolStream;
struct ProtocolTransaction;
void dns_stream_setup(struct ProtocolStream* stream,
                      void (*on_complete)(struct ProtocolTransaction*, void*),
                      void* user_data);

// DNS端口
#define DNS_PORT 53

// DNS消息类型
#define DNS_TYPE_QUERY    0
#define DNS_TYPE_RESPONSE 1

// DNS操作码
#define DNS_OPCODE_QUERY  0  // 标准查询
#define DNS_OPCODE_IQUERY 1  // 反向查询
#define DNS_OPCODE_STATUS 2  // 服务器状态请求
#define DNS_OPCODE_NOTIFY 4  // 通知
#define DNS_OPCODE_UPDATE 5  // 动态更新

// DNS响应码
#define DNS_RCODE_NOERROR  0  // 无错误
#define DNS_RCODE_FORMERR  1  // 格式错误
#define DNS_RCODE_SERVFAIL 2  // 服务器失败
#define DNS_RCODE_NXDOMAIN 3  // 域名不存在
#define DNS_RCODE_NOTIMP   4  // 未实现
#define DNS_RCODE_REFUSED  5  // 拒绝

// DNS查询类型
#define DNS_QTYPE_A     1   // IPv4地址
#define DNS_QTYPE_NS    2   // 名称服务器
#define DNS_QTYPE_CNAME 5   // 规范名称
#define DNS_QTYPE_SOA   6   // 授权开始
#define DNS_QTYPE_PTR   12  // 指针记录
#define DNS_QTYPE_MX    15  // 邮件交换
#define DNS_QTYPE_TXT   16  // 文本记录
#define DNS_QTYPE_AAAA  28  // IPv6地址
#define DNS_QTYPE_SRV   33  // 服务记录
#define DNS_QTYPE_ANY   255 // 所有记录

// DNS查询类
#define DNS_QCLASS_IN 1   // Internet
#define DNS_QCLASS_CS 2   // CSNET
#define DNS_QCLASS_CH 3   // CHAOS
#define DNS_QCLASS_HS 4   // Hesiod
#define DNS_QCLASS_ANY 255 // 任意类

// DNS解码器状态
typedef enum {
    DNS_STATE_HEADER,      // 解析DNS头部
    DNS_STATE_QUESTION,    // 解析问题部分
    DNS_STATE_ANSWER,      // 解析应答部分
    DNS_STATE_AUTHORITY,   // 解析授权部分
    DNS_STATE_ADDITIONAL,  // 解析附加部分
    DNS_STATE_COMPLETE,    // 解析完成
    DNS_STATE_ERROR        // 错误状态
} DnsState;

// DNS头部结构 (12字节)
typedef struct {
    uint16_t id;           // 事务ID
    uint16_t flags;        // 标志位
    uint16_t qdcount;      // 问题数
    uint16_t ancount;      // 应答数
    uint16_t nscount;      // 授权记录数
    uint16_t arcount;      // 附加记录数
} DnsHeader;

// DNS问题记录
typedef struct DnsQuestion {
    char* qname;           // 查询名称
    uint16_t qtype;        // 查询类型
    uint16_t qclass;       // 查询类
    struct DnsQuestion* next;
} DnsQuestion;

// DNS资源记录
typedef struct DnsResourceRecord {
    char* name;            // 域名
    uint16_t type;         // 类型
    uint16_t rclass;       // 类
    uint32_t ttl;          // 生存时间
    uint16_t rdlength;     // 数据长度
    uint8_t* rdata;        // 资源数据
    struct DnsResourceRecord* next;
} DnsResourceRecord;

// DNS消息
typedef struct {
    DnsHeader header;
    DnsQuestion* questions;
    DnsResourceRecord* answers;
    DnsResourceRecord* authorities;
    DnsResourceRecord* additionals;
} DnsMessage;

// DNS解码器私有数据
typedef struct {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    // 状态机状态
    DnsState state;
    size_t offset;

    // 当前解析的消息
    DnsMessage message;

    // 解析计数器
    uint16_t questions_parsed;
    uint16_t answers_parsed;
    uint16_t authorities_parsed;
    uint16_t additionals_parsed;

    // 统计信息
    uint32_t query_count;
    uint32_t response_count;
    uint32_t error_count;
} DnsDecoderData;

// 状态处理函数类型
typedef bool (*DnsStateHandler)(DnsDecoderData* data);

// 状态机条目
typedef struct {
    DnsState state;
    DnsStateHandler handler;
} DnsStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif /* DECODER_DNS_H */
