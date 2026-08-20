#ifndef DECODER_POP3_H
#define DECODER_POP3_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// POP3解码器创建函数
Decoder* pop3_decoder_create(void);

// POP3端口
#define POP3_PORT  110
#define POP3S_PORT 995

// POP3响应状态
#define POP3_RESP_OK  "+OK"
#define POP3_RESP_ERR "-ERR"

// POP3命令
#define POP3_CMD_USER "USER"
#define POP3_CMD_PASS "PASS"
#define POP3_CMD_STAT "STAT"
#define POP3_CMD_LIST "LIST"
#define POP3_CMD_RETR "RETR"
#define POP3_CMD_DELE "DELE"
#define POP3_CMD_NOOP "NOOP"
#define POP3_CMD_RSET "RSET"
#define POP3_CMD_QUIT "QUIT"
#define POP3_CMD_TOP  "TOP"
#define POP3_CMD_UIDL "UIDL"
#define POP3_CMD_APOP "APOP"
#define POP3_CMD_CAPA "CAPA"

// POP3解码器状态
typedef enum {
    POP3_STATE_COMMAND,     // 等待命令或响应
    POP3_STATE_MULTILINE,   // 多行响应
    POP3_STATE_COMPLETE,    // 解析完成
    POP3_STATE_ERROR        // 错误状态
} Pop3State;

// POP3消息类型
typedef enum {
    POP3_MESSAGE_COMMAND,
    POP3_MESSAGE_RESPONSE,
    POP3_MESSAGE_UNKNOWN
} Pop3MessageType;

// POP3命令
typedef struct {
    char command[16];
    char argument[512];
} Pop3Command;

// POP3响应
typedef struct {
    bool is_ok;
    char message[1024];
    bool is_multiline;
} Pop3Response;

// POP3解码器私有数据
typedef struct {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    // 状态机状态
    Pop3State state;
    size_t line_start;

    // 消息类型
    Pop3MessageType message_type;

    // 当前解析的消息
    Pop3Command command;
    Pop3Response response;

    // 多行响应状态
    bool in_multiline;

    // 统计信息
    uint32_t command_count;
    uint32_t response_count;
    uint32_t error_count;
} Pop3DecoderData;

// 状态处理函数类型
typedef bool (*Pop3StateHandler)(Pop3DecoderData* data);

// 状态机条目
typedef struct {
    Pop3State state;
    Pop3StateHandler handler;
} Pop3StateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif /* DECODER_POP3_H */
