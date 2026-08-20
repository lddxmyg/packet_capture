#include "decoders/protocol/decoder_ftp.h"
#include "decoder_internal.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>

// 前向声明
static bool ftp_init(Decoder* decoder);
static void ftp_reset(Decoder* decoder);
static size_t ftp_decode(Decoder* decoder, const uint8_t* data, size_t len,
                         bool is_final, uint8_t* out, size_t out_size);
static const char* ftp_get_protocol(Decoder* decoder);

// 状态处理函数
static bool handle_command(FtpDecoderData* data);
static bool handle_multiline(FtpDecoderData* data);
static bool handle_complete(FtpDecoderData* data);
static bool handle_error(FtpDecoderData* data);

// 辅助函数
static char* find_line_end(const uint8_t* buffer, size_t size, size_t start, size_t* line_len);
static void parse_command(FtpDecoderData* data, const char* line);
static void parse_response(FtpDecoderData* data, const char* line);

// 状态机映射表
static const FtpStateMachineEntry g_state_machine[] = {
    {FTP_STATE_COMMAND, handle_command},
    {FTP_STATE_MULTILINE, handle_multiline},
    {FTP_STATE_COMPLETE, handle_complete},
    {FTP_STATE_ERROR, handle_error},
};

// 创建FTP解码器
Decoder* ftp_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_FTP_DECODER);
    if (!decoder) return NULL;

    FtpDecoderData* data = (FtpDecoderData*)DEC_MALLOC_CAT(sizeof(FtpDecoderData), MEM_CATEGORY_FTP_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(decoder, 0, sizeof(Decoder));
    memset(data, 0, sizeof(FtpDecoderData));
    strncpy(data->protocol, "ftp", sizeof(data->protocol) - 1);

    decoder->private_data = data;
    decoder->init = ftp_init;
    decoder->reset = ftp_reset;
    decoder->decode = ftp_decode;
    decoder->get_protocol = ftp_get_protocol;

    decoder->mem_category = MEM_CATEGORY_FTP_DECODER;
    return decoder;
}

static bool ftp_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;

    FtpDecoderData* data = (FtpDecoderData*)decoder->private_data;
    data->buffer_capacity = 8192;
    data->buffer = (uint8_t*)DEC_MALLOC(decoder, data->buffer_capacity);
    if (!data->buffer) return false;

    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = FTP_STATE_COMMAND;
    data->line_start = 0;
    data->message_type = FTP_MESSAGE_UNKNOWN;
    data->multiline_code = 0;

    data->command_count = 0;
    data->response_count = 0;
    data->error_count = 0;

    LANG_PRINT("FTP decoder initialized", "FTP解码器已初始化");
    return true;
}

static void ftp_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;

    FtpDecoderData* data = (FtpDecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->state = FTP_STATE_COMMAND;
    data->line_start = 0;
    data->message_type = FTP_MESSAGE_UNKNOWN;
    data->multiline_code = 0;

    memset(&data->command, 0, sizeof(FtpCommand));
    memset(&data->response, 0, sizeof(FtpResponse));

    LANG_PRINT("FTP decoder reset", "FTP解码器已重置");
}

static const char* ftp_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "unknown";
    FtpDecoderData* data = (FtpDecoderData*)decoder->private_data;
    return data->protocol;
}

static size_t ftp_decode(Decoder* decoder, const uint8_t* input, size_t len,
                         bool is_final, uint8_t* out, size_t out_size) {
    if (!decoder || !decoder->private_data || !input) return 0;

    FtpDecoderData* data = (FtpDecoderData*)decoder->private_data;

    // 追加数据到缓冲区
    if (data->buffer_size + len > data->buffer_capacity) {
        size_t new_capacity = data->buffer_capacity * 2;
        while (new_capacity < data->buffer_size + len) {
            new_capacity *= 2;
        }
        uint8_t* new_buffer = (uint8_t*)DEC_REALLOC(decoder, data->buffer, new_capacity);
        if (!new_buffer) {
            data->state = FTP_STATE_ERROR;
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
    while (continue_processing && data->state != FTP_STATE_COMPLETE && data->state != FTP_STATE_ERROR) {
        FtpStateHandler handler = NULL;
        for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
            if (g_state_machine[i].state == data->state) {
                handler = g_state_machine[i].handler;
                break;
            }
        }

        if (handler) {
            continue_processing = handler(data);
        } else {
            data->state = FTP_STATE_ERROR;
            break;
        }
    }

    // 如果解析完成，准备处理下一条消息
    if (data->state == FTP_STATE_COMPLETE) {
        // 移除已处理的数据
        if (data->line_start < data->buffer_size) {
            memmove(data->buffer, data->buffer + data->line_start,
                   data->buffer_size - data->line_start);
            data->buffer_size -= data->line_start;
        } else {
            data->buffer_size = 0;
        }
        data->line_start = 0;
        data->state = FTP_STATE_COMMAND;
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

// 解析FTP命令
static void parse_command(FtpDecoderData* data, const char* line) {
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

    data->message_type = FTP_MESSAGE_COMMAND;
    data->command_count++;

    LANG_PRINT("FTP Command", "FTP命令");
}

// 解析FTP响应
static void parse_response(FtpDecoderData* data, const char* line) {
    // FTP响应格式: "XXX message" 或 "XXX-message" (多行)
    if (strlen(line) < 3) return;

    int code = 0;
    if (sscanf(line, "%3d", &code) == 1) {
        data->response.code = code;

        // 检查是否是多行响应
        if (line[3] == '-') {
            data->response.is_multiline = true;
            data->multiline_code = code;
            data->state = FTP_STATE_MULTILINE;
            strncpy(data->response.message, line + 4, sizeof(data->response.message) - 1);
        } else {
            data->response.is_multiline = false;
            if (line[3] == ' ') {
                strncpy(data->response.message, line + 4, sizeof(data->response.message) - 1);
            }
        }

        data->message_type = FTP_MESSAGE_RESPONSE;
        data->response_count++;

        LANG_PRINT("FTP Response", "FTP响应");
    }
}

// 处理命令/响应
static bool handle_command(FtpDecoderData* data) {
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
    if (line_len >= 3 && isdigit(line_str[0]) && isdigit(line_str[1]) && isdigit(line_str[2])) {
        parse_response(data, line_str);
    } else {
        parse_command(data, line_str);
    }

    // 更新行起始位置
    data->line_start += line_len + 2; // +2 for \r\n

    if (data->state != FTP_STATE_MULTILINE) {
        data->state = FTP_STATE_COMPLETE;
    }

    return true;
}

// 处理多行响应
static bool handle_multiline(FtpDecoderData* data) {
    size_t line_len = 0;
    char* line = find_line_end(data->buffer, data->buffer_size, data->line_start, &line_len);

    if (!line) {
        return false; // 需要更多数据
    }

    char line_str[2048];
    if (line_len >= sizeof(line_str)) line_len = sizeof(line_str) - 1;
    memcpy(line_str, line, line_len);
    line_str[line_len] = '\0';

    // 检查是否是多行响应的结束
    int code = 0;
    if (line_len >= 4 && sscanf(line_str, "%3d ", &code) == 1 && code == data->multiline_code) {
        // 多行响应结束
        data->state = FTP_STATE_COMPLETE;
    }

    // 更新行起始位置
    data->line_start += line_len + 2;

    return true;
}

// 处理完成状态
static bool handle_complete(FtpDecoderData* data) {
    LANG_PRINT("FTP message parsed", "FTP消息已解析");
    return false;
}

// 处理错误状态
static bool handle_error(FtpDecoderData* data) {
    data->error_count++;
    LANG_PRINT("FTP parsing error", "FTP解析错误");
    return false;
}
