#include "decoders/protocol/decoder_dhcp.h"
#include "decoder_internal.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

// 前向声明
static bool dhcp_init(Decoder* decoder);
static void dhcp_reset(Decoder* decoder);
static size_t dhcp_decode(Decoder* decoder, const uint8_t* data, size_t len,
                          bool is_final, uint8_t* out, size_t out_size);
static const char* dhcp_get_protocol(Decoder* decoder);

// 状态处理函数
static bool handle_header(DhcpDecoderData* data);
static bool handle_options(DhcpDecoderData* data);
static bool handle_complete(DhcpDecoderData* data);
static bool handle_error(DhcpDecoderData* data);

// 辅助函数
static uint16_t read_uint16_be(const uint8_t* data);
static uint32_t read_uint32_be(const uint8_t* data);
static const char* get_msg_type_name(uint8_t type);
static void ip_to_string(uint32_t ip, char* buf, size_t buf_size);
static void free_options(DhcpOption* opt);

// 状态机映射表
static const DhcpStateMachineEntry g_state_machine[] = {
    {DHCP_STATE_HEADER,   handle_header},
    {DHCP_STATE_OPTIONS,  handle_options},
    {DHCP_STATE_COMPLETE, handle_complete},
    {DHCP_STATE_ERROR,    handle_error},
};

// 创建DHCP解码器
Decoder* dhcp_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_DHCP_DECODER);
    if (!decoder) return NULL;

    DhcpDecoderData* data = (DhcpDecoderData*)DEC_MALLOC_CAT(sizeof(DhcpDecoderData), MEM_CATEGORY_DHCP_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(decoder, 0, sizeof(Decoder));
    memset(data, 0, sizeof(DhcpDecoderData));
    strncpy(data->protocol, "dhcp", sizeof(data->protocol) - 1);

    decoder->private_data = data;
    decoder->init = dhcp_init;
    decoder->reset = dhcp_reset;
    decoder->decode = dhcp_decode;
    decoder->get_protocol = dhcp_get_protocol;

    decoder->mem_category = MEM_CATEGORY_DHCP_DECODER;
    return decoder;
}

static bool dhcp_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;

    DhcpDecoderData* data = (DhcpDecoderData*)decoder->private_data;
    data->buffer_capacity = 2048;
    data->buffer = (uint8_t*)DEC_MALLOC(decoder, data->buffer_capacity);
    if (!data->buffer) return false;

    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = DHCP_STATE_HEADER;
    data->offset = 0;
    data->msg_type = 0;

    memset(&data->message, 0, sizeof(DhcpMessage));

    data->discover_count = 0;
    data->offer_count = 0;
    data->request_count = 0;
    data->ack_count = 0;
    data->nak_count = 0;
    data->error_count = 0;

    LANG_PRINT("DHCP decoder initialized\n", "DHCP解码器已初始化\n");
    return true;
}

static void dhcp_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;

    DhcpDecoderData* data = (DhcpDecoderData*)decoder->private_data;

    // 释放选项链表
    free_options(data->message.options);
    data->message.options = NULL;

    data->buffer_size = 0;
    data->state = DHCP_STATE_HEADER;
    data->offset = 0;
    data->msg_type = 0;

    memset(&data->message.header, 0, sizeof(DhcpHeader));

    LANG_PRINT("DHCP decoder reset\n", "DHCP解码器已重置\n");
}

static const char* dhcp_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "unknown";
    DhcpDecoderData* data = (DhcpDecoderData*)decoder->private_data;
    return data->protocol;
}

static size_t dhcp_decode(Decoder* decoder, const uint8_t* input, size_t len,
                          bool is_final, uint8_t* out, size_t out_size) {
    if (!decoder || !decoder->private_data || !input) return 0;

    DhcpDecoderData* data = (DhcpDecoderData*)decoder->private_data;

    // 追加数据到缓冲区
    if (data->buffer_size + len > data->buffer_capacity) {
        size_t new_capacity = data->buffer_capacity * 2;
        while (new_capacity < data->buffer_size + len) {
            new_capacity *= 2;
        }
        uint8_t* new_buffer = (uint8_t*)DEC_REALLOC(decoder, data->buffer, new_capacity);
        if (!new_buffer) {
            data->state = DHCP_STATE_ERROR;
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
           data->state != DHCP_STATE_COMPLETE &&
           data->state != DHCP_STATE_ERROR) {
        DhcpStateHandler handler = NULL;
        for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
            if (g_state_machine[i].state == data->state) {
                handler = g_state_machine[i].handler;
                break;
            }
        }

        if (handler) {
            continue_processing = handler(data);
        } else {
            data->state = DHCP_STATE_ERROR;
            break;
        }
    }

    // 如果解析完成，重置状态以处理下一个消息
    if (data->state == DHCP_STATE_COMPLETE && is_final) {
        dhcp_reset(decoder);
    }

    return 0;
}

// 读取16位大端整数
static uint16_t read_uint16_be(const uint8_t* data) {
    return (uint16_t)((data[0] << 8) | data[1]);
}

// 读取32位大端整数
static uint32_t read_uint32_be(const uint8_t* data) {
    return (uint32_t)((data[0] << 24) | (data[1] << 16) | (data[2] << 8) | data[3]);
}

// 获取DHCP消息类型名称
static const char* get_msg_type_name(uint8_t type) {
    switch (type) {
        case DHCP_MSG_DISCOVER: return "DISCOVER";
        case DHCP_MSG_OFFER:    return "OFFER";
        case DHCP_MSG_REQUEST:  return "REQUEST";
        case DHCP_MSG_DECLINE:  return "DECLINE";
        case DHCP_MSG_ACK:      return "ACK";
        case DHCP_MSG_NAK:      return "NAK";
        case DHCP_MSG_RELEASE:  return "RELEASE";
        case DHCP_MSG_INFORM:   return "INFORM";
        default:                return "UNKNOWN";
    }
}

// 将uint32_t IP地址转换为点分十进制字符串
static void ip_to_string(uint32_t ip, char* buf, size_t buf_size) {
    snprintf(buf, buf_size, "%u.%u.%u.%u",
             (ip >> 24) & 0xFF,
             (ip >> 16) & 0xFF,
             (ip >> 8) & 0xFF,
             ip & 0xFF);
}

// 释放选项链表
static void free_options(DhcpOption* opt) {
    while (opt) {
        DhcpOption* next = opt->next;
        if (opt->data) DEC_FREE_CAT(opt->data);
        DEC_FREE_CAT(opt);
        opt = next;
    }
}

// 处理DHCP头部 (236字节)
static bool handle_header(DhcpDecoderData* data) {
    if (data->buffer_size < DHCP_HEADER_SIZE) {
        return false; // 需要更多数据
    }

    const uint8_t* buf = data->buffer;
    DhcpHeader* hdr = &data->message.header;

    hdr->op    = buf[0];
    hdr->htype = buf[1];
    hdr->hlen  = buf[2];
    hdr->hops  = buf[3];
    hdr->xid   = read_uint32_be(buf + 4);
    hdr->secs  = read_uint16_be(buf + 8);
    hdr->flags = read_uint16_be(buf + 10);
    hdr->ciaddr = read_uint32_be(buf + 12);
    hdr->yiaddr = read_uint32_be(buf + 16);
    hdr->siaddr = read_uint32_be(buf + 20);
    hdr->giaddr = read_uint32_be(buf + 24);
    memcpy(hdr->chaddr, buf + 28, 16);
    memcpy(hdr->sname, buf + 44, 64);
    memcpy(hdr->file, buf + 108, 128);
    hdr->magic_cookie = read_uint32_be(buf + 236 - 4);

    // 验证魔术饼干
    if (hdr->magic_cookie != DHCP_MAGIC_COOKIE) {
        LANG_PRINT("DHCP: Invalid magic cookie: 0x%08X\n",
                   "DHCP: 无效的魔术饼干: 0x%08X\n", hdr->magic_cookie);
        data->state = DHCP_STATE_ERROR;
        return false;
    }

    // 打印头部信息
    char ciaddr_str[16], yiaddr_str[16], siaddr_str[16], giaddr_str[16];
    ip_to_string(hdr->ciaddr, ciaddr_str, sizeof(ciaddr_str));
    ip_to_string(hdr->yiaddr, yiaddr_str, sizeof(yiaddr_str));
    ip_to_string(hdr->siaddr, siaddr_str, sizeof(siaddr_str));
    ip_to_string(hdr->giaddr, giaddr_str, sizeof(giaddr_str));

    LANG_PRINT("DHCP Header: op=%u, xid=0x%08X\n",
               "DHCP头部: op=%u, xid=0x%08X\n",
               hdr->op, hdr->xid);
    LANG_PRINT("  Client IP: %s, Your IP: %s\n",
               "  客户端IP: %s, 你的IP: %s\n",
               ciaddr_str, yiaddr_str);
    LANG_PRINT("  Server IP: %s, Gateway IP: %s\n",
               "  服务器IP: %s, 网关IP: %s\n",
               siaddr_str, giaddr_str);
    LANG_PRINT("  Client MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
               "  客户端MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
               hdr->chaddr[0], hdr->chaddr[1], hdr->chaddr[2],
               hdr->chaddr[3], hdr->chaddr[4], hdr->chaddr[5]);

    data->offset = DHCP_HEADER_SIZE;
    data->state = DHCP_STATE_OPTIONS;
    return true;
}

// 处理DHCP选项
static bool handle_options(DhcpDecoderData* data) {
    while (data->offset < data->buffer_size) {
        uint8_t code = data->buffer[data->offset];

        // 填充选项 - 跳过
        if (code == DHCP_OPT_PAD) {
            data->offset++;
            continue;
        }

        // 结束选项
        if (code == DHCP_OPT_END) {
            data->offset++;
            LANG_PRINT("  Option: END (255)\n", "  选项: 结束 (255)\n");
            data->state = DHCP_STATE_COMPLETE;
            return true;
        }

        // 需要至少2字节 (code + length)
        if (data->offset + 1 >= data->buffer_size) {
            return false; // 需要更多数据
        }

        uint8_t length = data->buffer[data->offset + 1];

        // 检查数据是否足够
        if (data->offset + 2 + length > data->buffer_size) {
            return false; // 需要更多数据
        }

        // 创建选项节点
        DhcpOption* opt = (DhcpOption*)DEC_MALLOC_CAT(sizeof(DhcpOption), MEM_CATEGORY_DHCP_DECODER);
        if (!opt) {
            data->state = DHCP_STATE_ERROR;
            return false;
        }
        memset(opt, 0, sizeof(DhcpOption));

        opt->code = code;
        opt->length = length;

        if (length > 0) {
            opt->data = (uint8_t*)DEC_MALLOC_CAT(length, MEM_CATEGORY_DHCP_DECODER);
            if (!opt->data) {
                DEC_FREE_CAT(opt);
                data->state = DHCP_STATE_ERROR;
                return false;
            }
            memcpy(opt->data, data->buffer + data->offset + 2, length);
        }

        // 添加到链表尾部
        opt->next = data->message.options;
        data->message.options = opt;

        // 如果是消息类型选项(53)，记录并更新统计
        if (code == DHCP_OPT_MSG_TYPE && length >= 1) {
            data->msg_type = opt->data[0];
            switch (data->msg_type) {
                case DHCP_MSG_DISCOVER: data->discover_count++; break;
                case DHCP_MSG_OFFER:    data->offer_count++;    break;
                case DHCP_MSG_REQUEST:  data->request_count++;  break;
                case DHCP_MSG_ACK:      data->ack_count++;      break;
                case DHCP_MSG_NAK:      data->nak_count++;      break;
                default: break;
            }
            LANG_PRINT("  Option %u: Message Type = %s (%u)\n",
                       "  选项 %u: 消息类型 = %s (%u)\n",
                       code, get_msg_type_name(data->msg_type), data->msg_type);
        } else {
            LANG_PRINT("  Option %u: length=%u\n",
                       "  选项 %u: 长度=%u\n",
                       code, length);
        }

        data->offset += 2 + length;
    }

    return false; // 需要更多数据
}

// 处理完成状态
static bool handle_complete(DhcpDecoderData* data) {
    LANG_PRINT("DHCP message parsed: type=%s, xid=0x%08X, total=%zu bytes\n",
               "DHCP消息解析完成: 类型=%s, xid=0x%08X, 共%zu字节\n",
               get_msg_type_name(data->msg_type),
               data->message.header.xid,
               data->total_bytes);
    return false;
}

// 处理错误状态
static bool handle_error(DhcpDecoderData* data) {
    data->error_count++;
    LANG_PRINT("DHCP parsing error\n", "DHCP解析错误\n");
    return false;
}
