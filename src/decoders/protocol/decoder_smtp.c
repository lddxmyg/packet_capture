#include "decoders/protocol/decoder_smtp.h"
#include "decoders/protocol/mime_attachment.h"
#include "decoder_internal.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>

// 前向声明
static bool smtp_init(Decoder* decoder);
static void smtp_reset(Decoder* decoder);
static void smtp_destroy(Decoder* decoder);
static size_t smtp_decode(Decoder* decoder, const uint8_t* data, size_t len,
                          bool is_final, uint8_t* out, size_t out_size);
static const char* smtp_get_protocol(Decoder* decoder);

// 状态处理函数
static bool handle_command(SmtpDecoderData* data);
static bool handle_data(SmtpDecoderData* data);
static bool handle_multiline(SmtpDecoderData* data);
static bool handle_complete(SmtpDecoderData* data);
static bool handle_error(SmtpDecoderData* data);

// 辅助函数
static char* find_line_end(const uint8_t* buffer, size_t size, size_t start, size_t* line_len);
static void parse_command(SmtpDecoderData* data, const char* line);
static void parse_response(SmtpDecoderData* data, const char* line);

// 状态机映射表
static const SmtpStateMachineEntry g_state_machine[] = {
    {SMTP_STATE_COMMAND, handle_command},
    {SMTP_STATE_DATA, handle_data},
    {SMTP_STATE_MULTILINE, handle_multiline},
    {SMTP_STATE_COMPLETE, handle_complete},
    {SMTP_STATE_ERROR, handle_error},
};

// 创建SMTP解码器
Decoder* smtp_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_SMTP_DECODER);
    if (!decoder) return NULL;

    SmtpDecoderData* data = (SmtpDecoderData*)DEC_MALLOC_CAT(sizeof(SmtpDecoderData), MEM_CATEGORY_SMTP_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(decoder, 0, sizeof(Decoder));
    memset(data, 0, sizeof(SmtpDecoderData));
    strncpy(data->protocol, "smtp", sizeof(data->protocol) - 1);

    decoder->private_data = data;
    decoder->init = smtp_init;
    decoder->reset = smtp_reset;
    decoder->destroy = smtp_destroy;
    decoder->decode = smtp_decode;
    decoder->get_protocol = smtp_get_protocol;

    decoder->mem_category = MEM_CATEGORY_SMTP_DECODER;
    return decoder;
}

static bool smtp_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;

    SmtpDecoderData* data = (SmtpDecoderData*)decoder->private_data;
    data->buffer_capacity = 16384;
    data->buffer = (uint8_t*)DEC_MALLOC(decoder, data->buffer_capacity);
    if (!data->buffer) return false;

    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = SMTP_STATE_COMMAND;
    data->line_start = 0;
    data->message_type = SMTP_MESSAGE_UNKNOWN;
    data->in_data_mode = false;
    data->data_start = 0;
    data->multiline_code = 0;

    data->command_count = 0;
    data->response_count = 0;
    data->mail_count = 0;
    data->error_count = 0;

    data->mime_ctx.caller_category = MEM_CATEGORY_SMTP_DECODER;

    LANG_PRINT("SMTP decoder initialized", "SMTP解码器已初始化");
    return true;
}

static void smtp_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;

    SmtpDecoderData* data = (SmtpDecoderData*)decoder->private_data;
    mime_cleanup_attachments(&data->mime_ctx);
    data->buffer_size = 0;
    data->state = SMTP_STATE_COMMAND;
    data->line_start = 0;
    data->message_type = SMTP_MESSAGE_UNKNOWN;
    data->in_data_mode = false;
    data->data_start = 0;
    data->multiline_code = 0;

    memset(&data->command, 0, sizeof(SmtpCommand));
    memset(&data->response, 0, sizeof(SmtpResponse));

    LANG_PRINT("SMTP decoder reset", "SMTP解码器已重置");
}

static void smtp_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        SmtpDecoderData* data = (SmtpDecoderData*)decoder->private_data;
        mime_cleanup_attachments(&data->mime_ctx);
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}

static const char* smtp_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "unknown";
    SmtpDecoderData* data = (SmtpDecoderData*)decoder->private_data;
    return data->protocol;
}

static size_t smtp_decode(Decoder* decoder, const uint8_t* input, size_t len,
                          bool is_final, uint8_t* out, size_t out_size) {
    if (!decoder || !decoder->private_data || !input) return 0;

    SmtpDecoderData* data = (SmtpDecoderData*)decoder->private_data;

    // 追加数据到缓冲区
    if (data->buffer_size + len > data->buffer_capacity) {
        size_t new_capacity = data->buffer_capacity * 2;
        while (new_capacity < data->buffer_size + len) {
            new_capacity *= 2;
        }
        uint8_t* new_buffer = (uint8_t*)DEC_REALLOC(decoder, data->buffer, new_capacity);
        if (!new_buffer) {
            data->state = SMTP_STATE_ERROR;
            return 0;
        }
        data->buffer = new_buffer;
        data->buffer_capacity = new_capacity;
    }

    memcpy(data->buffer + data->buffer_size, input, len);
    data->buffer_size += len;
    data->total_bytes += len;

    // 状态机处理 — 外层循环处理缓冲区中的多条消息
    for (;;) {
        bool continue_processing = true;
        while (continue_processing && data->state != SMTP_STATE_COMPLETE && data->state != SMTP_STATE_ERROR) {
            SmtpStateHandler handler = NULL;
            for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
                if (g_state_machine[i].state == data->state) {
                    handler = g_state_machine[i].handler;
                    break;
                }
            }

            if (handler) {
                continue_processing = handler(data);
            } else {
                data->state = SMTP_STATE_ERROR;
                break;
            }
        }

        // 如果解析完成，准备处理下一条消息
        if (data->state == SMTP_STATE_COMPLETE) {
            if (data->line_start < data->buffer_size) {
                memmove(data->buffer, data->buffer + data->line_start,
                       data->buffer_size - data->line_start);
                data->buffer_size -= data->line_start;
            } else {
                data->buffer_size = 0;
            }
            data->line_start = 0;
            data->state = SMTP_STATE_COMMAND;

            // 缓冲区还有数据，继续处理下一条消息
            if (data->buffer_size > 0) {
                continue;
            }
        }
        break;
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

// 解析SMTP命令
static void parse_command(SmtpDecoderData* data, const char* line) {
    char cmd[16] = {0};
    char arg[512] = {0};

    const char* space = strchr(line, ' ');
    if (space) {
        size_t cmd_len = space - line;
        if (cmd_len >= sizeof(cmd)) cmd_len = sizeof(cmd) - 1;
        strncpy(cmd, line, cmd_len);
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

    data->message_type = SMTP_MESSAGE_COMMAND;
    data->command_count++;

    // 检查是否是DATA命令
    if (strcmp(cmd, "DATA") == 0) {
        data->in_data_mode = true;
    }

    LANG_PRINT("SMTP Command", "SMTP命令");
}

// 解析SMTP响应
static void parse_response(SmtpDecoderData* data, const char* line) {
    if (strlen(line) < 3) return;

    int code = 0;
    if (sscanf(line, "%3d", &code) == 1) {
        data->response.code = code;

        // 检查是否是多行响应
        if (line[3] == '-') {
            data->response.is_multiline = true;
            data->multiline_code = code;
            data->state = SMTP_STATE_MULTILINE;
            strncpy(data->response.message, line + 4, sizeof(data->response.message) - 1);
        } else {
            data->response.is_multiline = false;
            if (line[3] == ' ') {
                strncpy(data->response.message, line + 4, sizeof(data->response.message) - 1);
            }
        }

        data->message_type = SMTP_MESSAGE_RESPONSE;
        data->response_count++;

        LANG_PRINT("SMTP Response", "SMTP响应");
    }
}

// 处理命令/响应
static bool handle_command(SmtpDecoderData* data) {
    size_t line_len = 0;
    char* line = find_line_end(data->buffer, data->buffer_size, data->line_start, &line_len);

    if (!line) {
        return false; // 需要更多数据
    }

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

    // 如果进入DATA模式，切换状态
    if (data->in_data_mode && data->message_type == SMTP_MESSAGE_RESPONSE &&
        data->response.code == 354) {
        data->state = SMTP_STATE_DATA;
        data->data_start = data->line_start;
    } else if (data->state != SMTP_STATE_MULTILINE) {
        data->state = SMTP_STATE_COMPLETE;
    }

    return true;
}

// 处理DATA内容
static bool handle_data(SmtpDecoderData* data) {
    // 查找邮件结束标记: \r\n.\r\n
    for (size_t i = data->line_start; i < data->buffer_size - 4; i++) {
        if (data->buffer[i] == '\r' && data->buffer[i + 1] == '\n' &&
            data->buffer[i + 2] == '.' && data->buffer[i + 3] == '\r' &&
            data->buffer[i + 4] == '\n') {

            // 提取邮件体并解析MIME
            size_t body_len = i - data->data_start;
            if (body_len > 0) {
                mime_parse_body(&data->mime_ctx, data->buffer + data->data_start, body_len);
                mime_decode_attachments(&data->mime_ctx);
            }

            data->mail_count++;
            data->message_type = SMTP_MESSAGE_DATA;
            data->line_start = i + 5;
            data->in_data_mode = false;
            data->state = SMTP_STATE_COMPLETE;

            LANG_PRINT("SMTP Mail Data", "SMTP邮件数据");
            return true;
        }
    }

    return false; // 需要更多数据
}

// 处理多行响应
static bool handle_multiline(SmtpDecoderData* data) {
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
        data->state = SMTP_STATE_COMPLETE;
    }

    // 更新行起始位置
    data->line_start += line_len + 2;

    return true;
}

// 处理完成状态
static bool handle_complete(SmtpDecoderData* data) {
    LANG_PRINT("SMTP message parsed", "SMTP消息已解析");
    return false;
}

// 处理错误状态
static bool handle_error(SmtpDecoderData* data) {
    data->error_count++;
    LANG_PRINT("SMTP parsing error", "SMTP解析错误");
    return false;
}
