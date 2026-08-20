#ifndef DECODER_TFTP_H
#define DECODER_TFTP_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// TFTP解码器创建函数
Decoder* tftp_decoder_create(void);

// TFTP端口
#define TFTP_PORT 69

// TFTP操作码
#define TFTP_OPCODE_RRQ   1  // 读请求
#define TFTP_OPCODE_WRQ   2  // 写请求
#define TFTP_OPCODE_DATA  3  // 数据包
#define TFTP_OPCODE_ACK   4  // 确认
#define TFTP_OPCODE_ERROR 5  // 错误
#define TFTP_OPCODE_OACK  6  // 选项确认

// TFTP错误码
#define TFTP_ERR_NOT_DEFINED       0  // 未定义错误
#define TFTP_ERR_FILE_NOT_FOUND    1  // 文件未找到
#define TFTP_ERR_ACCESS_VIOLATION  2  // 访问违规
#define TFTP_ERR_DISK_FULL         3  // 磁盘已满
#define TFTP_ERR_ILLEGAL_OP        4  // 非法操作
#define TFTP_ERR_UNKNOWN_TID       5  // 未知传输ID
#define TFTP_ERR_FILE_EXISTS       6  // 文件已存在
#define TFTP_ERR_NO_SUCH_USER      7  // 无此用户
#define TFTP_ERR_OPTION_NEGOTIATION 8 // 选项协商失败

// TFTP传输模式
#define TFTP_MODE_NETASCII "netascii"
#define TFTP_MODE_OCTET    "octet"
#define TFTP_MODE_MAIL     "mail"

// TFTP默认数据块大小
#define TFTP_DEFAULT_BLKSIZE 512

// TFTP选项名称
#define TFTP_OPT_BLKSIZE    "blksize"     // 块大小
#define TFTP_OPT_TIMEOUT    "timeout"     // 超时时间
#define TFTP_OPT_TSIZE      "tsize"       // 传输大小
#define TFTP_OPT_WINDOWSIZE "windowsize"  // 窗口大小

// TFTP解码器状态
typedef enum {
    TFTP_STATE_OPCODE,       // 解析操作码
    TFTP_STATE_RRQ_WRQ,      // 解析读/写请求
    TFTP_STATE_DATA,         // 解析数据包
    TFTP_STATE_ACK,          // 解析确认包
    TFTP_STATE_ERROR,        // 解析错误包
    TFTP_STATE_OACK,         // 解析选项确认
    TFTP_STATE_COMPLETE,     // 解析完成
    TFTP_STATE_ERROR_STATE   // 错误状态
} TftpState;

// TFTP选项
typedef struct TftpOption {
    char* name;              // 选项名称
    char* value;             // 选项值
    struct TftpOption* next;
} TftpOption;

// TFTP读/写请求包
typedef struct {
    char* filename;          // 文件名
    char* mode;              // 传输模式
    TftpOption* options;     // 选项列表
} TftpRequestPacket;

// TFTP数据包
typedef struct {
    uint16_t block_num;      // 块编号
    uint8_t* data;           // 数据内容
    size_t data_len;         // 数据长度
} TftpDataPacket;

// TFTP确认包
typedef struct {
    uint16_t block_num;      // 块编号
} TftpAckPacket;

// TFTP错误包
typedef struct {
    uint16_t error_code;     // 错误码
    char* error_msg;         // 错误消息
} TftpErrorPacket;

// TFTP选项确认包
typedef struct {
    TftpOption* options;     // 选项列表
} TftpOackPacket;

// TFTP消息
typedef struct {
    uint16_t opcode;         // 操作码
    union {
        TftpRequestPacket request;
        TftpDataPacket data;
        TftpAckPacket ack;
        TftpErrorPacket error;
        TftpOackPacket oack;
    };
} TftpMessage;

// TFTP解码器私有数据
typedef struct {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    // 状态机状态
    TftpState state;
    size_t offset;

    // 当前解析的消息
    TftpMessage message;

    // 传输状态
    uint16_t current_block;      // 当前块编号
    size_t transfer_size;        // 传输总大小
    uint16_t negotiated_blksize; // 协商后的块大小

    // 统计信息
    uint32_t request_count;
    uint32_t data_count;
    uint32_t ack_count;
    uint32_t error_count;
} TftpDecoderData;

// 状态处理函数类型
typedef bool (*TftpStateHandler)(TftpDecoderData* data);

// 状态机条目
typedef struct {
    TftpState state;
    TftpStateHandler handler;
} TftpStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif /* DECODER_TFTP_H */
