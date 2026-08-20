#ifndef DECODER_TLS_H
#define DECODER_TLS_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// TLS解码器创建函数
Decoder* tls_decoder_create(void);

// TLS端口
#define TLS_PORT_HTTPS 443

// TLS协议版本
#define TLS_VERSION_SSL30 0x0300  // SSL 3.0
#define TLS_VERSION_TLS10 0x0301  // TLS 1.0
#define TLS_VERSION_TLS11 0x0302  // TLS 1.1
#define TLS_VERSION_TLS12 0x0303  // TLS 1.2
#define TLS_VERSION_TLS13 0x0304  // TLS 1.3

// TLS记录内容类型
#define TLS_CONTENT_CHANGE_CIPHER_SPEC 20  // 密码规格变更
#define TLS_CONTENT_ALERT              21  // 警报
#define TLS_CONTENT_HANDSHAKE          22  // 握手
#define TLS_CONTENT_APPLICATION_DATA   23  // 应用数据

// TLS握手消息类型
#define TLS_HANDSHAKE_HELLO_REQUEST       0   // 问候请求
#define TLS_HANDSHAKE_CLIENT_HELLO        1   // 客户端问候
#define TLS_HANDSHAKE_SERVER_HELLO        2   // 服务端问候
#define TLS_HANDSHAKE_NEW_SESSION_TICKET  4   // 新会话票据
#define TLS_HANDSHAKE_ENCRYPTED_EXTENSIONS 8  // 加密扩展
#define TLS_HANDSHAKE_CERTIFICATE         11  // 证书
#define TLS_HANDSHAKE_SERVER_KEY_EXCHANGE  12  // 服务端密钥交换
#define TLS_HANDSHAKE_CERTIFICATE_REQUEST  13  // 证书请求
#define TLS_HANDSHAKE_SERVER_HELLO_DONE   14  // 服务端问候完成
#define TLS_HANDSHAKE_CERTIFICATE_VERIFY  15  // 证书验证
#define TLS_HANDSHAKE_CLIENT_KEY_EXCHANGE 16  // 客户端密钥交换
#define TLS_HANDSHAKE_FINISHED            20  // 握手完成

// TLS警报级别
#define TLS_ALERT_LEVEL_WARNING 1  // 警告
#define TLS_ALERT_LEVEL_FATAL   2  // 致命

// TLS警报描述
#define TLS_ALERT_CLOSE_NOTIFY            0   // 关闭通知
#define TLS_ALERT_UNEXPECTED_MESSAGE      10  // 意外消息
#define TLS_ALERT_BAD_RECORD_MAC          20  // 记录MAC错误
#define TLS_ALERT_DECRYPTION_FAILED       21  // 解密失败
#define TLS_ALERT_RECORD_OVERFLOW         22  // 记录溢出
#define TLS_ALERT_DECOMPRESSION_FAILURE   30  // 解压失败
#define TLS_ALERT_HANDSHAKE_FAILURE       40  // 握手失败
#define TLS_ALERT_BAD_CERTIFICATE         42  // 证书错误
#define TLS_ALERT_UNSUPPORTED_CERTIFICATE 43  // 不支持的证书
#define TLS_ALERT_CERTIFICATE_REVOKED     44  // 证书已吊销
#define TLS_ALERT_CERTIFICATE_EXPIRED     45  // 证书已过期
#define TLS_ALERT_CERTIFICATE_UNKNOWN     46  // 未知证书
#define TLS_ALERT_ILLEGAL_PARAMETER       47  // 非法参数
#define TLS_ALERT_UNKNOWN_CA              48  // 未知CA
#define TLS_ALERT_ACCESS_DENIED           49  // 访问被拒绝
#define TLS_ALERT_DECODE_ERROR            50  // 解码错误
#define TLS_ALERT_DECRYPT_ERROR           51  // 解密错误
#define TLS_ALERT_PROTOCOL_VERSION        70  // 协议版本错误
#define TLS_ALERT_INSUFFICIENT_SECURITY   71  // 安全性不足
#define TLS_ALERT_INTERNAL_ERROR          80  // 内部错误
#define TLS_ALERT_NO_RENEGOTIATION        100 // 拒绝重协商

// TLS记录头部长度
#define TLS_RECORD_HEADER_LEN 5

// TLS解码器状态
typedef enum {
    TLS_STATE_RECORD_HEADER,       // 解析记录头部
    TLS_STATE_RECORD_DATA,         // 解析记录数据
    TLS_STATE_HANDSHAKE,           // 解析握手消息
    TLS_STATE_CHANGE_CIPHER_SPEC,  // 解析密码规格变更
    TLS_STATE_ALERT,               // 解析警报消息
    TLS_STATE_APPLICATION_DATA,    // 解析应用数据
    TLS_STATE_COMPLETE,            // 解析完成
    TLS_STATE_ERROR                // 错误状态
} TlsState;

// TLS记录头部结构 (5字节)
typedef struct {
    uint8_t  content_type;  // 内容类型
    uint16_t version;       // 协议版本
    uint16_t length;        // 载荷长度
} TlsRecordHeader;

// TLS握手头部结构
typedef struct {
    uint8_t  msg_type;      // 握手消息类型
    uint32_t length;        // 消息长度 (实际为24位)
} TlsHandshakeHeader;

// TLS ClientHello结构 (简化)
typedef struct {
    uint16_t version;              // 客户端支持的最高版本
    uint8_t  random[32];           // 随机数
    uint8_t  session_id_len;       // 会话ID长度
    uint8_t* session_id;           // 会话ID
    uint16_t cipher_suites_len;    // 密码套件列表长度
    uint16_t* cipher_suites;       // 密码套件列表
    uint8_t  compression_len;      // 压缩方法列表长度
    uint8_t* compression_methods;  // 压缩方法列表
    uint16_t extensions_len;       // 扩展长度
    uint8_t* extensions;           // 扩展数据
} TlsClientHello;

// TLS ServerHello结构 (简化)
typedef struct {
    uint16_t version;              // 服务端选择的版本
    uint8_t  random[32];           // 随机数
    uint8_t  session_id_len;       // 会话ID长度
    uint8_t* session_id;           // 会话ID
    uint16_t cipher_suite;         // 选择的密码套件
    uint8_t  compression_method;   // 选择的压缩方法
    uint16_t extensions_len;       // 扩展长度
    uint8_t* extensions;           // 扩展数据
} TlsServerHello;

// TLS解码器私有数据
typedef struct {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    // 状态机状态
    TlsState state;
    size_t offset;

    // 当前记录头部
    TlsRecordHeader current_record;

    // 当前握手头部
    TlsHandshakeHeader current_handshake;

    // 已解析的ClientHello
    TlsClientHello client_hello;

    // 已解析的ServerHello
    TlsServerHello server_hello;

    // 统计信息
    uint32_t record_count;
    uint32_t handshake_count;
    uint32_t alert_count;
    uint32_t error_count;
} TlsDecoderData;

// 状态处理函数类型
typedef bool (*TlsStateHandler)(TlsDecoderData* data);

// 状态机条目
typedef struct {
    TlsState state;
    TlsStateHandler handler;
} TlsStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif /* DECODER_TLS_H */
