#ifndef DECODER_SMTP_H
#define DECODER_SMTP_H

#include "decoder.h"
#include "mime_attachment.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// SMTP解码器创建函数
Decoder* smtp_decoder_create(void);

// SMTP端口
#define SMTP_PORT      25
#define SMTPS_PORT     465
#define SMTP_SUBMIT    587

// SMTP响应码
#define SMTP_RESP_SYSTEM_STATUS       211
#define SMTP_RESP_HELP_MESSAGE        214
#define SMTP_RESP_SERVICE_READY       220
#define SMTP_RESP_CLOSING             221
#define SMTP_RESP_AUTH_SUCCESS        235
#define SMTP_RESP_OK                  250
#define SMTP_RESP_USER_NOT_LOCAL      251
#define SMTP_RESP_CANNOT_VRFY         252
#define SMTP_RESP_AUTH_CONTINUE       334
#define SMTP_RESP_START_MAIL_INPUT    354
#define SMTP_RESP_SERVICE_NOT_AVAIL   421
#define SMTP_RESP_MAILBOX_UNAVAIL     450
#define SMTP_RESP_LOCAL_ERROR         451
#define SMTP_RESP_INSUFFICIENT_STORAGE 452
#define SMTP_RESP_UNABLE_TO_ACCEPT    455
#define SMTP_RESP_SYNTAX_ERROR        500
#define SMTP_RESP_SYNTAX_ERROR_PARAM  501
#define SMTP_RESP_COMMAND_NOT_IMPL    502
#define SMTP_RESP_BAD_SEQUENCE        503
#define SMTP_RESP_PARAM_NOT_IMPL      504
#define SMTP_RESP_AUTH_REQUIRED       530
#define SMTP_RESP_AUTH_FAILED         535
#define SMTP_RESP_MAILBOX_UNAVAIL_2   550
#define SMTP_RESP_USER_NOT_LOCAL_2    551
#define SMTP_RESP_EXCEEDED_STORAGE    552
#define SMTP_RESP_MAILBOX_NAME_INVALID 553
#define SMTP_RESP_TRANSACTION_FAILED  554

// SMTP命令
#define SMTP_CMD_HELO   "HELO"
#define SMTP_CMD_EHLO   "EHLO"
#define SMTP_CMD_MAIL   "MAIL"
#define SMTP_CMD_RCPT   "RCPT"
#define SMTP_CMD_DATA   "DATA"
#define SMTP_CMD_RSET   "RSET"
#define SMTP_CMD_VRFY   "VRFY"
#define SMTP_CMD_EXPN   "EXPN"
#define SMTP_CMD_HELP   "HELP"
#define SMTP_CMD_NOOP   "NOOP"
#define SMTP_CMD_QUIT   "QUIT"
#define SMTP_CMD_AUTH   "AUTH"
#define SMTP_CMD_STARTTLS "STARTTLS"

// SMTP解码器状态
typedef enum {
    SMTP_STATE_COMMAND,     // 等待命令或响应
    SMTP_STATE_DATA,        // DATA命令后的邮件内容
    SMTP_STATE_MULTILINE,   // 多行响应
    SMTP_STATE_COMPLETE,    // 解析完成
    SMTP_STATE_ERROR        // 错误状态
} SmtpState;

// SMTP消息类型
typedef enum {
    SMTP_MESSAGE_COMMAND,
    SMTP_MESSAGE_RESPONSE,
    SMTP_MESSAGE_DATA,
    SMTP_MESSAGE_UNKNOWN
} SmtpMessageType;

// SMTP命令
typedef struct {
    char command[16];
    char argument[512];
} SmtpCommand;

// SMTP响应
typedef struct {
    int code;
    char message[1024];
    bool is_multiline;
} SmtpResponse;

// SMTP解码器私有数据
typedef struct {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    // 状态机状态
    SmtpState state;
    size_t line_start;

    // 消息类型
    SmtpMessageType message_type;

    // 当前解析的消息
    SmtpCommand command;
    SmtpResponse response;

    // DATA状态
    bool in_data_mode;
    size_t data_start;

    // 多行响应状态
    int multiline_code;

    // 统计信息
    uint32_t command_count;
    uint32_t response_count;
    uint32_t mail_count;
    uint32_t error_count;

    // MIME附件
    MimeContext mime_ctx;
} SmtpDecoderData;

// 状态处理函数类型
typedef bool (*SmtpStateHandler)(SmtpDecoderData* data);

// 状态机条目
typedef struct {
    SmtpState state;
    SmtpStateHandler handler;
} SmtpStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif /* DECODER_SMTP_H */
