#ifndef DECODER_IMAP_H
#define DECODER_IMAP_H

#include "decoder.h"
#include "mime_attachment.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// IMAP解码器创建函数
Decoder* imap_decoder_create(void);

// IMAP端口
#define IMAP_PORT  143
#define IMAPS_PORT 993

// IMAP命令字符串
#define IMAP_CMD_CAPABILITY   "CAPABILITY"
#define IMAP_CMD_NOOP         "NOOP"
#define IMAP_CMD_LOGOUT       "LOGOUT"
#define IMAP_CMD_STARTTLS     "STARTTLS"
#define IMAP_CMD_AUTHENTICATE "AUTHENTICATE"
#define IMAP_CMD_LOGIN        "LOGIN"
#define IMAP_CMD_SELECT       "SELECT"
#define IMAP_CMD_EXAMINE      "EXAMINE"
#define IMAP_CMD_CREATE       "CREATE"
#define IMAP_CMD_DELETE       "DELETE"
#define IMAP_CMD_RENAME       "RENAME"
#define IMAP_CMD_SUBSCRIBE    "SUBSCRIBE"
#define IMAP_CMD_UNSUBSCRIBE  "UNSUBSCRIBE"
#define IMAP_CMD_LIST         "LIST"
#define IMAP_CMD_LSUB         "LSUB"
#define IMAP_CMD_STATUS       "STATUS"
#define IMAP_CMD_APPEND       "APPEND"
#define IMAP_CMD_CHECK        "CHECK"
#define IMAP_CMD_CLOSE        "CLOSE"
#define IMAP_CMD_EXPUNGE      "EXPUNGE"
#define IMAP_CMD_SEARCH       "SEARCH"
#define IMAP_CMD_FETCH        "FETCH"
#define IMAP_CMD_STORE        "STORE"
#define IMAP_CMD_COPY         "COPY"
#define IMAP_CMD_UID          "UID"

// IMAP响应状态
#define IMAP_RESP_OK      "OK"
#define IMAP_RESP_NO      "NO"
#define IMAP_RESP_BAD     "BAD"
#define IMAP_RESP_PREAUTH "PREAUTH"
#define IMAP_RESP_BYE     "BYE"

// IMAP解码器状态
typedef enum {
    IMAP_STATE_COMMAND,     // 等待命令
    IMAP_STATE_RESPONSE,    // 等待响应
    IMAP_STATE_LITERAL,     // 字面量数据传输
    IMAP_STATE_COMPLETE,    // 解析完成
    IMAP_STATE_ERROR        // 错误状态
} ImapState;

// IMAP消息类型
typedef enum {
    IMAP_MESSAGE_COMMAND,
    IMAP_MESSAGE_TAGGED_RESPONSE,
    IMAP_MESSAGE_UNTAGGED_RESPONSE,
    IMAP_MESSAGE_CONTINUATION,
    IMAP_MESSAGE_UNKNOWN
} ImapMessageType;

// IMAP命令
typedef struct {
    char tag[32];
    char command[16];
    char argument[512];
} ImapCommand;

// IMAP响应
typedef struct {
    char tag[32];
    char status[16];
    char message[1024];
    bool is_untagged;
} ImapResponse;

// IMAP解码器私有数据
typedef struct {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    // 状态机状态
    ImapState state;
    size_t line_start;

    // 消息类型
    ImapMessageType message_type;

    // 当前解析的消息
    ImapCommand command;
    ImapResponse response;

    // 字面量状态
    bool in_literal;
    size_t literal_remaining;
    size_t literal_total;       // 字面量总大小
    uint8_t* literal_data;      // 字面量数据缓存
    size_t literal_data_size;   // 已收集的字面量数据大小

    // 统计信息
    uint32_t command_count;
    uint32_t response_count;
    uint32_t error_count;
    uint32_t fetch_count;       // FETCH邮件计数

    // MIME附件
    MimeContext mime_ctx;
} ImapDecoderData;

// 状态处理函数类型
typedef bool (*ImapStateHandler)(ImapDecoderData* data);

// 状态机条目
typedef struct {
    ImapState state;
    ImapStateHandler handler;
} ImapStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif /* DECODER_IMAP_H */
