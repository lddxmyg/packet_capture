#ifndef DECODER_SSH_H
#define DECODER_SSH_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// SSH解码器创建函数
Decoder* ssh_decoder_create(void);

// SSH端口
#define SSH_PORT 22

// SSH协议版本
#define SSH_VERSION_1X  "SSH-1"    // SSH-1.x协议
#define SSH_VERSION_20  "SSH-2.0"  // SSH-2.0协议

// SSH消息类型 - 传输层通用消息 (1-19)
#define SSH_MSG_DISCONNECT     1   // 断开连接
#define SSH_MSG_IGNORE         2   // 忽略消息
#define SSH_MSG_UNIMPLEMENTED  3   // 未实现消息
#define SSH_MSG_DEBUG          4   // 调试消息
#define SSH_MSG_SERVICE_REQUEST 5  // 服务请求
#define SSH_MSG_SERVICE_ACCEPT  6  // 服务接受

// SSH消息类型 - 密钥交换消息 (20-29)
#define SSH_MSG_KEXINIT    20  // 密钥交换初始化
#define SSH_MSG_NEWKEYS    21  // 新密钥生效

// SSH消息类型 - Diffie-Hellman密钥交换 (30-49)
#define SSH_MSG_KEXDH_INIT   30  // DH密钥交换初始化
#define SSH_MSG_KEXDH_REPLY  31  // DH密钥交换应答

// SSH消息类型 - 用户认证消息 (50-59)
#define SSH_MSG_USERAUTH_REQUEST  50  // 用户认证请求
#define SSH_MSG_USERAUTH_FAILURE  51  // 用户认证失败
#define SSH_MSG_USERAUTH_SUCCESS  52  // 用户认证成功
#define SSH_MSG_USERAUTH_BANNER   53  // 用户认证横幅

// SSH消息类型 - 通道消息 (90-127)
#define SSH_MSG_CHANNEL_OPEN              90  // 通道打开请求
#define SSH_MSG_CHANNEL_OPEN_CONFIRMATION 91  // 通道打开确认
#define SSH_MSG_CHANNEL_OPEN_FAILURE      92  // 通道打开失败
#define SSH_MSG_CHANNEL_DATA              94  // 通道数据
#define SSH_MSG_CHANNEL_EOF               96  // 通道结束
#define SSH_MSG_CHANNEL_CLOSE             97  // 通道关闭

// SSH断开连接原因码
#define SSH_DISCONNECT_HOST_NOT_ALLOWED       1   // 主机不被允许
#define SSH_DISCONNECT_PROTOCOL_ERROR         2   // 协议错误
#define SSH_DISCONNECT_KEY_EXCHANGE_FAILED    3   // 密钥交换失败
#define SSH_DISCONNECT_RESERVED               4   // 保留
#define SSH_DISCONNECT_MAC_ERROR              5   // MAC校验错误
#define SSH_DISCONNECT_COMPRESSION_ERROR      6   // 压缩错误
#define SSH_DISCONNECT_SERVICE_NOT_AVAILABLE  7   // 服务不可用
#define SSH_DISCONNECT_PROTOCOL_VERSION       8   // 协议版本不支持
#define SSH_DISCONNECT_HOST_KEY_NOT_VERIFIABLE 9  // 主机密钥不可验证
#define SSH_DISCONNECT_CONNECTION_LOST        10  // 连接丢失
#define SSH_DISCONNECT_BY_APPLICATION         11  // 应用程序断开
#define SSH_DISCONNECT_TOO_MANY_CONNECTIONS   12  // 连接过多
#define SSH_DISCONNECT_AUTH_CANCELLED         13  // 认证取消
#define SSH_DISCONNECT_NO_MORE_AUTH_METHODS   14  // 无更多认证方法
#define SSH_DISCONNECT_ILLEGAL_USER_NAME      15  // 非法用户名

// SSH版本交换最大长度
#define SSH_VERSION_MAX_LEN 255

// SSH二进制包头部长度 (packet_length + padding_length)
#define SSH_PACKET_HEADER_LEN 5

// SSH解码器状态
typedef enum {
    SSH_STATE_VERSION,   // 版本交换阶段
    SSH_STATE_KEXINIT,   // 密钥交换初始化阶段
    SSH_STATE_KEX,       // 密钥交换阶段
    SSH_STATE_NEWKEYS,   // 新密钥生效阶段
    SSH_STATE_AUTH,      // 用户认证阶段
    SSH_STATE_CHANNEL,   // 通道管理阶段
    SSH_STATE_DATA,      // 数据传输阶段
    SSH_STATE_COMPLETE,  // 解析完成
    SSH_STATE_ERROR      // 错误状态
} SshState;

// SSH版本信息结构
typedef struct {
    char version_string[SSH_VERSION_MAX_LEN + 1];  // 完整版本字符串
    char proto_version[16];   // 协议版本 (如 "2.0")
    char software_version[128]; // 软件版本标识
    char comments[128];       // 可选注释
} SshVersionInfo;

// SSH二进制包头部结构 (5字节)
typedef struct {
    uint32_t packet_length;   // 包长度 (不含自身和MAC)
    uint8_t  padding_length;  // 填充长度
} SshPacketHeader;

// SSH密钥交换初始化数据 (简化)
typedef struct {
    uint8_t  cookie[16];                // 随机cookie
    char*    kex_algorithms;            // 密钥交换算法列表
    char*    server_host_key_algorithms; // 服务端主机密钥算法列表
    char*    encryption_client_to_server; // 客户端到服务端加密算法
    char*    encryption_server_to_client; // 服务端到客户端加密算法
    char*    mac_client_to_server;       // 客户端到服务端MAC算法
    char*    mac_server_to_client;       // 服务端到客户端MAC算法
    char*    compression_client_to_server; // 客户端到服务端压缩算法
    char*    compression_server_to_client; // 服务端到客户端压缩算法
    bool     first_kex_packet_follows;   // 是否紧跟首个密钥交换包
} SshKexInit;

// SSH解码器私有数据
typedef struct {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    // 状态机状态
    SshState state;
    size_t offset;

    // 版本信息
    SshVersionInfo client_version;   // 客户端版本信息
    SshVersionInfo server_version;   // 服务端版本信息

    // 当前包头部
    SshPacketHeader current_packet;

    // 密钥交换初始化数据
    SshKexInit client_kexinit;       // 客户端密钥交换初始化
    SshKexInit server_kexinit;       // 服务端密钥交换初始化

    // 统计信息
    uint32_t packet_count;           // 包计数
    uint32_t channel_count;          // 通道计数
    uint32_t auth_attempt_count;     // 认证尝试次数
    uint32_t error_count;            // 错误计数
} SshDecoderData;

// 状态处理函数类型
typedef bool (*SshStateHandler)(SshDecoderData* data);

// 状态机条目
typedef struct {
    SshState state;
    SshStateHandler handler;
} SshStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif /* DECODER_SSH_H */
