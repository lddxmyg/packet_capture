#include "decoders/protocol/decoder_pop3.h"
#include "decoder_internal.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>

// 前向声明
static bool pop3_init(Decoder* decoder);
static void pop3_reset(Decoder* decoder);
static size_t pop3_decode(Decoder* decoder, const uint8_t* data, size_t len,
                          bool is_final, uint8_t* out, size_t out_size);
static const char* pop3_get_protocol(Decoder* decoder);

// 状态处理函数
static bool handle_command(Pop3DecoderData* data);
static bool handle_multiline(Pop3DecoderData* data);
static bool handle_complete(Pop3DecoderData* data);
static bool handle_error(Pop3DecoderData* data);

// 辅助函数
static char* find_line_end(const uint8_t* buffer, size_t size, size_t start, size_t* line_len);
static void parse_command(Pop3DecoderData* data, const char* line);
static void parse_response(Pop3DecoderData* data, const char* line);

// 状态机映射表
static const Pop3StateMachineEntry g_state_machine[] = {
    {POP3_STATE_COMMAND, handle_command},
    {POP3_STATE_MULTILINE, handle_multiline},
    {POP3_STATE_COMPLETE, handle_complete},
    {POP3_STATE_ERROR, handle_error},
};

// 创建POP3解码器
Decoder* pop3_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_POP3_DECODER);
    if (!decoder) return NULL;

    Pop3DecoderData* data = (Pop3DecoderData*)DEC_MALLOC_CAT(sizeof(Pop3DecoderData), MEM_CATEGORY_POP3_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(decoder, 0, sizeof(Decoder));
    memset(data, 0, sizeof(Pop3DecoderData));
    strncpy(data->protocol, "pop3", sizeof(data->protocol) - 1);

    decoder->private_data = data;
    decoder->init = pop3_init;
    decoder->reset = pop3_reset;
    decoder->decode = pop3_decode;
    decoder->get_protocol = pop3_get_protocol;

    decoder->mem_category = MEM_CATEGORY_POP3_DECODER;
    return decoder;
}

static bool pop3_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;

    Pop3DecoderData* data = (Pop3DecoderData*)decoder->private_data;
    data->buffer_capacity = 8192;
    data->buffer = (uint8_t*)DEC_MALLOC(decoder, data->buffer_capacity);
    if (!data->buffer) return false;

    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = POP3_STATE_COMMAND;
    data->line_start = 0;
    data->message_type = POP3_MESSAGE_UNKNOWN;
    data->in_multiline = false;

    data->command_count = 0;
    data->response_count = 0;
    data->error_count = 0;

    LANG_PRINT("POP3 decoder initialized", "POP3解码器已初始化");
    return true;
}

static void pop3_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;

    Pop3DecoderData* data = (Pop3DecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->state = POP3_STATE_COMMAND;
    data->line_start = 0;
    data->message_type = POP3_MESSAGE_UNKNOWN;
    data->in_multiline = false;

    memset(&data->command, 0, sizeof(Pop3Command));
    memset(&data->response, 0, sizeof(Pop3Response));

    LANG_PRINT("POP3 decoder reset", "POP3解码器已重置");
}

static const char* pop3_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "unknown";
    Pop3DecoderData* data = (Pop3DecoderData*)decoder->private_data;
    return data->protocol;
}

static size_t pop3_decode(Decoder* decoder, const uint8_t* input, size_t len,
                          bool is_final, uint8_t* out, size_t out_size) {
    if (!decoder || !decoder->private_data || !input) return 0;

    Pop3DecoderData* data = (Pop3DecoderData*)decoder->private_data;

    // 追加数据到缓冲区
    if (data->buffer_size + len > data->buffer_capacity) {
        size_t new_capacity = data->buffer_capacity * 2;
        while (new_capacity < data->buffer_size + len) {
            new_capacity *= 2;
        }
        uint8_t* new_buffer = (uint8_t*)DEC_REALLOC(decoder, data->buffer, new_capacity);
        if (!new_buffer) {
            data->state = POP3_STATE_ERROR;
            return 0;
        }
        data->buffer = new_buffer;
        data->buffer_capacity = new_capacity;
    }

    memcpy(data->buffer + data->buffer_size, input, len);
    data->buffer_size += len;
    data->total_bytes += len;

    // 状态机处理
    bool continue_processing = true;
    while (continue_processing && data->state != POP3_STATE_COMPLETE && data->state != POP3_STATE_ERROR) {
        Pop3StateHandler handler = NULL;
        for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
            if (g_state_machine[i].state == data->state) {
                handler = g_state_machine[i].handler;
                break;
            }
        }

        if (handler) {
            continue_processing = handler(data);
        } else {
            data->state = POP3_STATE_ERROR;
            break;
        }
    }

    // 如果解析完成，准备处理下一条消息
    if (data->state == POP3_STATE_COMPLETE) {
        // 移除已处理的数据
        if (data->line_start < data->buffer_size) {
            memmove(data->buffer, data->buffer + data->line_start,
                   data->buffer_size - data->line_start);
            data->buffer_size -= data->line_start;
        } else {
            data->buffer_size = 0;
        }
        data->line_start = 0;
        data->state = POP3_STATE_COMMAND;
    }

    return 0;
}

// 查找行结束符
static char* find_line_end(const uint8_t* buffer, size_t size, size_t start, size_t* line_len) {
    for (size_t i = start; i < size - 1; i++) {
        if (buffer[i] == '\r' && buffer[i + 1] == '\n') {
            *line_len = i - start;
            return (char*)(buffer + start);
        }
    }
    return NULL;
}

// 解析POP3命令
static void parse_command(Pop3DecoderData* data, const char* line) {
    char cmd[16] = {0};
    char arg[512] = {0};

    // 提取命令和参数
    const char* space = strchr(line, ' ');
    if (space) {
        size_t cmd_len = space - line;
        if (cmd_len >= sizeof(cmd)) cmd_len = sizeof(cmd) - 1;
        strncpy(cmd, line, cmd_len);

        // 跳过空格
        space++;
        strncpy(arg, space, sizeof(arg) - 1);
    } else {
        strncpy(cmd, line, sizeof(cmd) - 1);
    }

    // 转换为大写
    for (char* p = cmd; *p; p++) {
        *p = toupper(*p);
    }

    strncpy(data->command.command, cmd, sizeof(data->command.command) - 1);
    strncpy(data->command.argument, arg, sizeof(data->command.argument) - 1);

    data->message_type = POP3_MESSAGE_COMMAND;
    data->command_count++;

    LANG_PRINT("POP3 Command", "POP3命令");
}

// 检查命令是否触发多行响应
static bool is_multiline_command(const char* cmd, const char* arg) {
    // LIST无参数、RETR、TOP、UIDL无参数、CAPA 触发多行响应
    if (strcmp(cmd, POP3_CMD_RETR) == 0) return true;
    if (strcmp(cmd, POP3_CMD_TOP) == 0) return true;
    if (strcmp(cmd, POP3_CMD_CAPA) == 0) return true;
    if (strcmp(cmd, POP3_CMD_LIST) == 0 && (arg[0] == '\0')) return true;
    if (strcmp(cmd, POP3_CMD_UIDL) == 0 && (arg[0] == '\0')) return true;
    return false;
}

// 解析POP3响应
static void parse_response(Pop3DecoderData* data, const char* line) {
    // POP3响应格式: "+OK message" 或 "-ERR message"
    if (strncmp(line, POP3_RESP_OK, 3) == 0) {
        data->response.is_ok = true;
        if (line[3] == ' ') {
            strncpy(data->response.message, line + 4, sizeof(data->response.message) - 1);
        } else {
            data->response.message[0] = '\0';
        }
    } else if (strncmp(line, POP3_RESP_ERR, 4) == 0) {
        data->response.is_ok = false;
        if (line[4] == ' ') {
            strncpy(data->response.message, line + 5, sizeof(data->response.message) - 1);
        } else {
            data->response.message[0] = '\0';
        }
    } else {
        return;
    }

    // 检查是否是多行响应（仅+OK响应可能是多行）
    data->response.is_multiline = false;
    if (data->response.is_ok &&
        is_multiline_command(data->command.command, data->command.argument)) {
        data->response.is_multiline = true;
        data->in_multiline = true;
        data->state = POP3_STATE_MULTILINE;
    }

    data->message_type = POP3_MESSAGE_RESPONSE;
    data->response_count++;

    LANG_PRINT("POP3 Response", "POP3响应");
}

// 处理命令/响应
static bool handle_command(Pop3DecoderData* data) {
    size_t line_len = 0;
    char* line = find_line_end(data->buffer, data->buffer_size, data->line_start, &line_len);

    if (!line) {
        return false; // 需要更多数据
    }

    // 创建以null结尾的字符串
    char line_str[2048];
    if (line_len >= sizeof(line_str)) line_len = sizeof(line_str) - 1;
    memcpy(line_str, line, line_len);
    line_str[line_len] = '\0';

    // 判断是命令还是响应
    if (strncmp(line_str, POP3_RESP_OK, 3) == 0 || strncmp(line_str, POP3_RESP_ERR, 4) == 0) {
        parse_response(data, line_str);
    } else {
        parse_command(data, line_str);
    }

    // 更新行起始位置
    data->line_start += line_len + 2; // +2 for \r\n

    if (data->state != POP3_STATE_MULTILINE) {
        data->state = POP3_STATE_COMPLETE;
    }

    return true;
}

// 处理多行响应
static bool handle_multiline(Pop3DecoderData* data) {
    size_t line_len = 0;
    char* line = find_line_end(data->buffer, data->buffer_size, data->line_start, &line_len);

    if (!line) {
        return false; // 需要更多数据
    }

    char line_str[2048];
    if (line_len >= sizeof(line_str)) line_len = sizeof(line_str) - 1;
    memcpy(line_str, line, line_len);
    line_str[line_len] = '\0';

    // 检查是否是多行响应的结束标记 "."
    if (line_len == 1 && line_str[0] == '.') {
        data->in_multiline = false;
        data->state = POP3_STATE_COMPLETE;
    }

    // 更新行起始位置
    data->line_start += line_len + 2;

    return true;
}

// 处理完成状态
static bool handle_complete(Pop3DecoderData* data) {
    LANG_PRINT("POP3 message parsed", "POP3消息已解析");
    return false;
}

// 处理错误状态
static bool handle_error(Pop3DecoderData* data) {
    data->error_count++;
    LANG_PRINT("POP3 parsing error", "POP3解析错误");
    return false;
}
