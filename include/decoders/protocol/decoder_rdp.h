#ifndef DECODER_RDP_H
#define DECODER_RDP_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// RDP解码器创建函数
Decoder* rdp_decoder_create(void);

// 从RDP解码器中提取事务ID
// RDP没有天然的事务ID，使用MCS channel_id + PDU序号组合
bool rdp_get_transaction_id(Decoder* decoder, uint32_t* txn_id);

// 便捷函数: 为RDP流注册事务回调
struct ProtocolStream;
struct ProtocolTransaction;
void rdp_stream_setup(struct ProtocolStream* stream,
                      void (*on_complete)(struct ProtocolTransaction*, void*),
                      void* user_data);

// RDP端口
#define RDP_PORT 3389

// ============================================================
// TPKT (RFC 1006) - TCP上的ISO传输服务
// ============================================================
#define TPKT_VERSION       3
#define TPKT_HEADER_LEN    4   // version(1) + reserved(1) + length(2)

// ============================================================
// X.224 (ISO 8073) - 连接协议
// ============================================================
// X.224 PDU类型 (高4位)
#define X224_TPDU_CONNECTION_REQUEST  0xE0  // CR
#define X224_TPDU_CONNECTION_CONFIRM  0xD0  // CC
#define X224_TPDU_DISCONNECT_REQUEST  0x80  // DR
#define X224_TPDU_DATA                0xF0  // DT
#define X224_TPDU_ERROR               0x70  // ER

// RDP Negotiation 类型
#define RDP_NEG_REQ    0x01  // RDP Negotiation Request
#define RDP_NEG_RSP    0x02  // RDP Negotiation Response
#define RDP_NEG_FAILURE 0x03 // RDP Negotiation Failure

// 请求的安全协议
#define RDP_PROTOCOL_RDP       0x00000000
#define RDP_PROTOCOL_SSL       0x00000001
#define RDP_PROTOCOL_HYBRID    0x00000002
#define RDP_PROTOCOL_RDSTLS    0x00000004
#define RDP_PROTOCOL_HYBRID_EX 0x00000008

// ============================================================
// MCS (T.125) - 多点通信服务
// ============================================================
// MCS PDU类型 (BER/PER编码)
#define MCS_TYPE_CONNECT_INITIAL   0x7F65  // BER: Connect-Initial
#define MCS_TYPE_CONNECT_RESPONSE  0x7F66  // BER: Connect-Response
#define MCS_TYPE_ERECT_DOMAIN     0x04     // PER: Erect-Domain
#define MCS_TYPE_ATTACH_USER_REQ  0x28     // PER: Attach-User-Request
#define MCS_TYPE_ATTACH_USER_CNF  0x2E     // PER: Attach-User-Confirm
#define MCS_TYPE_CHANNEL_JOIN_REQ 0x38     // PER: Channel-Join-Request
#define MCS_TYPE_CHANNEL_JOIN_CNF 0x3E     // PER: Channel-Join-Confirm
#define MCS_TYPE_SEND_DATA_REQ    0x64     // PER: Send-Data-Request
#define MCS_TYPE_SEND_DATA_IND    0x68     // PER: Send-Data-Indication

// ============================================================
// RDP PDU类型
// ============================================================
#define RDP_PDU_TYPE_DEMAND_ACTIVE  0x0001
#define RDP_PDU_TYPE_CONFIRM_ACTIVE 0x0003
#define RDP_PDU_TYPE_DEACTIVATE_ALL 0x0006
#define RDP_PDU_TYPE_DATA           0x0007
#define RDP_PDU_TYPE_SERVER_REDIR   0x000A

// RDP Data PDU类型
#define RDP_DATA_PDU_UPDATE         0x02
#define RDP_DATA_PDU_CONTROL        0x14
#define RDP_DATA_PDU_POINTER        0x1B
#define RDP_DATA_PDU_INPUT          0x1C
#define RDP_DATA_PDU_SYNCHRONIZE    0x1F
#define RDP_DATA_PDU_BITMAP_CACHE   0x24
#define RDP_DATA_PDU_FONT_LIST      0x27
#define RDP_DATA_PDU_FONT_MAP       0x28
#define RDP_DATA_PDU_SET_ERROR_INFO 0x2F
#define RDP_DATA_PDU_SAVE_SESSION   0x26

// ============================================================
// 解码器状态机
// ============================================================
typedef enum {
    RDP_STATE_TPKT_HEADER,         // 解析TPKT头部 (4字节)
    RDP_STATE_X224,                // 解析X.224 PDU
    RDP_STATE_MCS,                 // 解析MCS PDU
    RDP_STATE_RDP_PDU,             // 解析RDP PDU
    RDP_STATE_SKIP_PAYLOAD,        // 跳过当前TPKT剩余载荷
    RDP_STATE_COMPLETE,            // 解析完成
    RDP_STATE_ERROR                // 错误状态
} RdpState;

// ============================================================
// 数据结构
// ============================================================

// TPKT头部
typedef struct {
    uint8_t  version;
    uint16_t length;       // 包含TPKT头部的总长度
} RdpTpktHeader;

// X.224 连接请求/确认信息
typedef struct {
    uint8_t  pdu_type;     // X.224 PDU类型
    uint16_t dst_ref;      // 目标引用
    uint16_t src_ref;      // 源引用
    uint8_t  class_option; // 类和选项
    // RDP Negotiation
    bool     has_neg;
    uint8_t  neg_type;     // RDP_NEG_REQ / RDP_NEG_RSP
    uint32_t neg_protocols; // 请求/选择的安全协议
    char     cookie[256];  // 连接cookie (mstshash=xxx)
} RdpX224Info;

// MCS信息
typedef struct {
    uint8_t  pdu_type;     // MCS PDU类型 (PER编码的第一字节)
    uint16_t channel_id;   // 通道ID
    uint16_t user_id;      // 用户ID (Attach-User-Confirm)
    uint16_t initiator;    // 发起者ID
} RdpMcsInfo;

// RDP PDU信息
typedef struct {
    uint16_t pdu_type;     // PDU类型
    uint16_t pdu_source;   // PDU来源通道
    uint8_t  data_pdu_type; // Data PDU子类型
} RdpPduInfo;

// RDP连接阶段
typedef enum {
    RDP_PHASE_UNKNOWN,
    RDP_PHASE_CONNECTION_INITIATION,  // X.224 CR/CC
    RDP_PHASE_BASIC_SETTINGS,         // MCS Connect-Initial/Response
    RDP_PHASE_CHANNEL_CONNECTION,     // MCS Erect/Attach/Join
    RDP_PHASE_SECURITY_EXCHANGE,      // Security Exchange
    RDP_PHASE_CAPABILITY_EXCHANGE,    // Demand/Confirm Active
    RDP_PHASE_DATA_EXCHANGE           // 数据交换阶段
} RdpConnectionPhase;

// RDP解码器私有数据
typedef struct {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    // 状态机
    RdpState state;
    size_t offset;

    // 当前TPKT
    RdpTpktHeader current_tpkt;
    size_t tpkt_payload_start;  // TPKT载荷起始偏移

    // 解析结果
    RdpX224Info x224_info;
    RdpMcsInfo  mcs_info;
    RdpPduInfo  pdu_info;

    // 连接状态跟踪
    RdpConnectionPhase phase;
    uint16_t mcs_user_id;       // 已分配的MCS用户ID
    uint16_t io_channel_id;     // I/O通道ID

    // 统计信息
    uint32_t tpkt_count;
    uint32_t x224_count;
    uint32_t mcs_count;
    uint32_t pdu_count;
    uint32_t error_count;

    // 事务ID (自增序号)
    uint32_t txn_seq;
} RdpDecoderData;

// 状态处理函数类型
typedef bool (*RdpStateHandler)(RdpDecoderData* data);

// 状态机条目
typedef struct {
    RdpState state;
    RdpStateHandler handler;
} RdpStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif /* DECODER_RDP_H */
