#include "decoders/protocol/decoder_tftp.h"
#include "decoder_internal.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// 前向声明
static bool tftp_init(Decoder* decoder);
static void tftp_reset(Decoder* decoder);
static size_t tftp_decode(Decoder* decoder, const uint8_t* data, size_t len,
                          bool is_final, uint8_t* out, size_t out_size);
static const char* tftp_get_protocol(Decoder* decoder);

// 状态处理函数
static bool handle_opcode(TftpDecoderData* data);
static bool handle_rrq_wrq(TftpDecoderData* data);
static bool handle_data(TftpDecoderData* data);
static bool handle_ack(TftpDecoderData* data);
static bool handle_error(TftpDecoderData* data);
static bool handle_oack(TftpDecoderData* data);
static bool handle_complete(TftpDecoderData* data);
static bool handle_error_state(TftpDecoderData* data);

// 辅助函数
static uint16_t read_uint16_be(const uint8_t* data);
static void free_options(TftpOption* opt);
static void free_message(TftpMessage* msg);
static const char* get_opcode_name(uint16_t opcode);
static const char* get_error_name(uint16_t error_code);

// 状态机映射表
static const TftpStateMachineEntry g_state_machine[] = {
    {TFTP_STATE_OPCODE,      handle_opcode},
    {TFTP_STATE_RRQ_WRQ,     handle_rrq_wrq},
    {TFTP_STATE_DATA,         handle_data},
    {TFTP_STATE_ACK,          handle_ack},
    {TFTP_STATE_ERROR,        handle_error},
    {TFTP_STATE_OACK,         handle_oack},
    {TFTP_STATE_COMPLETE,     handle_complete},
    {TFTP_STATE_ERROR_STATE,  handle_error_state},
};

// 创建TFTP解码器
Decoder* tftp_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_TFTP_DECODER);
    if (!decoder) return NULL;

    TftpDecoderData* data = (TftpDecoderData*)DEC_MALLOC_CAT(sizeof(TftpDecoderData), MEM_CATEGORY_TFTP_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(decoder, 0, sizeof(Decoder));
    memset(data, 0, sizeof(TftpDecoderData));
    strncpy(data->protocol, "tftp", sizeof(data->protocol) - 1);

    decoder->private_data = data;
    decoder->init = tftp_init;
    decoder->reset = tftp_reset;
    decoder->decode = tftp_decode;
    decoder->get_protocol = tftp_get_protocol;

    decoder->mem_category = MEM_CATEGORY_TFTP_DECODER;
    return decoder;
}

static bool tftp_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;

    TftpDecoderData* data = (TftpDecoderData*)decoder->private_data;
    data->buffer_capacity = 2048;
    data->buffer = (uint8_t*)DEC_MALLOC(decoder, data->buffer_capacity);
    if (!data->buffer) return false;

    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = TFTP_STATE_OPCODE;
    data->offset = 0;

    memset(&data->message, 0, sizeof(TftpMessage));
    data->current_block = 0;
    data->transfer_size = 0;
    data->negotiated_blksize = TFTP_DEFAULT_BLKSIZE;

    data->request_count = 0;
    data->data_count = 0;
    data->ack_count = 0;
    data->error_count = 0;

    LANG_PRINT("TFTP decoder initialized\n", "TFTP解码器已初始化\n");
    return true;
}

static void tftp_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;

    TftpDecoderData* data = (TftpDecoderData*)decoder->private_data;

    // 释放消息数据
    free_message(&data->message);

    data->buffer_size = 0;
    data->state = TFTP_STATE_OPCODE;
    data->offset = 0;

    memset(&data->message, 0, sizeof(TftpMessage));

    LANG_PRINT("TFTP decoder reset\n", "TFTP解码器已重置\n");
}

static const char* tftp_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "unknown";
    TftpDecoderData* data = (TftpDecoderData*)decoder->private_data;
    return data->protocol;
}

static size_t tftp_decode(Decoder* decoder, const uint8_t* input, size_t len,
                          bool is_final, uint8_t* out, size_t out_size) {
    if (!decoder || !decoder->private_data || !input) return 0;

    TftpDecoderData* data = (TftpDecoderData*)decoder->private_data;

    // 追加数据到缓冲区
    if (data->buffer_size + len > data->buffer_capacity) {
        size_t new_capacity = data->buffer_capacity * 2;
        while (new_capacity < data->buffer_size + len) {
            new_capacity *= 2;
        }
        uint8_t* new_buffer = (uint8_t*)DEC_REALLOC(decoder, data->buffer, new_capacity);
        if (!new_buffer) {
            data->state = TFTP_STATE_ERROR_STATE;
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
    while (continue_processing &&
           data->state != TFTP_STATE_COMPLETE &&
           data->state != TFTP_STATE_ERROR_STATE) {
        TftpStateHandler handler = NULL;
        for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
            if (g_state_machine[i].state == data->state) {
                handler = g_state_machine[i].handler;
                break;
            }
        }

        if (handler) {
            continue_processing = handler(data);
        } else {
            data->state = TFTP_STATE_ERROR_STATE;
            break;
        }
    }

    // 如果解析完成，重置状态以处理下一个消息
    if (data->state == TFTP_STATE_COMPLETE && is_final) {
        tftp_reset(decoder);
    }

    return 0;
}

// 读取16位大端整数
static uint16_t read_uint16_be(const uint8_t* buf) {
    return (uint16_t)((buf[0] << 8) | buf[1]);
}

// 释放选项链表
static void free_options(TftpOption* opt) {
    while (opt) {
        TftpOption* next = opt->next;
        if (opt->name) DEC_FREE_CAT(opt->name);
        if (opt->value) DEC_FREE_CAT(opt->value);
        DEC_FREE_CAT(opt);
        opt = next;
    }
}

// 释放消息数据
static void free_message(TftpMessage* msg) {
    if (!msg) return;

    switch (msg->opcode) {
    case TFTP_OPCODE_RRQ:
    case TFTP_OPCODE_WRQ:
        if (msg->request.filename) DEC_FREE_CAT(msg->request.filename);
        if (msg->request.mode) DEC_FREE_CAT(msg->request.mode);
        free_options(msg->request.options);
        break;
    case TFTP_OPCODE_DATA:
        if (msg->data.data) DEC_FREE_CAT(msg->data.data);
        break;
    case TFTP_OPCODE_ERROR:
        if (msg->error.error_msg) DEC_FREE_CAT(msg->error.error_msg);
        break;
    case TFTP_OPCODE_OACK:
        free_options(msg->oack.options);
        break;
    default:
        break;
    }
}

// 获取操作码名称
static const char* get_opcode_name(uint16_t opcode) {
    switch (opcode) {
    case TFTP_OPCODE_RRQ:   return "RRQ";
    case TFTP_OPCODE_WRQ:   return "WRQ";
    case TFTP_OPCODE_DATA:  return "DATA";
    case TFTP_OPCODE_ACK:   return "ACK";
    case TFTP_OPCODE_ERROR: return "ERROR";
    case TFTP_OPCODE_OACK:  return "OACK";
    default:                return "UNKNOWN";
    }
}

// 获取错误码名称
static const char* get_error_name(uint16_t error_code) {
    switch (error_code) {
    case TFTP_ERR_NOT_DEFINED:       return "Not defined";
    case TFTP_ERR_FILE_NOT_FOUND:    return "File not found";
    case TFTP_ERR_ACCESS_VIOLATION:  return "Access violation";
    case TFTP_ERR_DISK_FULL:         return "Disk full";
    case TFTP_ERR_ILLEGAL_OP:        return "Illegal operation";
    case TFTP_ERR_UNKNOWN_TID:       return "Unknown transfer ID";
    case TFTP_ERR_FILE_EXISTS:       return "File already exists";
    case TFTP_ERR_NO_SUCH_USER:      return "No such user";
    case TFTP_ERR_OPTION_NEGOTIATION: return "Option negotiation failed";
    default:                          return "Unknown error";
    }
}

// 处理操作码状态
static bool handle_opcode(TftpDecoderData* data) {
    // 需要至少2字节来读取操作码
    if (data->buffer_size - data->offset < 2) {
        return false; // 需要更多数据
    }

    data->message.opcode = read_uint16_be(data->buffer + data->offset);
    data->offset += 2;

    LANG_PRINT("TFTP %s (opcode=%u)\n", "TFTP %s (操作码=%u)\n",
               get_opcode_name(data->message.opcode), data->message.opcode);

    switch (data->message.opcode) {
    case TFTP_OPCODE_RRQ:
    case TFTP_OPCODE_WRQ:
        data->request_count++;
        data->state = TFTP_STATE_RRQ_WRQ;
        break;
    case TFTP_OPCODE_DATA:
        data->data_count++;
        data->state = TFTP_STATE_DATA;
        break;
    case TFTP_OPCODE_ACK:
        data->ack_count++;
        data->state = TFTP_STATE_ACK;
        break;
    case TFTP_OPCODE_ERROR:
        data->state = TFTP_STATE_ERROR;
        break;
    case TFTP_OPCODE_OACK:
        data->state = TFTP_STATE_OACK;
        break;
    default:
        LANG_PRINT("TFTP unknown opcode: %u\n", "TFTP未知操作码: %u\n",
                   data->message.opcode);
        data->state = TFTP_STATE_ERROR_STATE;
        return false;
    }

    return true;
}

// 处理RRQ/WRQ请求
static bool handle_rrq_wrq(TftpDecoderData* data) {
    const uint8_t* buf = data->buffer;
    size_t buf_size = data->buffer_size;
    size_t pos = data->offset;

    // 查找文件名（null终止字符串）
    size_t filename_start = pos;
    while (pos < buf_size && buf[pos] != '\0') {
        pos++;
    }
    if (pos >= buf_size) {
        return false; // 需要更多数据
    }

    // 分配并复制文件名
    size_t filename_len = pos - filename_start;
    data->message.request.filename = (char*)DEC_MALLOC_CAT(filename_len + 1, MEM_CATEGORY_TFTP_DECODER);
    if (!data->message.request.filename) {
        data->state = TFTP_STATE_ERROR_STATE;
        return false;
    }
    memcpy(data->message.request.filename, buf + filename_start, filename_len);
    data->message.request.filename[filename_len] = '\0';
    pos++; // 跳过null终止符

    // 查找模式（null终止字符串）
    size_t mode_start = pos;
    while (pos < buf_size && buf[pos] != '\0') {
        pos++;
    }
    if (pos >= buf_size) {
        return false; // 需要更多数据
    }

    // 分配并复制模式
    size_t mode_len = pos - mode_start;
    data->message.request.mode = (char*)DEC_MALLOC_CAT(mode_len + 1, MEM_CATEGORY_TFTP_DECODER);
    if (!data->message.request.mode) {
        data->state = TFTP_STATE_ERROR_STATE;
        return false;
    }
    memcpy(data->message.request.mode, buf + mode_start, mode_len);
    data->message.request.mode[mode_len] = '\0';
    pos++; // 跳过null终止符

    LANG_PRINT("  Filename: %s, Mode: %s\n", "  文件名: %s, 模式: %s\n",
               data->message.request.filename, data->message.request.mode);

    // 解析可选选项（name\0value\0 对）
    data->message.request.options = NULL;
    TftpOption* tail = NULL;

    while (pos < buf_size) {
        // 读取选项名称
        size_t name_start = pos;
        while (pos < buf_size && buf[pos] != '\0') {
            pos++;
        }
        if (pos >= buf_size) break;

        size_t name_len = pos - name_start;
        if (name_len == 0) break;
        pos++; // 跳过null终止符

        // 读取选项值
        size_t value_start = pos;
        while (pos < buf_size && buf[pos] != '\0') {
            pos++;
        }
        if (pos >= buf_size) break;

        size_t value_len = pos - value_start;
        pos++; // 跳过null终止符

        // 创建选项节点
        TftpOption* opt = (TftpOption*)DEC_MALLOC_CAT(sizeof(TftpOption), MEM_CATEGORY_TFTP_DECODER);
        if (!opt) break;
        memset(opt, 0, sizeof(TftpOption));

        opt->name = (char*)DEC_MALLOC_CAT(name_len + 1, MEM_CATEGORY_TFTP_DECODER);
        if (opt->name) {
            memcpy(opt->name, buf + name_start, name_len);
            opt->name[name_len] = '\0';
        }

        opt->value = (char*)DEC_MALLOC_CAT(value_len + 1, MEM_CATEGORY_TFTP_DECODER);
        if (opt->value) {
            memcpy(opt->value, buf + value_start, value_len);
            opt->value[value_len] = '\0';
        }

        opt->next = NULL;
        if (tail) {
            tail->next = opt;
        } else {
            data->message.request.options = opt;
        }
        tail = opt;

        LANG_PRINT("  Option: %s = %s\n", "  选项: %s = %s\n",
                   opt->name ? opt->name : "", opt->value ? opt->value : "");
    }

    data->offset = pos;
    data->state = TFTP_STATE_COMPLETE;
    return true;
}

// 处理DATA数据包
static bool handle_data(TftpDecoderData* data) {
    // 需要至少2字节来读取块编号
    if (data->buffer_size - data->offset < 2) {
        return false; // 需要更多数据
    }

    data->message.data.block_num = read_uint16_be(data->buffer + data->offset);
    data->offset += 2;
    data->current_block = data->message.data.block_num;

    // 剩余数据为数据内容（最多blksize字节）
    size_t remaining = data->buffer_size - data->offset;
    size_t data_len = remaining;
    if (data_len > data->negotiated_blksize) {
        data_len = data->negotiated_blksize;
    }

    if (data_len > 0) {
        data->message.data.data = (uint8_t*)DEC_MALLOC_CAT(data_len, MEM_CATEGORY_TFTP_DECODER);
        if (!data->message.data.data) {
            data->state = TFTP_STATE_ERROR_STATE;
            return false;
        }
        memcpy(data->message.data.data, data->buffer + data->offset, data_len);
        data->message.data.data_len = data_len;
        data->offset += data_len;
    } else {
        data->message.data.data = NULL;
        data->message.data.data_len = 0;
    }

    data->transfer_size += data_len;

    LANG_PRINT("  Block #%u, %zu bytes\n", "  块 #%u, %zu 字节\n",
               data->message.data.block_num, data_len);

    data->state = TFTP_STATE_COMPLETE;
    return true;
}

// 处理ACK确认包
static bool handle_ack(TftpDecoderData* data) {
    // 需要至少2字节来读取块编号
    if (data->buffer_size - data->offset < 2) {
        return false; // 需要更多数据
    }

    data->message.ack.block_num = read_uint16_be(data->buffer + data->offset);
    data->offset += 2;

    LANG_PRINT("  ACK Block #%u\n", "  确认块 #%u\n",
               data->message.ack.block_num);

    data->state = TFTP_STATE_COMPLETE;
    return true;
}

// 处理ERROR错误包
static bool handle_error(TftpDecoderData* data) {
    // 需要至少2字节来读取错误码
    if (data->buffer_size - data->offset < 2) {
        return false; // 需要更多数据
    }

    data->message.error.error_code = read_uint16_be(data->buffer + data->offset);
    data->offset += 2;
    data->error_count++;

    // 读取null终止的错误消息
    const uint8_t* buf = data->buffer;
    size_t buf_size = data->buffer_size;
    size_t pos = data->offset;
    size_t msg_start = pos;

    while (pos < buf_size && buf[pos] != '\0') {
        pos++;
    }
    if (pos >= buf_size) {
        return false; // 需要更多数据
    }

    size_t msg_len = pos - msg_start;
    data->message.error.error_msg = (char*)DEC_MALLOC_CAT(msg_len + 1, MEM_CATEGORY_TFTP_DECODER);
    if (data->message.error.error_msg) {
        memcpy(data->message.error.error_msg, buf + msg_start, msg_len);
        data->message.error.error_msg[msg_len] = '\0';
    }
    pos++; // 跳过null终止符
    data->offset = pos;

    LANG_PRINT("  Error %u (%s): %s\n", "  错误 %u (%s): %s\n",
               data->message.error.error_code,
               get_error_name(data->message.error.error_code),
               data->message.error.error_msg ? data->message.error.error_msg : "");

    data->state = TFTP_STATE_COMPLETE;
    return true;
}

// 处理OACK选项确认包
static bool handle_oack(TftpDecoderData* data) {
    const uint8_t* buf = data->buffer;
    size_t buf_size = data->buffer_size;
    size_t pos = data->offset;

    data->message.oack.options = NULL;
    TftpOption* tail = NULL;

    // 读取选项 name\0value\0 对
    while (pos < buf_size) {
        // 读取选项名称
        size_t name_start = pos;
        while (pos < buf_size && buf[pos] != '\0') {
            pos++;
        }
        if (pos >= buf_size) break;

        size_t name_len = pos - name_start;
        if (name_len == 0) break;
        pos++; // 跳过null终止符

        // 读取选项值
        size_t value_start = pos;
        while (pos < buf_size && buf[pos] != '\0') {
            pos++;
        }
        if (pos >= buf_size) break;

        size_t value_len = pos - value_start;
        pos++; // 跳过null终止符

        // 创建选项节点
        TftpOption* opt = (TftpOption*)DEC_MALLOC_CAT(sizeof(TftpOption), MEM_CATEGORY_TFTP_DECODER);
        if (!opt) break;
        memset(opt, 0, sizeof(TftpOption));

        opt->name = (char*)DEC_MALLOC_CAT(name_len + 1, MEM_CATEGORY_TFTP_DECODER);
        if (opt->name) {
            memcpy(opt->name, buf + name_start, name_len);
            opt->name[name_len] = '\0';
        }

        opt->value = (char*)DEC_MALLOC_CAT(value_len + 1, MEM_CATEGORY_TFTP_DECODER);
        if (opt->value) {
            memcpy(opt->value, buf + value_start, value_len);
            opt->value[value_len] = '\0';
        }

        opt->next = NULL;
        if (tail) {
            tail->next = opt;
        } else {
            data->message.oack.options = opt;
        }
        tail = opt;

        LANG_PRINT("  OACK Option: %s = %s\n", "  OACK选项: %s = %s\n",
                   opt->name ? opt->name : "", opt->value ? opt->value : "");

        // 更新协商的块大小
        if (opt->name && strcmp(opt->name, TFTP_OPT_BLKSIZE) == 0 && opt->value) {
            int blksize = atoi(opt->value);
            if (blksize > 0 && blksize <= 65464) {
                data->negotiated_blksize = (uint16_t)blksize;
            }
        }
    }

    data->offset = pos;
    data->state = TFTP_STATE_COMPLETE;
    return true;
}

// 处理完成状态
static bool handle_complete(TftpDecoderData* data) {
    LANG_PRINT("TFTP message parsed successfully\n", "TFTP消息解析成功\n");
    return false;
}

// 处理错误状态
static bool handle_error_state(TftpDecoderData* data) {
    data->error_count++;
    LANG_PRINT("TFTP parsing error\n", "TFTP解析错误\n");
    return false;
}
