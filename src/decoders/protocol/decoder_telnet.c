#include "decoders/protocol/decoder_telnet.h"
#include "decoder_internal.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// 前向声明
static bool telnet_init(Decoder* decoder);
static void telnet_reset(Decoder* decoder);
static size_t telnet_decode(Decoder* decoder, const uint8_t* data, size_t len,
                            bool is_final, uint8_t* out, size_t out_size);
static const char* telnet_get_protocol(Decoder* decoder);

// 状态处理函数
static bool handle_data(TelnetDecoderData* data);
static bool handle_iac(TelnetDecoderData* data);
static bool handle_command(TelnetDecoderData* data);
static bool handle_subnegotiation(TelnetDecoderData* data);
static bool handle_complete(TelnetDecoderData* data);
static bool handle_error(TelnetDecoderData* data);

// 辅助函数
static const char* get_command_name(uint8_t cmd);
static const char* get_option_name(uint8_t opt);
static void free_commands(TelnetCommand* cmd);
static void free_suboptions(TelnetSuboption* sub);

// 状态机映射表
static const TelnetStateMachineEntry g_state_machine[] = {
    {TELNET_STATE_DATA,            handle_data},
    {TELNET_STATE_IAC,             handle_iac},
    {TELNET_STATE_COMMAND,         handle_command},
    {TELNET_STATE_SUBNEGOTIATION,  handle_subnegotiation},
    {TELNET_STATE_COMPLETE,        handle_complete},
    {TELNET_STATE_ERROR,           handle_error},
};

// ============================================================
// 辅助函数: 获取命令名称
// ============================================================
static const char* get_command_name(uint8_t cmd) {
    switch (cmd) {
        case TELNET_SE:   return "SE";
        case TELNET_NOP:  return "NOP";
        case TELNET_DM:   return "DM";
        case TELNET_BRK:  return "BRK";
        case TELNET_IP:   return "IP";
        case TELNET_AO:   return "AO";
        case TELNET_AYT:  return "AYT";
        case TELNET_EC:   return "EC";
        case TELNET_EL:   return "EL";
        case TELNET_GA:   return "GA";
        case TELNET_SB:   return "SB";
        case TELNET_WILL: return "WILL";
        case TELNET_WONT: return "WONT";
        case TELNET_DO:   return "DO";
        case TELNET_DONT: return "DONT";
        case TELNET_IAC:  return "IAC";
        default:          return "UNKNOWN";
    }
}

// 辅助函数: 获取选项名称
static const char* get_option_name(uint8_t opt) {
    switch (opt) {
        case TELNET_OPT_BINARY:         return "Binary";
        case TELNET_OPT_ECHO:           return "Echo";
        case TELNET_OPT_RECONNECTION:   return "Reconnection";
        case TELNET_OPT_SGA:            return "Suppress Go Ahead";
        case TELNET_OPT_NAMS:           return "Approx Message Size";
        case TELNET_OPT_STATUS:         return "Status";
        case TELNET_OPT_TIMING_MARK:    return "Timing Mark";
        case TELNET_OPT_NAOCRD:         return "Output CR Disposition";
        case TELNET_OPT_NAOHTS:         return "Output Horiz Tabstops";
        case TELNET_OPT_NAOHTD:         return "Output Horiz Tab Disp";
        case TELNET_OPT_NAOFFD:         return "Output Formfeed Disp";
        case TELNET_OPT_NAOVTS:         return "Output Vert Tabstops";
        case TELNET_OPT_NAOVTD:         return "Output Vert Tab Disp";
        case TELNET_OPT_NAOLFD:         return "Output LF Disposition";
        case TELNET_OPT_EXTENDED_ASCII:  return "Extended ASCII";
        case TELNET_OPT_LOGOUT:         return "Logout";
        case TELNET_OPT_TERMINAL_TYPE:  return "Terminal Type";
        case TELNET_OPT_NAWS:           return "Window Size";
        case TELNET_OPT_TERMINAL_SPEED: return "Terminal Speed";
        case TELNET_OPT_FLOW_CONTROL:   return "Flow Control";
        case TELNET_OPT_LINEMODE:       return "Linemode";
        case TELNET_OPT_AUTHENTICATION: return "Authentication";
        case TELNET_OPT_ENCRYPTION:     return "Encryption";
        case TELNET_OPT_NEW_ENVIRON:    return "New Environment";
        default:                         return "Unknown";
    }
}

// 释放命令链表
static void free_commands(TelnetCommand* cmd) {
    while (cmd) {
        TelnetCommand* next = cmd->next;
        DEC_FREE_CAT(cmd);
        cmd = next;
    }
}

// 释放子协商链表
static void free_suboptions(TelnetSuboption* sub) {
    while (sub) {
        TelnetSuboption* next = sub->next;
        if (sub->data) DEC_FREE_CAT(sub->data);
        DEC_FREE_CAT(sub);
        sub = next;
    }
}

// ============================================================
// 创建TELNET解码器
// ============================================================
Decoder* telnet_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_TELNET_DECODER);
    if (!decoder) return NULL;

    TelnetDecoderData* data = (TelnetDecoderData*)DEC_MALLOC_CAT(sizeof(TelnetDecoderData), MEM_CATEGORY_TELNET_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(decoder, 0, sizeof(Decoder));
    memset(data, 0, sizeof(TelnetDecoderData));
    strncpy(data->protocol, "telnet", sizeof(data->protocol) - 1);

    decoder->private_data = data;
    decoder->init = telnet_init;
    decoder->reset = telnet_reset;
    decoder->decode = telnet_decode;
    decoder->get_protocol = telnet_get_protocol;

    decoder->mem_category = MEM_CATEGORY_TELNET_DECODER;
    return decoder;
}

// ============================================================
// 初始化TELNET解码器
// ============================================================
static bool telnet_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;

    TelnetDecoderData* data = (TelnetDecoderData*)decoder->private_data;

    // 分配主缓冲区
    data->buffer_capacity = 8192;
    data->buffer = (uint8_t*)DEC_MALLOC(decoder, data->buffer_capacity);
    if (!data->buffer) return false;

    // 分配子协商临时缓冲区
    data->sub_buffer_capacity = 256;
    data->sub_buffer = (uint8_t*)DEC_MALLOC(decoder, data->sub_buffer_capacity);
    if (!data->sub_buffer) {
        DEC_FREE(decoder, data->buffer);
        data->buffer = NULL;
        return false;
    }

    // 分配普通数据缓冲区
    data->data_buffer_capacity = 4096;
    data->data_buffer = (uint8_t*)DEC_MALLOC(decoder, data->data_buffer_capacity);
    if (!data->data_buffer) {
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data->sub_buffer);
        data->buffer = NULL;
        data->sub_buffer = NULL;
        return false;
    }

    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = TELNET_STATE_DATA;
    data->offset = 0;

    data->commands = NULL;
    data->suboptions = NULL;
    data->sub_buffer_size = 0;
    data->current_sub_option = 0;
    data->data_buffer_size = 0;

    data->command_count = 0;
    data->suboption_count = 0;
    data->data_bytes = 0;
    data->error_count = 0;

    LANG_PRINT("TELNET decoder initialized\n", "TELNET解码器已初始化\n");
    return true;
}

// ============================================================
// 重置TELNET解码器
// ============================================================
static void telnet_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;

    TelnetDecoderData* data = (TelnetDecoderData*)decoder->private_data;

    // 释放命令和子协商链表
    free_commands(data->commands);
    free_suboptions(data->suboptions);

    data->commands = NULL;
    data->suboptions = NULL;

    data->buffer_size = 0;
    data->state = TELNET_STATE_DATA;
    data->offset = 0;

    data->sub_buffer_size = 0;
    data->current_sub_option = 0;
    data->data_buffer_size = 0;

    LANG_PRINT("TELNET decoder reset\n", "TELNET解码器已重置\n");
}

// ============================================================
// 获取协议名称
// ============================================================
static const char* telnet_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "unknown";
    TelnetDecoderData* data = (TelnetDecoderData*)decoder->private_data;
    return data->protocol;
}

// ============================================================
// TELNET解码主函数
// ============================================================
static size_t telnet_decode(Decoder* decoder, const uint8_t* input, size_t len,
                            bool is_final, uint8_t* out, size_t out_size) {
    if (!decoder || !decoder->private_data || !input) return 0;

    TelnetDecoderData* data = (TelnetDecoderData*)decoder->private_data;

    // 追加数据到缓冲区
    if (data->buffer_size + len > data->buffer_capacity) {
        size_t new_capacity = data->buffer_capacity * 2;
        while (new_capacity < data->buffer_size + len) {
            new_capacity *= 2;
        }
        uint8_t* new_buffer = (uint8_t*)DEC_REALLOC(decoder, data->buffer, new_capacity);
        if (!new_buffer) {
            data->state = TELNET_STATE_ERROR;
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
           data->state != TELNET_STATE_COMPLETE &&
           data->state != TELNET_STATE_ERROR) {
        TelnetStateHandler handler = NULL;
        for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
            if (g_state_machine[i].state == data->state) {
                handler = g_state_machine[i].handler;
                break;
            }
        }

        if (handler) {
            continue_processing = handler(data);
        } else {
            data->state = TELNET_STATE_ERROR;
            break;
        }
    }

    // 如果解析完成且为最终数据，重置状态
    if (data->state == TELNET_STATE_COMPLETE && is_final) {
        telnet_reset(decoder);
    }

    return 0;
}

// ============================================================
// 状态处理: DATA - 扫描普通数据字节
// ============================================================
static bool handle_data(TelnetDecoderData* data) {
    while (data->offset < data->buffer_size) {
        uint8_t byte = data->buffer[data->offset];

        if (byte == TELNET_IAC) {
            // 遇到IAC，先输出已收集的数据字节数
            if (data->data_buffer_size > 0) {
                LANG_PRINT("TELNET: %zu data bytes\n",
                           "TELNET: %zu 字节数据\n",
                           data->data_buffer_size);
                data->data_bytes += (uint32_t)data->data_buffer_size;
                data->data_buffer_size = 0;
            }
            data->offset++;
            data->state = TELNET_STATE_IAC;
            return true;
        }

        // 普通数据字节，追加到data_buffer
        if (data->data_buffer_size < data->data_buffer_capacity) {
            data->data_buffer[data->data_buffer_size++] = byte;
        }
        data->offset++;
    }

    // 缓冲区扫描完毕，输出剩余数据字节
    if (data->data_buffer_size > 0) {
        LANG_PRINT("TELNET: %zu data bytes\n",
                   "TELNET: %zu 字节数据\n",
                   data->data_buffer_size);
        data->data_bytes += (uint32_t)data->data_buffer_size;
        data->data_buffer_size = 0;
    }

    return false; // 需要更多数据
}

// ============================================================
// 状态处理: IAC - 解析IAC后的命令字节
// ============================================================
static bool handle_iac(TelnetDecoderData* data) {
    if (data->offset >= data->buffer_size) {
        return false; // 需要更多数据
    }

    uint8_t cmd = data->buffer[data->offset];
    data->offset++;

    // IAC IAC -> 转义的0xFF数据字节
    if (cmd == TELNET_IAC) {
        if (data->data_buffer_size < data->data_buffer_capacity) {
            data->data_buffer[data->data_buffer_size++] = 0xFF;
        }
        data->state = TELNET_STATE_DATA;
        return true;
    }

    // SB -> 子协商开始
    if (cmd == TELNET_SB) {
        if (data->offset >= data->buffer_size) {
            return false; // 需要更多数据来读取选项字节
        }
        data->current_sub_option = data->buffer[data->offset];
        data->offset++;
        data->sub_buffer_size = 0;
        data->state = TELNET_STATE_SUBNEGOTIATION;
        return true;
    }

    // WILL/WONT/DO/DONT -> 需要读取选项字节
    if (cmd >= TELNET_WILL && cmd <= TELNET_DONT) {
        // 保存命令字节到sub_buffer临时存储，用于handle_command读取
        data->current_sub_option = cmd; // 临时借用存储命令字节
        data->state = TELNET_STATE_COMMAND;
        return true;
    }

    // 其他单字节命令: NOP, DM, BRK, IP, AO, AYT, EC, EL, GA
    {
        TelnetCommand* node = (TelnetCommand*)DEC_MALLOC_CAT(sizeof(TelnetCommand), MEM_CATEGORY_TELNET_DECODER);
        if (!node) {
            data->state = TELNET_STATE_ERROR;
            return false;
        }
        node->command = cmd;
        node->option = 0;
        node->next = data->commands;
        data->commands = node;
        data->command_count++;

        LANG_PRINT("TELNET: Command %s\n",
                   "TELNET: 命令 %s\n",
                   get_command_name(cmd));

        data->state = TELNET_STATE_DATA;
        return true;
    }
}

// ============================================================
// 状态处理: COMMAND - 读取选项字节 (WILL/WONT/DO/DONT)
// ============================================================
static bool handle_command(TelnetDecoderData* data) {
    if (data->offset >= data->buffer_size) {
        return false; // 需要更多数据
    }

    uint8_t cmd = data->current_sub_option; // 从handle_iac传递的命令字节
    uint8_t option = data->buffer[data->offset];
    data->offset++;

    // 创建命令节点
    TelnetCommand* node = (TelnetCommand*)DEC_MALLOC_CAT(sizeof(TelnetCommand), MEM_CATEGORY_TELNET_DECODER);
    if (!node) {
        data->state = TELNET_STATE_ERROR;
        return false;
    }
    node->command = cmd;
    node->option = option;
    node->next = data->commands;
    data->commands = node;
    data->command_count++;

    LANG_PRINT("TELNET: %s %s (option %u)\n",
               "TELNET: %s %s (选项 %u)\n",
               get_command_name(cmd), get_option_name(option), (unsigned)option);

    data->state = TELNET_STATE_DATA;
    return true;
}

// ============================================================
// 状态处理: SUBNEGOTIATION - 读取子协商数据直到IAC SE
// ============================================================
static bool handle_subnegotiation(TelnetDecoderData* data) {
    while (data->offset < data->buffer_size) {
        uint8_t byte = data->buffer[data->offset];

        // 检测IAC SE序列
        if (byte == TELNET_IAC) {
            // 需要查看下一个字节
            if (data->offset + 1 >= data->buffer_size) {
                return false; // 需要更多数据
            }

            uint8_t next_byte = data->buffer[data->offset + 1];

            if (next_byte == TELNET_SE) {
                // 子协商结束，创建子协商节点
                data->offset += 2; // 跳过IAC SE

                TelnetSuboption* node = (TelnetSuboption*)DEC_MALLOC_CAT(sizeof(TelnetSuboption), MEM_CATEGORY_TELNET_DECODER);
                if (!node) {
                    data->state = TELNET_STATE_ERROR;
                    return false;
                }
                node->option = data->current_sub_option;
                node->data_len = data->sub_buffer_size;
                node->next = data->suboptions;

                if (data->sub_buffer_size > 0) {
                    node->data = (uint8_t*)DEC_MALLOC_CAT(data->sub_buffer_size, MEM_CATEGORY_TELNET_DECODER);
                    if (!node->data) {
                        DEC_FREE_CAT(node);
                        data->state = TELNET_STATE_ERROR;
                        return false;
                    }
                    memcpy(node->data, data->sub_buffer, data->sub_buffer_size);
                } else {
                    node->data = NULL;
                }

                data->suboptions = node;
                data->suboption_count++;
                data->sub_buffer_size = 0;

                LANG_PRINT("TELNET: Subnegotiation %s (%u), %zu bytes\n",
                           "TELNET: 子协商 %s (%u), %zu 字节\n",
                           get_option_name(data->current_sub_option),
                           (unsigned)data->current_sub_option,
                           node->data_len);

                data->state = TELNET_STATE_DATA;
                return true;
            }

            if (next_byte == TELNET_IAC) {
                // IAC IAC在子协商中表示转义的0xFF
                if (data->sub_buffer_size < data->sub_buffer_capacity) {
                    data->sub_buffer[data->sub_buffer_size++] = 0xFF;
                }
                data->offset += 2;
                continue;
            }

            // 其他IAC序列在子协商中不应出现，视为错误
            data->state = TELNET_STATE_ERROR;
            return false;
        }

        // 普通子协商数据字节
        if (data->sub_buffer_size < data->sub_buffer_capacity) {
            data->sub_buffer[data->sub_buffer_size++] = byte;
        }
        data->offset++;
    }

    return false; // 需要更多数据
}

// ============================================================
// 状态处理: COMPLETE - 解析完成
// ============================================================
static bool handle_complete(TelnetDecoderData* data) {
    LANG_PRINT("TELNET: Parsing complete, %u commands, %u suboptions, %u data bytes\n",
               "TELNET: 解析完成, %u 个命令, %u 个子协商, %u 字节数据\n",
               data->command_count, data->suboption_count, data->data_bytes);
    return false;
}

// ============================================================
// 状态处理: ERROR - 错误状态
// ============================================================
static bool handle_error(TelnetDecoderData* data) {
    data->error_count++;
    LANG_PRINT("TELNET: Parsing error (total errors: %u)\n",
               "TELNET: 解析错误 (累计错误: %u)\n",
               data->error_count);
    return false;
}
