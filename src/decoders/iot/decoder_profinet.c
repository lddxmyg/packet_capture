#include "decoders/iot/decoder_profinet.h"
#include "language_mode.h"
#include "memory_stats_helper.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static bool profinet_init(Decoder* decoder);
static void profinet_reset(Decoder* decoder);
static size_t profinet_decode(Decoder* decoder, const uint8_t* data, size_t length,
                               bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* profinet_get_protocol(Decoder* decoder);
static void profinet_destroy(Decoder* decoder);

static bool handle_profinet_frame_id(ProfinetDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_profinet_dcp_header(ProfinetDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_profinet_dcp_blocks(ProfinetDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_profinet_complete(ProfinetDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_profinet_error(ProfinetDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

static void profinet_expand_buffer(ProfinetDecoderData* data, size_t needed_size, int mem_category);
static ProfinetStateHandler profinet_get_state_handler(ProfinetState state);
static void profinet_parse_dcp_blocks(ProfinetDecoderData* data);

static const ProfinetStateMachineEntry g_profinet_state_machine[] = {
    {PROFINET_STATE_FRAME_ID,    handle_profinet_frame_id},
    {PROFINET_STATE_DCP_HEADER,  handle_profinet_dcp_header},
    {PROFINET_STATE_DCP_BLOCKS,  handle_profinet_dcp_blocks},
    {PROFINET_STATE_COMPLETE,    handle_profinet_complete},
    {PROFINET_STATE_ERROR,       handle_profinet_error},
};

static const char* profinet_service_name(uint8_t sid) {
    switch (sid) {
    case 0x00: return "Reserved";
    case 0x01: return "Manufacturer specific";
    case 0x02: return "Name of Station";
    case 0x03: return "Get";
    case 0x04: return "Set";
    case 0x05: return "Identify";
    case 0x06: return "Hello";
    default:   return "Unknown";
    }
}

static void profinet_expand_buffer(ProfinetDecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;
    size_t new_cap = data->buffer_capacity * 2;
    if (new_cap < needed_size) new_cap = needed_size + 256;
    uint8_t* nb = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_cap, mem_category);
    if (nb) { data->buffer = nb; data->buffer_capacity = new_cap; }
}

static ProfinetStateHandler profinet_get_state_handler(ProfinetState state) {
    for (size_t i = 0; i < sizeof(g_profinet_state_machine) / sizeof(g_profinet_state_machine[0]); i++) {
        if (g_profinet_state_machine[i].state == state)
            return g_profinet_state_machine[i].handler;
    }
    return handle_profinet_error;
}

static bool handle_profinet_frame_id(ProfinetDecoderData* data,
                                      const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (buffer_size - *offset < PROFINET_FRAME_ID_SIZE) return false;

    data->frame_id = ((uint16_t)buffer[*offset] << 8) | (uint16_t)buffer[*offset + 1];
    *offset += PROFINET_FRAME_ID_SIZE;

    LANG_PRINT("  [PROFINET] Frame ID: 0x%04X\n",
               "[PROFINET] 帧ID: 0x%04X\n", data->frame_id);

    data->state = PROFINET_STATE_DCP_HEADER;
    return true;
}

static bool handle_profinet_dcp_header(ProfinetDecoderData* data,
                                        const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (buffer_size - *offset < PROFINET_DCP_HEADER_SIZE) return false;

    const uint8_t* p = buffer + *offset;
    data->service_id = p[0];
    data->service_type = p[1];
    data->xid = ((uint32_t)p[2] << 24) | ((uint32_t)p[3] << 16) | ((uint32_t)p[4] << 8) | (uint32_t)p[5];
    data->response_delay = ((uint16_t)p[6] << 8) | (uint16_t)p[7];
    data->dcp_data_len = ((uint16_t)p[8] << 8) | (uint16_t)p[9];
    *offset += PROFINET_DCP_HEADER_SIZE;

    LANG_PRINT("  [PROFINET] Service: %s, Type: %s, XID: 0x%08X\n",
               "[PROFINET] 服务: %s, 类型: %s, XID: 0x%08X\n",
               profinet_service_name(data->service_id),
               (data->service_type == 0) ? "Request" : "Response",
               data->xid);

    if (data->service_id == 0x05) data->identify_count++;
    else if (data->service_id == 0x04) data->set_count++;

    data->dcp_data_received = 0;
    if (data->dcp_data_len == 0) {
        data->frame_count++;
        data->state = PROFINET_STATE_COMPLETE;
    } else {
        data->state = PROFINET_STATE_DCP_BLOCKS;
    }
    return true;
}

static bool handle_profinet_dcp_blocks(ProfinetDecoderData* data,
                                        const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    while (data->dcp_data_received < data->dcp_data_len && *offset < buffer_size) {
        if (data->dcp_data_received < sizeof(data->dcp_data))
            data->dcp_data[data->dcp_data_received] = buffer[*offset];
        data->dcp_data_received++;
        (*offset)++;
    }
    if (data->dcp_data_received < data->dcp_data_len) return false;

    profinet_parse_dcp_blocks(data);
    data->frame_count++;
    data->state = PROFINET_STATE_COMPLETE;
    return true;
}

static void profinet_parse_dcp_blocks(ProfinetDecoderData* data) {
    size_t pos = 0;
    int block_count = 0;
    while (pos + 4 <= data->dcp_data_received && block_count < 16) {
        uint8_t opt = data->dcp_data[pos];
        uint8_t subopt = data->dcp_data[pos + 1];
        uint16_t blen = ((uint16_t)data->dcp_data[pos + 2] << 8) | (uint16_t)data->dcp_data[pos + 3];
        pos += 4;

        LANG_PRINT("  [PROFINET] Block: opt=%u, subopt=%u, len=%u\n",
                   "[PROFINET] 块: opt=%u, subopt=%u, len=%u\n",
                   opt, subopt, blen);

        /* IP block */
        if (opt == 0x01 && subopt == 0x02 && blen >= 14 && pos + 14 <= data->dcp_data_received) {
            pos += 2; /* block info */
            memcpy(data->ip_address, data->dcp_data + pos, 4); pos += 4;
            memcpy(data->subnet_mask, data->dcp_data + pos, 4); pos += 4;
            memcpy(data->gateway, data->dcp_data + pos, 4); pos += 4;

            LANG_PRINT("  [PROFINET] IP: %u.%u.%u.%u\n",
                       "[PROFINET] IP: %u.%u.%u.%u\n",
                       data->ip_address[0], data->ip_address[1],
                       data->ip_address[2], data->ip_address[3]);

            if (blen > 14 && (blen & 1)) pos++;
        } else {
            size_t skip = blen;
            if (pos + skip > data->dcp_data_received) skip = data->dcp_data_received - pos;
            pos += skip;
            if (blen & 1) pos++;
        }
        block_count++;
    }
}

static bool handle_profinet_complete(ProfinetDecoderData* data,
                                      const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("  [PROFINET] Frame #%u complete\n",
               "[PROFINET] 帧 #%u 完成\n", data->frame_count);

    if (*offset < buffer_size) {
        data->state = PROFINET_STATE_FRAME_ID;
        data->data_received = 0;
        data->dcp_data_received = 0;
        return true;
    }
    return true;
}

static bool handle_profinet_error(ProfinetDecoderData* data,
                                   const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    (void)buffer; (void)buffer_size; (void)offset;
    LANG_PRINT_SIMPLE("  [PROFINET] Error state\n", "[PROFINET] 错误状态\n");
    data->error_count++;
    return false;
}

Decoder* profinet_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_PROFINET_DECODER);
    if (!decoder) { return NULL; }

    ProfinetDecoderData* d = (ProfinetDecoderData*)DEC_MALLOC_CAT(sizeof(ProfinetDecoderData), MEM_CATEGORY_PROFINET_DECODER);
    if (!d) { DEC_FREE_CAT(decoder); return NULL; }

    memset(d, 0, sizeof(ProfinetDecoderData));
    strncpy(d->protocol, "profinet", sizeof(d->protocol) - 1);
    d->state = PROFINET_STATE_FRAME_ID;

    decoder->private_data = d;
    decoder->init = profinet_init;
    decoder->reset = profinet_reset;
    decoder->decode = profinet_decode;
    decoder->get_protocol = profinet_get_protocol;
    decoder->destroy = profinet_destroy;
    decoder->get_metadata = NULL;
    decoder->free_metadata = NULL;
    decoder->mem_category = MEM_CATEGORY_PROFINET_DECODER;
    return decoder;
}

static bool profinet_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    ProfinetDecoderData* d = (ProfinetDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = PROFINET_STATE_FRAME_ID;
    d->data_received = 0;
    d->dcp_data_received = 0;
    d->frame_count = 0;
    d->error_count = 0;
    d->identify_count = 0;
    d->set_count = 0;
    return true;
}

static void profinet_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    ProfinetDecoderData* d = (ProfinetDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = PROFINET_STATE_FRAME_ID;
    d->data_received = 0;
    d->dcp_data_received = 0;
    d->frame_count = 0;
    d->error_count = 0;
    d->identify_count = 0;
    d->set_count = 0;
}

static size_t profinet_decode(Decoder* decoder, const uint8_t* data, size_t length,
                               bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    (void)is_final; (void)output_buffer; (void)output_capacity;
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;
    ProfinetDecoderData* d = (ProfinetDecoderData*)decoder->private_data;

    d->total_bytes += length;
    profinet_expand_buffer(d, d->buffer_size + length, decoder->mem_category);
    if (d->buffer_capacity < d->buffer_size + length) return 0;

    memcpy(d->buffer + d->buffer_size, data, length);
    d->buffer_size += length;

    size_t offset = 0;
    while (offset < d->buffer_size) {
        ProfinetStateHandler handler = profinet_get_state_handler(d->state);
        if (!handler) { d->state = PROFINET_STATE_ERROR; return 0; }

        bool success = handler(d, d->buffer, d->buffer_size, &offset);
        if (!success) {
            if (d->state == PROFINET_STATE_ERROR) return 0;
            break;
        }
        if (d->state == PROFINET_STATE_COMPLETE) {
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

static const char* profinet_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "profinet";
    return ((ProfinetDecoderData*)decoder->private_data)->protocol;
}

static void profinet_destroy(Decoder* decoder) {
    if (!decoder) return;
    if (decoder->private_data) {
        ProfinetDecoderData* d = (ProfinetDecoderData*)decoder->private_data;
        if (d->buffer) DEC_FREE(decoder, d->buffer);
        DEC_FREE(decoder, d);
    }
    DEC_FREE(decoder, decoder);
}
