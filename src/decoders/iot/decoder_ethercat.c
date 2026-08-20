#include "decoders/iot/decoder_ethercat.h"
#include "language_mode.h"
#include "memory_stats_helper.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static bool ethercat_init(Decoder* decoder);
static void ethercat_reset(Decoder* decoder);
static size_t ethercat_decode(Decoder* decoder, const uint8_t* data, size_t length,
                               bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* ethercat_get_protocol(Decoder* decoder);
static void ethercat_destroy(Decoder* decoder);

static bool handle_ecat_header(EthercatDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_ecat_datagrams(EthercatDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_ecat_complete(EthercatDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_ecat_error(EthercatDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

static void ecat_expand_buffer(EthercatDecoderData* data, size_t needed_size, int mem_category);
static EthercatStateHandler ecat_get_state_handler(EthercatState state);

static const EthercatStateMachineEntry g_ecat_state_machine[] = {
    {ECAT_STATE_HEADER,    handle_ecat_header},
    {ECAT_STATE_DATAGRAMS, handle_ecat_datagrams},
    {ECAT_STATE_COMPLETE,  handle_ecat_complete},
    {ECAT_STATE_ERROR,     handle_ecat_error},
};

static const char* ecat_cmd_name(uint8_t cmd) {
    switch (cmd) {
    case 0x00: return "NOP";
    case 0x01: return "APRD";
    case 0x02: return "APWR";
    case 0x03: return "APRW";
    case 0x04: return "FPRD";
    case 0x05: return "FPWR";
    case 0x06: return "FPRW";
    case 0x07: return "BRD";
    case 0x08: return "BWR";
    case 0x09: return "BRW";
    case 0x0A: return "LRD";
    case 0x0B: return "LWR";
    case 0x0C: return "LRW";
    case 0x0D: return "ARMW";
    case 0x0E: return "FRMW";
    default:   return "Unknown";
    }
}

static void ecat_expand_buffer(EthercatDecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;
    size_t new_cap = data->buffer_capacity * 2;
    if (new_cap < needed_size) new_cap = needed_size + 256;
    uint8_t* nb = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_cap, mem_category);
    if (nb) { data->buffer = nb; data->buffer_capacity = new_cap; }
}

static EthercatStateHandler ecat_get_state_handler(EthercatState state) {
    for (size_t i = 0; i < sizeof(g_ecat_state_machine) / sizeof(g_ecat_state_machine[0]); i++) {
        if (g_ecat_state_machine[i].state == state)
            return g_ecat_state_machine[i].handler;
    }
    return handle_ecat_error;
}

static bool handle_ecat_header(EthercatDecoderData* data,
                                const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (buffer_size - *offset < ECAT_HEADER_SIZE) return false;

    uint16_t header = (uint16_t)buffer[*offset] | ((uint16_t)buffer[*offset + 1] << 8);
    *offset += ECAT_HEADER_SIZE;

    data->frame_length = header & 0x07FF;
    data->frame_type = (header >> 12) & 0x0F;
    data->datagram_count = 0;

    LANG_PRINT("  [EtherCAT] Frame: length=%u, type=%u\n",
               "[EtherCAT] 帧: 长度=%u, 类型=%u\n",
               data->frame_length, data->frame_type);

    data->state = ECAT_STATE_DATAGRAMS;
    data->dg_more = true;
    return true;
}

static bool handle_ecat_datagrams(EthercatDecoderData* data,
                                   const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    while (data->dg_more && data->datagram_count < 32) {
        /* Need at least datagram header */
        if (buffer_size - *offset < ECAT_DATAGRAM_HEADER_SIZE) return false;

        const uint8_t* p = buffer + *offset;
        data->dg_cmd = p[0];
        data->dg_idx = p[1];
        data->dg_adp = (uint16_t)p[2] | ((uint16_t)p[3] << 8);
        data->dg_ado = (uint16_t)p[4] | ((uint16_t)p[5] << 8);
        uint16_t len_flags = (uint16_t)p[6] | ((uint16_t)p[7] << 8);
        data->dg_length = len_flags & 0x07FF;
        data->dg_more = (len_flags & 0x8000) != 0;
        *offset += ECAT_DATAGRAM_HEADER_SIZE;

        LANG_PRINT("  [EtherCAT] Datagram #%u: %s, ADP=%u, ADO=%u, Len=%u\n",
                   "[EtherCAT] 数据报 #%u: %s, ADP=%u, ADO=%u, 长度=%u\n",
                   data->datagram_count, ecat_cmd_name(data->dg_cmd),
                   data->dg_adp, data->dg_ado, data->dg_length);

        /* Skip datagram data */
        size_t need = (size_t)data->dg_length + ECAT_WKC_SIZE;
        if (buffer_size - *offset < need) return false;

        *offset += data->dg_length;

        /* WKC */
        data->dg_wkc = (uint16_t)buffer[*offset] | ((uint16_t)buffer[*offset + 1] << 8);
        *offset += ECAT_WKC_SIZE;

        data->datagram_count++;
        data->datagram_total_count++;
    }

    LANG_PRINT("  [EtherCAT] Total datagrams in frame: %u\n",
               "[EtherCAT] 帧内数据报总数: %u\n", data->datagram_count);

    data->frame_count++;
    data->state = ECAT_STATE_COMPLETE;
    return true;
}

static bool handle_ecat_complete(EthercatDecoderData* data,
                                  const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("  [EtherCAT] Frame #%u complete\n",
               "[EtherCAT] 帧 #%u 完成\n", data->frame_count);

    if (*offset < buffer_size) {
        data->state = ECAT_STATE_HEADER;
        data->data_received = 0;
        data->datagram_count = 0;
        return true;
    }
    return true;
}

static bool handle_ecat_error(EthercatDecoderData* data,
                               const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    (void)buffer; (void)buffer_size; (void)offset;
    LANG_PRINT_SIMPLE("  [EtherCAT] Error state\n", "[EtherCAT] 错误状态\n");
    data->error_count++;
    return false;
}

Decoder* ethercat_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_ETHERCAT_DECODER);
    if (!decoder) { return NULL; }

    EthercatDecoderData* d = (EthercatDecoderData*)DEC_MALLOC_CAT(sizeof(EthercatDecoderData), MEM_CATEGORY_ETHERCAT_DECODER);
    if (!d) { DEC_FREE_CAT(decoder); return NULL; }

    memset(d, 0, sizeof(EthercatDecoderData));
    strncpy(d->protocol, "ethercat", sizeof(d->protocol) - 1);
    d->state = ECAT_STATE_HEADER;

    decoder->private_data = d;
    decoder->init = ethercat_init;
    decoder->reset = ethercat_reset;
    decoder->decode = ethercat_decode;
    decoder->get_protocol = ethercat_get_protocol;
    decoder->destroy = ethercat_destroy;
    decoder->get_metadata = NULL;
    decoder->free_metadata = NULL;
    decoder->mem_category = MEM_CATEGORY_ETHERCAT_DECODER;
    return decoder;
}

static bool ethercat_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    EthercatDecoderData* d = (EthercatDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = ECAT_STATE_HEADER;
    d->data_received = 0;
    d->datagram_count = 0;
    d->frame_count = 0;
    d->error_count = 0;
    d->datagram_total_count = 0;
    return true;
}

static void ethercat_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    EthercatDecoderData* d = (EthercatDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = ECAT_STATE_HEADER;
    d->data_received = 0;
    d->datagram_count = 0;
    d->frame_count = 0;
    d->error_count = 0;
    d->datagram_total_count = 0;
}

static size_t ethercat_decode(Decoder* decoder, const uint8_t* data, size_t length,
                               bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    (void)is_final; (void)output_buffer; (void)output_capacity;
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;
    EthercatDecoderData* d = (EthercatDecoderData*)decoder->private_data;

    d->total_bytes += length;
    ecat_expand_buffer(d, d->buffer_size + length, decoder->mem_category);
    if (d->buffer_capacity < d->buffer_size + length) return 0;

    memcpy(d->buffer + d->buffer_size, data, length);
    d->buffer_size += length;

    size_t offset = 0;
    while (offset < d->buffer_size) {
        EthercatStateHandler handler = ecat_get_state_handler(d->state);
        if (!handler) { d->state = ECAT_STATE_ERROR; return 0; }

        bool success = handler(d, d->buffer, d->buffer_size, &offset);
        if (!success) {
            if (d->state == ECAT_STATE_ERROR) return 0;
            break;
        }
        if (d->state == ECAT_STATE_COMPLETE) {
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

static const char* ethercat_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "ethercat";
    return ((EthercatDecoderData*)decoder->private_data)->protocol;
}

static void ethercat_destroy(Decoder* decoder) {
    if (!decoder) return;
    if (decoder->private_data) {
        EthercatDecoderData* d = (EthercatDecoderData*)decoder->private_data;
        if (d->buffer) DEC_FREE(decoder, d->buffer);
        DEC_FREE(decoder, d);
    }
    DEC_FREE(decoder, decoder);
}
