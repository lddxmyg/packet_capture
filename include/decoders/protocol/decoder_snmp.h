#ifndef DECODER_SNMP_H
#define DECODER_SNMP_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// SNMP解码器创建函数
Decoder* snmp_decoder_create(void);

// SNMP端口
#define SNMP_AGENT_PORT 161
#define SNMP_TRAP_PORT  162

// SNMP版本
#define SNMP_VERSION_1   0  // SNMPv1
#define SNMP_VERSION_2C  1  // SNMPv2c
#define SNMP_VERSION_3   3  // SNMPv3

// SNMP PDU类型
#define SNMP_PDU_GET_REQUEST      0xA0  // GetRequest
#define SNMP_PDU_GET_NEXT_REQUEST 0xA1  // GetNextRequest
#define SNMP_PDU_GET_RESPONSE     0xA2  // GetResponse
#define SNMP_PDU_SET_REQUEST      0xA3  // SetRequest
#define SNMP_PDU_TRAP             0xA4  // Trap (SNMPv1)
#define SNMP_PDU_GET_BULK_REQUEST 0xA5  // GetBulkRequest (SNMPv2c/v3)
#define SNMP_PDU_INFORM_REQUEST   0xA6  // InformRequest (SNMPv2c/v3)
#define SNMP_PDU_SNMPV2_TRAP     0xA7  // SNMPv2-Trap (SNMPv2c/v3)

// SNMP错误状态码
#define SNMP_ERR_NO_ERROR    0  // 无错误
#define SNMP_ERR_TOO_BIG     1  // 响应报文太大
#define SNMP_ERR_NO_SUCH_NAME 2 // 无此名称
#define SNMP_ERR_BAD_VALUE   3  // 值错误
#define SNMP_ERR_READ_ONLY   4  // 只读
#define SNMP_ERR_GEN_ERR     5  // 一般错误

// ASN.1 BER标签类型
#define SNMP_ASN1_INTEGER          0x02  // 整数
#define SNMP_ASN1_OCTET_STRING     0x04  // 字节串
#define SNMP_ASN1_NULL             0x05  // 空值
#define SNMP_ASN1_OID              0x06  // 对象标识符
#define SNMP_ASN1_SEQUENCE         0x30  // 序列

// SNMP解码器状态
typedef enum {
    SNMP_STATE_MESSAGE_HEADER,  // 解析消息头部(SEQUENCE)
    SNMP_STATE_VERSION,         // 解析版本号
    SNMP_STATE_COMMUNITY,       // 解析团体名
    SNMP_STATE_PDU_HEADER,      // 解析PDU头部
    SNMP_STATE_PDU_FIELDS,      // 解析PDU字段(请求ID/错误状态/错误索引)
    SNMP_STATE_VARBIND_LIST,    // 解析变量绑定列表
    SNMP_STATE_COMPLETE,        // 解析完成
    SNMP_STATE_ERROR            // 错误状态
} SnmpState;

// SNMP变量绑定
typedef struct SnmpVarbind {
    char* oid;                  // 对象标识符
    uint8_t value_type;         // 值类型(ASN.1标签)
    uint8_t* value;             // 值数据
    size_t value_length;        // 值长度
    struct SnmpVarbind* next;
} SnmpVarbind;

// SNMP PDU结构
typedef struct {
    uint8_t pdu_type;           // PDU类型
    int32_t request_id;         // 请求ID
    int32_t error_status;       // 错误状态
    int32_t error_index;        // 错误索引
    SnmpVarbind* varbinds;      // 变量绑定列表
} SnmpPdu;

// SNMP消息头部
typedef struct {
    int32_t version;            // SNMP版本
    char* community;            // 团体名(v1/v2c)
    size_t message_length;      // 消息总长度
} SnmpMessageHeader;

// SNMP消息
typedef struct {
    SnmpMessageHeader header;
    SnmpPdu pdu;
} SnmpMessage;

// SNMP解码器私有数据
typedef struct {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    // 状态机状态
    SnmpState state;
    size_t offset;

    // 当前解析的消息
    SnmpMessage message;

    // 变量绑定解析计数
    uint16_t varbinds_parsed;

    // 统计信息
    uint32_t get_request_count;
    uint32_t get_next_count;
    uint32_t set_request_count;
    uint32_t get_response_count;
    uint32_t trap_count;
    uint32_t error_count;
} SnmpDecoderData;

// 状态处理函数类型
typedef bool (*SnmpStateHandler)(SnmpDecoderData* data);

// 状态机条目
typedef struct {
    SnmpState state;
    SnmpStateHandler handler;
} SnmpStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif /* DECODER_SNMP_H */
