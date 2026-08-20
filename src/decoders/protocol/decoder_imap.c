#include "decoders/protocol/decoder_imap.h"
#include "decoders/protocol/mime_attachment.h"
#include "decoder_internal.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>

// 前向声明
static bool imap_init(Decoder* decoder);
static void imap_reset(Decoder* decoder);
static void imap_destroy(Decoder* decoder);
static size_t imap_decode(Decoder* decoder, const uint8_t* data, size_t len,
                          bool is_final, uint8_t* out, size_t out_size);
static const char* imap_get_protocol(Decoder* decoder);

// 状态处理函数
static bool handle_command(ImapDecoderData* data);
static bool handle_response(ImapDecoderData* data);
static bool handle_literal(ImapDecoderData* data);
static bool handle_complete(ImapDecoderData* data);
static bool handle_error(ImapDecoderData* data);

// 辅助函数
static char* find_line_end(const uint8_t* buffer, size_t size, size_t start, size_t* line_len);
static void parse_command_line(ImapDecoderData* data, const char* line, size_t line_len);
static void parse_response_line(ImapDecoderData* data, const char* line, size_t line_len);

// 状态机映射表
static const ImapStateMachineEntry g_state_machine[] = {
    {IMAP_STATE_COMMAND,  handle_command},
    {IMAP_STATE_RESPONSE, handle_response},
    {IMAP_STATE_LITERAL,  handle_literal},
    {IMAP_STATE_COMPLETE, handle_complete},
    {IMAP_STATE_ERROR,    handle_error},
};

// 检查行尾是否有字面量标记 {NNN}
static bool check_literal(ImapDecoderData* data, const char* line, size_t line_len) {
    if (line_len < 3) return false;

    // 从行尾向前查找 '}'
    if (line[line_len - 1] != '}') return false;

    // 向前查找 '{'
    size_t brace_pos = line_len - 2;
    while (brace_pos > 0 && line[brace_pos] != '{') {
        brace_pos--;
    }
    if (line[brace_pos] != '{') return false;

    // 提取数字
    size_t num_len = (line_len - 1) - (brace_pos + 1);
    if (num_len == 0 || num_len > 10) return false;

    char num_str[16] = {0};
    memcpy(num_str, line + brace_pos + 1, num_len);

    // 验证全部是数字
    for (size_t i = 0; i < num_len; i++) {
        if (!isdigit((unsigned char)num_str[i])) return false;
    }

    size_t literal_size = (size_t)atol(num_str);
    data->in_literal = true;
    data->literal_remaining = literal_size;
    data->literal_total = literal_size;
    data->literal_data_size = 0;
    // 分配字面量数据缓存
    if (data->literal_data) {
        DEC_FREE_CAT(data->literal_data);
    }
    data->literal_data = (uint8_t*)DEC_MALLOC_CAT(literal_size + 1, MEM_CATEGORY_IMAP_DECODER);
    data->state = IMAP_STATE_LITERAL;
    return true;
}

// 判断第二个词是否是响应状态码 (OK/NO/BAD/PREAUTH/BYE)
static bool is_response_status(const char* word, size_t word_len) {
    if (word_len == 2 && strncmp(word, "OK", 2) == 0) return true;
    if (word_len == 2 && strncmp(word, "NO", 2) == 0) return true;
    if (word_len == 3 && strncmp(word, "BAD", 3) == 0) return true;
    if (word_len == 7 && strncmp(word, "PREAUTH", 7) == 0) return true;
    if (word_len == 3 && strncmp(word, "BYE", 3) == 0) return true;
    return false;
}

// 创建IMAP解码器
Decoder* imap_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_IMAP_DECODER);
    if (!decoder) return NULL;

    ImapDecoderData* data = (ImapDecoderData*)DEC_MALLOC_CAT(sizeof(ImapDecoderData), MEM_CATEGORY_IMAP_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(decoder, 0, sizeof(Decoder));
    memset(data, 0, sizeof(ImapDecoderData));
    strncpy(data->protocol, "imap", sizeof(data->protocol) - 1);

    decoder->private_data = data;
    decoder->init = imap_init;
    decoder->reset = imap_reset;
    decoder->destroy = imap_destroy;
    decoder->decode = imap_decode;
    decoder->get_protocol = imap_get_protocol;

    decoder->mem_category = MEM_CATEGORY_IMAP_DECODER;
    return decoder;
}

static bool imap_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;

    ImapDecoderData* data = (ImapDecoderData*)decoder->private_data;
    data->buffer_capacity = 16384;
    data->buffer = (uint8_t*)DEC_MALLOC(decoder, data->buffer_capacity);
    if (!data->buffer) return false;

    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = IMAP_STATE_COMMAND;
    data->line_start = 0;
    data->message_type = IMAP_MESSAGE_UNKNOWN;
    data->in_literal = false;
    data->literal_remaining = 0;
    data->literal_total = 0;
    data->literal_data = NULL;
    data->literal_data_size = 0;

    data->command_count = 0;
    data->response_count = 0;
    data->error_count = 0;
    data->fetch_count = 0;

    data->mime_ctx.caller_category = MEM_CATEGORY_IMAP_DECODER;

    LANG_PRINT("IMAP decoder initialized", "IMAP解码器已初始化");
    return true;
}

static void imap_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;

    ImapDecoderData* data = (ImapDecoderData*)decoder->private_data;
    mime_cleanup_attachments(&data->mime_ctx);
    if (data->literal_data) {
        DEC_FREE(decoder, data->literal_data);
        data->literal_data = NULL;
    }
    data->literal_data_size = 0;
    data->literal_total = 0;
    data->buffer_size = 0;
    data->state = IMAP_STATE_COMMAND;
    data->line_start = 0;
    data->message_type = IMAP_MESSAGE_UNKNOWN;
    data->in_literal = false;
    data->literal_remaining = 0;

    memset(&data->command, 0, sizeof(ImapCommand));
    memset(&data->response, 0, sizeof(ImapResponse));

    LANG_PRINT("IMAP decoder reset", "IMAP解码器已重置");
}

static void imap_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        ImapDecoderData* data = (ImapDecoderData*)decoder->private_data;
        mime_cleanup_attachments(&data->mime_ctx);
        if (data->literal_data) {
            DEC_FREE(decoder, data->literal_data);
        }
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}

static const char* imap_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "unknown";
    ImapDecoderData* data = (ImapDecoderData*)decoder->private_data;
    return data->protocol;
}

static size_t imap_decode(Decoder* decoder, const uint8_t* input, size_t len,
                          bool is_final, uint8_t* out, size_t out_size) {
    if (!decoder || !decoder->private_data || !input) return 0;

    ImapDecoderData* data = (ImapDecoderData*)decoder->private_data;

    // 追加数据到缓冲区
    if (data->buffer_size + len > data->buffer_capacity) {
        size_t new_capacity = data->buffer_capacity * 2;
        while (new_capacity < data->buffer_size + len) {
            new_capacity *= 2;
        }
        uint8_t* new_buffer = (uint8_t*)DEC_REALLOC(decoder, data->buffer, new_capacity);
        if (!new_buffer) {
            data->state = IMAP_STATE_ERROR;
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
        while (continue_processing && data->state != IMAP_STATE_COMPLETE && data->state != IMAP_STATE_ERROR) {
            ImapStateHandler handler = NULL;
            for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
                if (g_state_machine[i].state == data->state) {
                    handler = g_state_machine[i].handler;
                    break;
                }
            }

            if (handler) {
                continue_processing = handler(data);
            } else {
                data->state = IMAP_STATE_ERROR;
                break;
            }
        }

        // 如果解析完成，准备处理下一条消息
        if (data->state == IMAP_STATE_COMPLETE) {
            if (data->line_start < data->buffer_size) {
                memmove(data->buffer, data->buffer + data->line_start,
                       data->buffer_size - data->line_start);
                data->buffer_size -= data->line_start;
            } else {
                data->buffer_size = 0;
            }
            data->line_start = 0;
            data->state = IMAP_STATE_COMMAND;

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

// 解析IMAP命令行: "tag command [arguments]"
static void parse_command_line(ImapDecoderData* data, const char* line, size_t line_len) {
    memset(&data->command, 0, sizeof(ImapCommand));

    // 提取tag
    const char* space1 = strchr(line, ' ');
    if (!space1) {
        strncpy(data->command.tag, line, sizeof(data->command.tag) - 1);
        data->message_type = IMAP_MESSAGE_COMMAND;
        data->command_count++;
        return;
    }

    size_t tag_len = space1 - line;
    if (tag_len >= sizeof(data->command.tag)) tag_len = sizeof(data->command.tag) - 1;
    strncpy(data->command.tag, line, tag_len);

    // 提取command
    const char* cmd_start = space1 + 1;
    const char* space2 = strchr(cmd_start, ' ');
    if (space2) {
        size_t cmd_len = space2 - cmd_start;
        if (cmd_len >= sizeof(data->command.command)) cmd_len = sizeof(data->command.command) - 1;
        strncpy(data->command.command, cmd_start, cmd_len);

        // 提取argument
        const char* arg_start = space2 + 1;
        size_t arg_len = line_len - (arg_start - line);
        if (arg_len >= sizeof(data->command.argument)) arg_len = sizeof(data->command.argument) - 1;
        strncpy(data->command.argument, arg_start, arg_len);
    } else {
        size_t cmd_len = line_len - (cmd_start - line);
        if (cmd_len >= sizeof(data->command.command)) cmd_len = sizeof(data->command.command) - 1;
        strncpy(data->command.command, cmd_start, cmd_len);
    }

    // 转换命令为大写
    for (char* p = data->command.command; *p; p++) {
        *p = toupper((unsigned char)*p);
    }

    data->message_type = IMAP_MESSAGE_COMMAND;
    data->command_count++;

    LANG_PRINT("IMAP Command", "IMAP命令");
}

// 解析IMAP响应行
static void parse_response_line(ImapDecoderData* data, const char* line, size_t line_len) {
    memset(&data->response, 0, sizeof(ImapResponse));

    // 提取tag (或 "*" 或 "+")
    const char* space1 = strchr(line, ' ');
    if (!space1) {
        strncpy(data->response.tag, line, sizeof(data->response.tag) - 1);
        data->message_type = IMAP_MESSAGE_UNKNOWN;
        return;
    }

    size_t tag_len = space1 - line;
    if (tag_len >= sizeof(data->response.tag)) tag_len = sizeof(data->response.tag) - 1;
    strncpy(data->response.tag, line, tag_len);

    // 提取状态/消息
    const char* rest = space1 + 1;
    size_t rest_len = line_len - (rest - line);

    // 提取第二个词来判断状态
    const char* space2 = strchr(rest, ' ');
    size_t word_len = space2 ? (size_t)(space2 - rest) : rest_len;

    if (is_response_status(rest, word_len)) {
        if (word_len >= sizeof(data->response.status)) word_len = sizeof(data->response.status) - 1;
        strncpy(data->response.status, rest, word_len);

        if (space2) {
            const char* msg_start = space2 + 1;
            size_t msg_len = line_len - (msg_start - line);
            if (msg_len >= sizeof(data->response.message)) msg_len = sizeof(data->response.message) - 1;
            strncpy(data->response.message, msg_start, msg_len);
        }
    } else {
        // 没有标准状态码，整个rest作为message
        if (rest_len >= sizeof(data->response.message)) rest_len = sizeof(data->response.message) - 1;
        strncpy(data->response.message, rest, rest_len);
    }

    data->response_count++;

    LANG_PRINT("IMAP Response", "IMAP响应");
}

// 处理一行IMAP数据 (命令或响应方向共用逻辑)
static bool handle_imap_line(ImapDecoderData* data) {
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

    // 判断消息类型
    if (line_len >= 2 && line_str[0] == '*' && line_str[1] == ' ') {
        // 非标记响应: "* OK ..." 或 "* 5 EXISTS"
        data->message_type = IMAP_MESSAGE_UNTAGGED_RESPONSE;
        data->response.is_untagged = true;
        parse_response_line(data, line_str, line_len);
    } else if (line_len >= 2 && line_str[0] == '+' && (line_str[1] == ' ' || line_len == 1)) {
        // 继续请求: "+ ..."
        data->message_type = IMAP_MESSAGE_CONTINUATION;
        memset(&data->response, 0, sizeof(ImapResponse));
        strncpy(data->response.tag, "+", sizeof(data->response.tag) - 1);
        if (line_len > 2) {
            size_t msg_len = line_len - 2;
            if (msg_len >= sizeof(data->response.message)) msg_len = sizeof(data->response.message) - 1;
            strncpy(data->response.message, line_str + 2, msg_len);
        }
        data->response.is_untagged = false;
        data->response_count++;
    } else {
        // 标记行: "A001 LOGIN user pass" 或 "A001 OK Login completed"
        // 找到第二个词来判断是命令还是响应
        const char* space1 = strchr(line_str, ' ');
        if (space1) {
            const char* word2 = space1 + 1;
            const char* space2 = strchr(word2, ' ');
            size_t word2_len = space2 ? (size_t)(space2 - word2) : (line_len - (word2 - line_str));

            if (is_response_status(word2, word2_len)) {
                // 标记响应: "A001 OK ..."
                data->message_type = IMAP_MESSAGE_TAGGED_RESPONSE;
                data->response.is_untagged = false;
                parse_response_line(data, line_str, line_len);
            } else {
                // 命令: "A001 LOGIN user pass"
                parse_command_line(data, line_str, line_len);
            }
        } else {
            // 只有一个词，当作命令处理
            parse_command_line(data, line_str, line_len);
        }
    }

    // 更新行起始位置
    data->line_start += line_len + 2; // +2 for \r\n

    // 检查是否有字面量标记
    if (check_literal(data, line_str, line_len)) {
        return true; // 切换到LITERAL状态
    }

    data->state = IMAP_STATE_COMPLETE;
    return true;
}

// 处理命令状态
static bool handle_command(ImapDecoderData* data) {
    return handle_imap_line(data);
}

// 处理响应状态 (IMAP是对称的，两个方向都发送行)
static bool handle_response(ImapDecoderData* data) {
    return handle_imap_line(data);
}

// 处理字面量数据
static bool handle_literal(ImapDecoderData* data) {
    // 计算缓冲区中从line_start开始的可用数据
    size_t available = data->buffer_size - data->line_start;

    if (available >= data->literal_remaining) {
        // 字面量数据已全部到达 — 收集数据
        if (data->literal_data && data->literal_remaining > 0) {
            memcpy(data->literal_data + data->literal_data_size,
                   data->buffer + data->line_start, data->literal_remaining);
            data->literal_data_size += data->literal_remaining;
        }

        data->line_start += data->literal_remaining;
        data->literal_remaining = 0;
        data->in_literal = false;

        // 字面量完成 — 尝试 MIME 解析提取附件
        if (data->literal_data && data->literal_data_size > 0) {
            data->fetch_count++;
            mime_parse_body(&data->mime_ctx, data->literal_data, data->literal_data_size);
            mime_decode_attachments(&data->mime_ctx);
            LANG_PRINT("IMAP FETCH literal parsed", "IMAP FETCH字面量已解析");
        }

        // 释放字面量缓存
        if (data->literal_data) {
            DEC_FREE_CAT(data->literal_data);
            data->literal_data = NULL;
        }
        data->literal_data_size = 0;
        data->literal_total = 0;

        // 字面量之后回到COMMAND状态继续解析后续行
        data->state = IMAP_STATE_COMMAND;
        return true;
    }

    // 还需要更多数据 — 收集已有部分
    if (data->literal_data && available > 0) {
        memcpy(data->literal_data + data->literal_data_size,
               data->buffer + data->line_start, available);
        data->literal_data_size += available;
    }
    data->literal_remaining -= available;
    data->line_start = data->buffer_size;
    return false;
}

// 处理完成状态
static bool handle_complete(ImapDecoderData* data) {
    LANG_PRINT("IMAP message parsed", "IMAP消息已解析");
    return false;
}

// 处理错误状态
static bool handle_error(ImapDecoderData* data) {
    data->error_count++;
    LANG_PRINT("IMAP parsing error", "IMAP解析错误");
    return false;
}
