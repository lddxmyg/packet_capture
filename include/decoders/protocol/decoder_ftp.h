#ifndef DECODER_FTP_H
#define DECODER_FTP_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// FTP解码器创建函数
Decoder* ftp_decoder_create(void);

// FTP端口
#define FTP_CONTROL_PORT 21
#define FTP_DATA_PORT    20

// FTP响应码
#define FTP_RESP_RESTART_MARKER       110
#define FTP_RESP_SERVICE_READY_SOON   120
#define FTP_RESP_DATA_CONN_OPEN       125
#define FTP_RESP_FILE_STATUS_OK       150
#define FTP_RESP_COMMAND_OK           200
#define FTP_RESP_COMMAND_NOT_IMPL     202
#define FTP_RESP_SYSTEM_STATUS        211
#define FTP_RESP_DIRECTORY_STATUS     212
#define FTP_RESP_FILE_STATUS          213
#define FTP_RESP_HELP_MESSAGE         214
#define FTP_RESP_SYSTEM_TYPE          215
#define FTP_RESP_SERVICE_READY        220
#define FTP_RESP_CLOSING_CONTROL      221
#define FTP_RESP_DATA_CONN_OPEN_OK    225
#define FTP_RESP_CLOSING_DATA         226
#define FTP_RESP_ENTERING_PASSIVE     227
#define FTP_RESP_USER_LOGGED_IN       230
#define FTP_RESP_FILE_ACTION_OK       250
#define FTP_RESP_PATHNAME_CREATED     257
#define FTP_RESP_NEED_PASSWORD        331
#define FTP_RESP_NEED_ACCOUNT         332
#define FTP_RESP_FILE_ACTION_PENDING  350
#define FTP_RESP_SERVICE_NOT_AVAIL    421
#define FTP_RESP_CANT_OPEN_DATA       425
#define FTP_RESP_CONNECTION_CLOSED    426
#define FTP_RESP_FILE_ACTION_ABORTED  450
#define FTP_RESP_LOCAL_ERROR          451
#define FTP_RESP_INSUFFICIENT_STORAGE 452
#define FTP_RESP_SYNTAX_ERROR         500
#define FTP_RESP_SYNTAX_ERROR_PARAM   501
#define FTP_RESP_COMMAND_NOT_IMPL_2   502
#define FTP_RESP_BAD_SEQUENCE         503
#define FTP_RESP_PARAM_NOT_IMPL       504
#define FTP_RESP_NOT_LOGGED_IN        530
#define FTP_RESP_NEED_ACCOUNT_STORE   532
#define FTP_RESP_FILE_UNAVAILABLE     550
#define FTP_RESP_PAGE_TYPE_UNKNOWN    551
#define FTP_RESP_EXCEEDED_STORAGE     552
#define FTP_RESP_BAD_FILENAME         553

// FTP命令
#define FTP_CMD_USER   "USER"
#define FTP_CMD_PASS   "PASS"
#define FTP_CMD_ACCT   "ACCT"
#define FTP_CMD_CWD    "CWD"
#define FTP_CMD_CDUP   "CDUP"
#define FTP_CMD_SMNT   "SMNT"
#define FTP_CMD_QUIT   "QUIT"
#define FTP_CMD_REIN   "REIN"
#define FTP_CMD_PORT   "PORT"
#define FTP_CMD_PASV   "PASV"
#define FTP_CMD_TYPE   "TYPE"
#define FTP_CMD_STRU   "STRU"
#define FTP_CMD_MODE   "MODE"
#define FTP_CMD_RETR   "RETR"
#define FTP_CMD_STOR   "STOR"
#define FTP_CMD_STOU   "STOU"
#define FTP_CMD_APPE   "APPE"
#define FTP_CMD_ALLO   "ALLO"
#define FTP_CMD_REST   "REST"
#define FTP_CMD_RNFR   "RNFR"
#define FTP_CMD_RNTO   "RNTO"
#define FTP_CMD_ABOR   "ABOR"
#define FTP_CMD_DELE   "DELE"
#define FTP_CMD_RMD    "RMD"
#define FTP_CMD_MKD    "MKD"
#define FTP_CMD_PWD    "PWD"
#define FTP_CMD_LIST   "LIST"
#define FTP_CMD_NLST   "NLST"
#define FTP_CMD_SITE   "SITE"
#define FTP_CMD_SYST   "SYST"
#define FTP_CMD_STAT   "STAT"
#define FTP_CMD_HELP   "HELP"
#define FTP_CMD_NOOP   "NOOP"

// FTP解码器状态
typedef enum {
    FTP_STATE_COMMAND,     // 等待命令或响应
    FTP_STATE_MULTILINE,   // 多行响应
    FTP_STATE_COMPLETE,    // 解析完成
    FTP_STATE_ERROR        // 错误状态
} FtpState;

// FTP消息类型
typedef enum {
    FTP_MESSAGE_COMMAND,
    FTP_MESSAGE_RESPONSE,
    FTP_MESSAGE_UNKNOWN
} FtpMessageType;

// FTP命令
typedef struct {
    char command[16];
    char argument[512];
} FtpCommand;

// FTP响应
typedef struct {
    int code;
    char message[1024];
    bool is_multiline;
} FtpResponse;

// FTP解码器私有数据
typedef struct {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    // 状态机状态
    FtpState state;
    size_t line_start;

    // 消息类型
    FtpMessageType message_type;

    // 当前解析的消息
    FtpCommand command;
    FtpResponse response;

    // 多行响应状态
    int multiline_code;

    // 统计信息
    uint32_t command_count;
    uint32_t response_count;
    uint32_t error_count;
} FtpDecoderData;

// 状态处理函数类型
typedef bool (*FtpStateHandler)(FtpDecoderData* data);

// 状态机条目
typedef struct {
    FtpState state;
    FtpStateHandler handler;
} FtpStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif /* DECODER_FTP_H */
