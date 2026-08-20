#include "decoders/iot/decoder_cc_link.h"
#include "language_mode.h"
#include "memory_stats_helper.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static bool cc_link_init(Decoder* decoder);
static void cc_link_reset(Decoder* decoder);
static size_t cc_link_decode(Decoder* decoder, const uint8_t* data, size_t length,
                              bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* cc_link_get_protocol(Decoder* decoder);
static void cc_link_destroy(Decoder* decoder);

/* State handlers */
static bool handle_cclink_magic(CcLinkDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_cclink_header(CcLinkDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_cclink_payload(CcLinkDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_cclink_complete(CcLinkDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_cclink_error(CcLinkDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

static void cclink_expand_buffer(CcLinkDecoderData* data, size_t needed_size, int mem_category);
static CcLinkStateHandler cclink_get_state_handler(CcLinkState state);

static const CcLinkStateMachineEntry g_cclink_state_machine[] = {
    {CC_LINK_STATE_MAGIC,    handle_cclink_magic},
    {CC_LINK_STATE_HEADER,   handle_cclink_header},
    {CC_LINK_STATE_PAYLOAD,  handle_cclink_payload},
    {CC_LINK_STATE_COMPLETE, handle_cclink_complete},
    {CC_LINK_STATE_ERROR,    handle_cclink_error},
};

static const char* cc_link_frame_type_name(uint8_t ft) {
    switch (ft) {
    case 0x01: return "Cyclic Request";
    case 0x02: return "Cyclic Response";
    case 0x03: return "Transient Request";
    case 0x04: return "Transient Response";
    case 0x05: return "Token";
    case 0x06: return "Emergency";
    default:   return "Unknown";
    }
}

static const char* cc_link_station_type_name(uint8_t st) {
    switch (st) {
    case 0x01: return "Master";
    case 0x02: return "Local";
    case 0x03: return "Standby Master";
    default:   return "Unknown";
    }
}

static void cclink_expand_buffer(CcLinkDecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;
    size_t new_cap = data->buffer_capacity * 2;
    if (new_cap < needed_size) new_cap = needed_size + 256;
    uint8_t* nb = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_cap, mem_category);
    if (nb) { data->buffer = nb; data->buffer_capacity = new_cap; }
}

static CcLinkStateHandler cclink_get_state_handler(CcLinkState state) {
    for (size_t i = 0; i < sizeof(g_cclink_state_machine) / sizeof(g_cclink_state_machine[0]); i++) {
        if (g_cclink_state_machine[i].state == state)
            return g_cclink_state_machine[i].handler;
    }
    return handle_cclink_error;
}

/* ============================================================ */
/* State handlers                                                */
/* ============================================================ */

static bool handle_cclink_magic(CcLinkDecoderData* data,
                                 const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (buffer_size - *offset < CC_LINK_MAGIC_SIZE) return false;

    if (memcmp(buffer + *offset, CC_LINK_MAGIC, CC_LINK_MAGIC_SIZE) != 0) {
        LANG_PRINT_SIMPLE("  [CC-Link] Invalid magic (expected CCLK)\n",
                          "[CC-Link] 无效魔数 (期望 CCLK)\n");
        data->state = CC_LINK_STATE_ERROR;
        return true;
    }
    *offset += CC_LINK_MAGIC_SIZE;

    LANG_PRINT_SIMPLE("  [CC-Link] Magic: CCLK\n", "[CC-Link] 魔数: CCLK\n");
    data->state = CC_LINK_STATE_HEADER;
    return true;
}

static bool handle_cclink_header(CcLinkDecoderData* data,
                                  const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (buffer_size - *offset < CC_LINK_HEADER_SIZE) return false;

    const uint8_t* p = buffer + *offset;
    data->proto_ver = p[0];
    data->frame_type = p[1];
    data->seq_no = ((uint16_t)p[2] << 8) | (uint16_t)p[3];
    data->payload_length = ((uint16_t)p[4] << 8) | (uint16_t)p[5];
    data->station_type = p[6];
    data->station_no = p[7];
    *offset += CC_LINK_HEADER_SIZE;

    LANG_PRINT("  [CC-Link] Frame Type: %s, Seq: %u, Payload Len: %u\n",
               "[CC-Link] 帧类型: %s, 序号: %u, 载荷长度: %u\n",
               cc_link_frame_type_name(data->frame_type), data->seq_no, data->payload_length);
    LANG_PRINT("  [CC-Link] Station: %s (#%u)\n",
               "[CC-Link] 站点: %s (#%u)\n",
               cc_link_station_type_name(data->station_type), data->station_no);

    if (data->frame_type == 0x01 || data->frame_type == 0x02)
        data->cyclic_count++;
    else if (data->frame_type == 0x03 || data->frame_type == 0x04)
        data->transient_count++;

    data->payload_received = 0;
    if (data->payload_length == 0) {
        data->frame_count++;
        data->state = CC_LINK_STATE_COMPLETE;
    } else {
        data->state = CC_LINK_STATE_PAYLOAD;
    }
    return true;
}

static bool handle_cclink_payload(CcLinkDecoderData* data,
                                   const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    while (data->payload_received < data->payload_length && *offset < buffer_size) {
        if (data->payload_received < sizeof(data->payload_data))
            data->payload_data[data->payload_received] = buffer[*offset];
        data->payload_received++;
        (*offset)++;
    }
    if (data->payload_received < data->payload_length) return false;

    /* Parse cyclic RWr if applicable */
    if ((data->frame_type == 0x01 || data->frame_type == 0x02) && data->payload_length >= 4) {
        data->rwr_offset = ((uint16_t)data->payload_data[0] << 8) | (uint16_t)data->payload_data[1];
        data->rwr_count = ((uint16_t)data->payload_data[2] << 8) | (uint16_t)data->payload_data[3];
        LANG_PRINT("  [CC-Link] RWr Offset: %u, Count: %u\n",
                   "[CC-Link] RWr偏移: %u, 数量: %u\n",
                   data->rwr_offset, data->rwr_count);
    }

    data->frame_count++;
    data->state = CC_LINK_STATE_COMPLETE;
    return true;
}

static bool handle_cclink_complete(CcLinkDecoderData* data,
                                    const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("  [CC-Link] Frame #%u complete\n",
               "[CC-Link] 帧 #%u 完成\n", data->frame_count);

    if (*offset < buffer_size) {
        data->state = CC_LINK_STATE_MAGIC;
        data->data_received = 0;
        data->payload_received = 0;
        return true;
    }
    return true;
}

static bool handle_cclink_error(CcLinkDecoderData* data,
                                 const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    (void)buffer; (void)buffer_size; (void)offset;
    LANG_PRINT_SIMPLE("  [CC-Link] Error state\n", "[CC-Link] 错误状态\n");
    data->error_count++;
    return false;
}

/* ============================================================ */
/* Decoder interface                                             */
/* ============================================================ */

Decoder* cc_link_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_CC_LINK_DECODER);
    if (!decoder) { return NULL; }

    CcLinkDecoderData* d = (CcLinkDecoderData*)DEC_MALLOC_CAT(sizeof(CcLinkDecoderData), MEM_CATEGORY_CC_LINK_DECODER);
    if (!d) { DEC_FREE_CAT(decoder); return NULL; }

    memset(d, 0, sizeof(CcLinkDecoderData));
    strncpy(d->protocol, "cc_link", sizeof(d->protocol) - 1);
    d->state = CC_LINK_STATE_MAGIC;

    decoder->private_data = d;
    decoder->init = cc_link_init;
    decoder->reset = cc_link_reset;
    decoder->decode = cc_link_decode;
    decoder->get_protocol = cc_link_get_protocol;
    decoder->destroy = cc_link_destroy;
    decoder->get_metadata = NULL;
    decoder->free_metadata = NULL;
    decoder->mem_category = MEM_CATEGORY_CC_LINK_DECODER;
    return decoder;
}

static bool cc_link_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    CcLinkDecoderData* d = (CcLinkDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = CC_LINK_STATE_MAGIC;
    d->data_received = 0;
    d->payload_received = 0;
    d->frame_count = 0;
    d->error_count = 0;
    d->cyclic_count = 0;
    d->transient_count = 0;
    return true;
}

static void cc_link_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    CcLinkDecoderData* d = (CcLinkDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = CC_LINK_STATE_MAGIC;
    d->data_received = 0;
    d->payload_received = 0;
    d->frame_count = 0;
    d->error_count = 0;
    d->cyclic_count = 0;
    d->transient_count = 0;
}

static size_t cc_link_decode(Decoder* decoder, const uint8_t* data, size_t length,
                              bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    (void)is_final; (void)output_buffer; (void)output_capacity;
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;
    CcLinkDecoderData* d = (CcLinkDecoderData*)decoder->private_data;

    d->total_bytes += length;
    cclink_expand_buffer(d, d->buffer_size + length, decoder->mem_category);
    if (d->buffer_capacity < d->buffer_size + length) return 0;

    memcpy(d->buffer + d->buffer_size, data, length);
    d->buffer_size += length;

    size_t offset = 0;
    while (offset < d->buffer_size) {
        CcLinkStateHandler handler = cclink_get_state_handler(d->state);
        if (!handler) { d->state = CC_LINK_STATE_ERROR; return 0; }

        bool success = handler(d, d->buffer, d->buffer_size, &offset);
        if (!success) {
            if (d->state == CC_LINK_STATE_ERROR) return 0;
            break;
        }
        if (d->state == CC_LINK_STATE_COMPLETE) {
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

static const char* cc_link_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "cc_link";
    return ((CcLinkDecoderData*)decoder->private_data)->protocol;
}

static void cc_link_destroy(Decoder* decoder) {
    if (!decoder) return;
    if (decoder->private_data) {
        CcLinkDecoderData* d = (CcLinkDecoderData*)decoder->private_data;
        if (d->buffer) DEC_FREE(decoder, d->buffer);
        DEC_FREE(decoder, d);
    }
    DEC_FREE(decoder, decoder);
}
