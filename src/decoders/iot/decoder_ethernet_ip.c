#include "decoders/iot/decoder_ethernet_ip.h"
#include "language_mode.h"
#include "memory_stats_helper.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static bool eip_init(Decoder* decoder);
static void eip_reset(Decoder* decoder);
static size_t eip_decode(Decoder* decoder, const uint8_t* data, size_t length,
                          bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* eip_get_protocol(Decoder* decoder);
static void eip_destroy(Decoder* decoder);

static bool handle_eip_encap_header(EthernetIpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_eip_command_data(EthernetIpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_eip_complete(EthernetIpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_eip_error(EthernetIpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

static void eip_expand_buffer(EthernetIpDecoderData* data, size_t needed_size, int mem_category);
static EipStateHandler eip_get_state_handler(EthernetIpState state);
static void eip_parse_command_data(EthernetIpDecoderData* data);

static uint16_t eip_read_u16_le(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
static uint32_t eip_read_u32_le(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static const EipStateMachineEntry g_eip_state_machine[] = {
    {EIP_STATE_ENCAP_HEADER, handle_eip_encap_header},
    {EIP_STATE_COMMAND_DATA, handle_eip_command_data},
    {EIP_STATE_COMPLETE,     handle_eip_complete},
    {EIP_STATE_ERROR,        handle_eip_error},
};

static const char* eip_command_name(uint16_t cmd) {
    switch (cmd) {
    case 0x0001: return "ListTargets";
    case 0x0004: return "ListServices";
    case 0x0063: return "ListIdentity";
    case 0x0064: return "ListInterfaces";
    case 0x0065: return "RegisterSession";
    case 0x0066: return "UnregisterSession";
    case 0x006F: return "SendRRData";
    case 0x0070: return "SendUnitData";
    case 0x0072: return "IndicateStatus";
    case 0x0073: return "Cancel";
    default:     return "Unknown";
    }
}

static const char* cip_service_name(uint8_t svc) {
    switch (svc & 0x7F) {
    case 0x01: return "Get Attribute All";
    case 0x02: return "Set Attribute All";
    case 0x03: return "Get Attribute List";
    case 0x04: return "Set Attribute List";
    case 0x05: return "Reset";
    case 0x06: return "Start";
    case 0x07: return "Stop";
    case 0x08: return "Create";
    case 0x09: return "Delete";
    case 0x0E: return "Get Attribute Single";
    case 0x10: return "Set Attribute Single";
    case 0x4B: return "Execute PCCC";
    case 0x4C: return "Read Modify Write";
    case 0x4D: return "Read Tag";
    case 0x4E: return "Write Tag";
    case 0x52: return "Read Tag Fragmented";
    case 0x53: return "Write Tag Fragmented";
    default:   return "Unknown";
    }
}

static void eip_expand_buffer(EthernetIpDecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;
    size_t new_cap = data->buffer_capacity * 2;
    if (new_cap < needed_size) new_cap = needed_size + 256;
    uint8_t* nb = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_cap, mem_category);
    if (nb) { data->buffer = nb; data->buffer_capacity = new_cap; }
}

static EipStateHandler eip_get_state_handler(EthernetIpState state) {
    for (size_t i = 0; i < sizeof(g_eip_state_machine) / sizeof(g_eip_state_machine[0]); i++) {
        if (g_eip_state_machine[i].state == state)
            return g_eip_state_machine[i].handler;
    }
    return handle_eip_error;
}

/* ============================================================ */
/* State handlers                                                */
/* ============================================================ */

static bool handle_eip_encap_header(EthernetIpDecoderData* data,
                                     const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (buffer_size - *offset < ETHERNET_IP_ENCAP_HEADER_SIZE) return false;

    const uint8_t* p = buffer + *offset;
    data->command = eip_read_u16_le(p);
    data->enc_length = eip_read_u16_le(p + 2);
    data->session_handle = eip_read_u32_le(p + 4);
    data->status = eip_read_u32_le(p + 8);
    /* skip sender_context[8] at offset 12 */
    data->options = eip_read_u32_le(p + 20);
    *offset += ETHERNET_IP_ENCAP_HEADER_SIZE;

    LANG_PRINT("  [EtherNet/IP] Command: %s (0x%04X), Length: %u\n",
               "[EtherNet/IP] 命令: %s (0x%04X), 长度: %u\n",
               eip_command_name(data->command), data->command, data->enc_length);
    LANG_PRINT("  [EtherNet/IP] Session: 0x%08X, Status: 0x%08X\n",
               "[EtherNet/IP] 会话: 0x%08X, 状态: 0x%08X\n",
               data->session_handle, data->status);

    if (data->command == 0x0065) data->register_count++;
    else if (data->command == 0x006F) data->sendrr_count++;

    data->cmd_data_received = 0;
    if (data->enc_length == 0) {
        data->frame_count++;
        data->state = EIP_STATE_COMPLETE;
    } else {
        /* Ensure cmd_data buffer */
        if (data->cmd_data_capacity < data->enc_length) {
            size_t new_cap = data->enc_length + 256;
            uint8_t* nb = (uint8_t*)DEC_REALLOC_CAT(data->cmd_data, new_cap, data->mem_category);
            if (nb) { data->cmd_data = nb; data->cmd_data_capacity = new_cap; }
        }
        data->state = EIP_STATE_COMMAND_DATA;
    }
    return true;
}

static bool handle_eip_command_data(EthernetIpDecoderData* data,
                                     const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    while (data->cmd_data_received < data->enc_length && *offset < buffer_size) {
        if (data->cmd_data_received < data->cmd_data_capacity)
            data->cmd_data[data->cmd_data_received] = buffer[*offset];
        data->cmd_data_received++;
        (*offset)++;
    }
    if (data->cmd_data_received < data->enc_length) return false;

    eip_parse_command_data(data);
    data->frame_count++;
    data->state = EIP_STATE_COMPLETE;
    return true;
}

static void eip_parse_command_data(EthernetIpDecoderData* data) {
    const uint8_t* d = data->cmd_data;
    size_t dlen = data->cmd_data_received;

    switch (data->command) {
    case 0x0065: /* RegisterSession */
        if (dlen >= 4) {
            uint16_t proto_ver = eip_read_u16_le(d);
            LANG_PRINT("  [EtherNet/IP] Register: Protocol Version=%u\n",
                       "[EtherNet/IP] 注册: 协议版本=%u\n", proto_ver);
        }
        break;
    case 0x006F: /* SendRRData */
    case 0x0070: /* SendUnitData */
        if (dlen >= 6) {
            LANG_PRINT("  [EtherNet/IP] Interface Handle: 0x%08X, Timeout: %u\n",
                       "[EtherNet/IP] 接口句柄: 0x%08X, 超时: %u\n",
                       eip_read_u32_le(d), eip_read_u16_le(d + 4));
        }
        /* Parse CPF items for CIP */
        if (dlen >= 8) {
            size_t pos = 6;
            data->cpf_item_count = eip_read_u16_le(d + pos);
            pos += 2;
            for (uint16_t i = 0; i < data->cpf_item_count && pos + 4 <= dlen; i++) {
                uint16_t type_id = eip_read_u16_le(d + pos);
                uint16_t item_len = eip_read_u16_le(d + pos + 2);
                pos += 4;
                if (type_id == 0x00B2 && item_len > 0 && pos < dlen) {
                    data->cip_service = d[pos];
                    LANG_PRINT("  [EtherNet/IP] CIP Service: %s (0x%02X)\n",
                               "[EtherNet/IP] CIP服务: %s (0x%02X)\n",
                               cip_service_name(data->cip_service), data->cip_service);
                    break;
                }
                pos += item_len;
            }
        }
        break;
    default:
        break;
    }
}

static bool handle_eip_complete(EthernetIpDecoderData* data,
                                 const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("  [EtherNet/IP] Frame #%u complete\n",
               "[EtherNet/IP] 帧 #%u 完成\n", data->frame_count);

    if (*offset < buffer_size) {
        data->state = EIP_STATE_ENCAP_HEADER;
        data->data_received = 0;
        data->cmd_data_received = 0;
        return true;
    }
    return true;
}

static bool handle_eip_error(EthernetIpDecoderData* data,
                              const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    (void)buffer; (void)buffer_size; (void)offset;
    LANG_PRINT_SIMPLE("  [EtherNet/IP] Error state\n", "[EtherNet/IP] 错误状态\n");
    data->error_count++;
    return false;
}

/* ============================================================ */
/* Decoder interface                                             */
/* ============================================================ */

Decoder* ethernet_ip_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_ETHERNET_IP_DECODER);
    if (!decoder) { return NULL; }

    EthernetIpDecoderData* d = (EthernetIpDecoderData*)DEC_MALLOC_CAT(sizeof(EthernetIpDecoderData), MEM_CATEGORY_ETHERNET_IP_DECODER);
    if (!d) { DEC_FREE_CAT(decoder); return NULL; }

    memset(d, 0, sizeof(EthernetIpDecoderData));
    strncpy(d->protocol, "ethernet_ip", sizeof(d->protocol) - 1);
    d->state = EIP_STATE_ENCAP_HEADER;
    d->mem_category = MEM_CATEGORY_ETHERNET_IP_DECODER;

    decoder->private_data = d;
    decoder->init = eip_init;
    decoder->reset = eip_reset;
    decoder->decode = eip_decode;
    decoder->get_protocol = eip_get_protocol;
    decoder->destroy = eip_destroy;
    decoder->get_metadata = NULL;
    decoder->free_metadata = NULL;
    decoder->mem_category = MEM_CATEGORY_ETHERNET_IP_DECODER;
    return decoder;
}

static bool eip_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    EthernetIpDecoderData* d = (EthernetIpDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = EIP_STATE_ENCAP_HEADER;
    d->data_received = 0;
    d->cmd_data_received = 0;
    d->frame_count = 0;
    d->error_count = 0;
    d->register_count = 0;
    d->sendrr_count = 0;
    return true;
}

static void eip_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    EthernetIpDecoderData* d = (EthernetIpDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = EIP_STATE_ENCAP_HEADER;
    d->data_received = 0;
    d->cmd_data_received = 0;
    d->frame_count = 0;
    d->error_count = 0;
    d->register_count = 0;
    d->sendrr_count = 0;
}

static size_t eip_decode(Decoder* decoder, const uint8_t* data, size_t length,
                          bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    (void)is_final; (void)output_buffer; (void)output_capacity;
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;
    EthernetIpDecoderData* d = (EthernetIpDecoderData*)decoder->private_data;

    d->total_bytes += length;
    eip_expand_buffer(d, d->buffer_size + length, decoder->mem_category);
    if (d->buffer_capacity < d->buffer_size + length) return 0;

    memcpy(d->buffer + d->buffer_size, data, length);
    d->buffer_size += length;

    size_t offset = 0;
    while (offset < d->buffer_size) {
        EipStateHandler handler = eip_get_state_handler(d->state);
        if (!handler) { d->state = EIP_STATE_ERROR; return 0; }

        bool success = handler(d, d->buffer, d->buffer_size, &offset);
        if (!success) {
            if (d->state == EIP_STATE_ERROR) return 0;
            break;
        }
        if (d->state == EIP_STATE_COMPLETE) {
            if (offset >= d->buffer_size) break;
            continue;
        }
    }

    if (offset > 0) {
        size_t remaining = d->buffer_size - offset;
        if (remaining > 0)
            memmove(d->buffer, d->buffer + offset, remaining);
        d->buffer_size = remaining;
    }

    return 0;
}

static const char* eip_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "ethernet_ip";
    return ((EthernetIpDecoderData*)decoder->private_data)->protocol;
}

static void eip_destroy(Decoder* decoder) {
    if (!decoder) return;
    if (decoder->private_data) {
        EthernetIpDecoderData* d = (EthernetIpDecoderData*)decoder->private_data;
        if (d->buffer) DEC_FREE(decoder, d->buffer);
        if (d->cmd_data) DEC_FREE(decoder, d->cmd_data);
        DEC_FREE(decoder, d);
    }
    DEC_FREE(decoder, decoder);
}
