#ifndef DECODER_DHCP_H
#define DECODER_DHCP_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// DHCP解码器创建函数
Decoder* dhcp_decoder_create(void);

// DHCP端口
#define DHCP_PORT_SERVER 67  // 服务器端口
#define DHCP_PORT_CLIENT 68  // 客户端端口

// DHCP消息类型 (选项53的值)
#define DHCP_MSG_DISCOVER 1  // 发现
#define DHCP_MSG_OFFER    2  // 提供
#define DHCP_MSG_REQUEST  3  // 请求
#define DHCP_MSG_DECLINE  4  // 拒绝
#define DHCP_MSG_ACK      5  // 确认
#define DHCP_MSG_NAK      6  // 否认
#define DHCP_MSG_RELEASE  7  // 释放
#define DHCP_MSG_INFORM   8  // 通知

// DHCP操作码
#define DHCP_OP_BOOTREQUEST 1  // 引导请求
#define DHCP_OP_BOOTREPLY   2  // 引导应答

// DHCP硬件类型
#define DHCP_HTYPE_ETHERNET 1  // 以太网

// DHCP魔术饼干
#define DHCP_MAGIC_COOKIE 0x63825363

// DHCP选项类型
#define DHCP_OPT_PAD            0    // 填充
#define DHCP_OPT_SUBNET_MASK    1    // 子网掩码
#define DHCP_OPT_ROUTER         3    // 路由器
#define DHCP_OPT_DNS_SERVER     6    // DNS服务器
#define DHCP_OPT_DOMAIN_NAME    15   // 域名
#define DHCP_OPT_REQUESTED_IP   50   // 请求的IP地址
#define DHCP_OPT_LEASE_TIME     51   // 租约时间
#define DHCP_OPT_MSG_TYPE       53   // 消息类型
#define DHCP_OPT_SERVER_ID      54   // 服务器标识
#define DHCP_OPT_PARAM_LIST     55   // 参数请求列表
#define DHCP_OPT_END            255  // 结束

// DHCP固定头部长度
#define DHCP_HEADER_SIZE 236

// DHCP解码器状态
typedef enum {
    DHCP_STATE_HEADER,    // 解析DHCP头部
    DHCP_STATE_OPTIONS,   // 解析选项部分
    DHCP_STATE_COMPLETE,  // 解析完成
    DHCP_STATE_ERROR      // 错误状态
} DhcpState;

// DHCP头部结构 (236字节固定部分)
typedef struct {
    uint8_t  op;           // 操作码
    uint8_t  htype;        // 硬件类型
    uint8_t  hlen;         // 硬件地址长度
    uint8_t  hops;         // 跳数
    uint32_t xid;          // 事务ID
    uint16_t secs;         // 已用秒数
    uint16_t flags;        // 标志位
    uint32_t ciaddr;       // 客户端IP地址
    uint32_t yiaddr;       // 你的(客户端)IP地址
    uint32_t siaddr;       // 下一服务器IP地址
    uint32_t giaddr;       // 中继代理IP地址
    uint8_t  chaddr[16];   // 客户端硬件地址
    uint8_t  sname[64];    // 服务器主机名
    uint8_t  file[128];    // 引导文件名
    uint32_t magic_cookie; // 魔术饼干
} DhcpHeader;

// DHCP选项结构
typedef struct DhcpOption {
    uint8_t code;          // 选项代码
    uint8_t length;        // 选项长度
    uint8_t* data;         // 选项数据
    struct DhcpOption* next;
} DhcpOption;

// DHCP消息
typedef struct {
    DhcpHeader header;
    DhcpOption* options;
} DhcpMessage;

// DHCP解码器私有数据
typedef struct {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    // 状态机状态
    DhcpState state;
    size_t offset;

    // 当前解析的消息
    DhcpMessage message;

    // 解析到的消息类型
    uint8_t msg_type;

    // 统计信息
    uint32_t discover_count;
    uint32_t offer_count;
    uint32_t request_count;
    uint32_t ack_count;
    uint32_t nak_count;
    uint32_t error_count;
} DhcpDecoderData;

// 状态处理函数类型
typedef bool (*DhcpStateHandler)(DhcpDecoderData* data);

// 状态机条目
typedef struct {
    DhcpState state;
    DhcpStateHandler handler;
} DhcpStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif /* DECODER_DHCP_H */
