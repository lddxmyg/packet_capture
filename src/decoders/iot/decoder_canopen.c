#include "decoders/iot/decoder_canopen.h"
#include "language_mode.h"
#include "memory_stats_helper.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* Decoder interface */
static bool canopen_init(Decoder* decoder);
static void canopen_reset(Decoder* decoder);
static size_t canopen_decode(Decoder* decoder, const uint8_t* data, size_t length,
                              bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* canopen_get_protocol(Decoder* decoder);
static void canopen_destroy(Decoder* decoder);

/* State handlers */
static bool handle_canopen_frame_header(CanopenDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_canopen_data(CanopenDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_canopen_complete(CanopenDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_canopen_error(CanopenDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

/* Helpers */
static void canopen_expand_buffer(CanopenDecoderData* data, size_t needed_size, int mem_category);
static CanopenStateHandler canopen_get_state_handler(CanopenState state);
static void canopen_parse_data(CanopenDecoderData* data);

/* State machine table */
static const CanopenStateMachineEntry g_canopen_state_machine[] = {
    {CANOPEN_STATE_FRAME_HEADER, handle_canopen_frame_header},
    {CANOPEN_STATE_DATA,         handle_canopen_data},
    {CANOPEN_STATE_COMPLETE,     handle_canopen_complete},
    {CANOPEN_STATE_ERROR,        handle_canopen_error},
};

/* ============================================================ */
/* Helper functions                                              */
/* ============================================================ */

static const char* canopen_fc_name(uint8_t fc) {
    switch (fc) {
    case 0x0: return "NMT";
    case 0x1: return "SYNC/EMCY";
    case 0x2: return "TIME";
    case 0x3: return "TPDO1";
    case 0x4: return "RPDO1";
    case 0x5: return "TPDO2";
    case 0x6: return "RPDO2";
    case 0x7: return "TPDO3";
    case 0x8: return "RPDO3";
    case 0x9: return "TPDO4";
    case 0xA: return "RPDO4";
    case 0xB: return "TSDO";
    case 0xC: return "RSDO";
    case 0xE: return "Heartbeat/NodeGuard";
    default:  return "Unknown";
    }
}

static const char* canopen_nmt_cmd_name(uint8_t cmd) {
    switch (cmd) {
    case 0x01: return "Start Remote Node";
    case 0x02: return "Stop Remote Node";
    case 0x80: return "Enter Pre-Operational";
    case 0x81: return "Reset Application";
    case 0x82: return "Reset Communication";
    default:   return "Unknown";
    }
}

static void canopen_expand_buffer(CanopenDecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;
    size_t new_cap = data->buffer_capacity * 2;
    if (new_cap < needed_size) new_cap = needed_size + 256;
    uint8_t* nb = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_cap, mem_category);
    if (nb) { data->buffer = nb; data->buffer_capacity = new_cap; }
}

static CanopenStateHandler canopen_get_state_handler(CanopenState state) {
    for (size_t i = 0; i < sizeof(g_canopen_state_machine) / sizeof(g_canopen_state_machine[0]); i++) {
        if (g_canopen_state_machine[i].state == state)
            return g_canopen_state_machine[i].handler;
    }
    return handle_canopen_error;
}

/* ============================================================ */
/* State handlers                                                */
/* ============================================================ */

static bool handle_canopen_frame_header(CanopenDecoderData* data,
                                         const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (buffer_size - *offset < CANOPEN_FRAME_HEADER_SIZE) return false;

    /* COB-ID: 4 bytes LE */
    data->cob_id = (uint32_t)buffer[*offset]
                 | ((uint32_t)buffer[*offset + 1] << 8)
                 | ((uint32_t)buffer[*offset + 2] << 16)
                 | ((uint32_t)buffer[*offset + 3] << 24);
    data->dlc = buffer[*offset + 4];
    *offset += CANOPEN_FRAME_HEADER_SIZE;

    data->function_code = (data->cob_id >> 7) & 0x0F;
    data->node_id = data->cob_id & 0x7F;

    LANG_PRINT("  [CANopen] COB-ID: 0x%08X, FC: %s, Node: %u, DLC: %u\n",
               "[CANopen] COB-ID: 0x%08X, 功能码: %s, 节点: %u, DLC: %u\n",
               data->cob_id, canopen_fc_name(data->function_code),
               data->node_id, data->dlc);

    if (data->dlc > CANOPEN_MAX_DATA_SIZE) {
        LANG_PRINT("  [CANopen] Invalid DLC: %u (max %u)\n",
                   "[CANopen] 无效DLC: %u (最大 %u)\n",
                   data->dlc, CANOPEN_MAX_DATA_SIZE);
        data->state = CANOPEN_STATE_ERROR;
        return true;
    }

    data->frame_data_received = 0;
    if (data->dlc == 0) {
        data->state = CANOPEN_STATE_COMPLETE;
    } else {
        data->state = CANOPEN_STATE_DATA;
    }
    return true;
}

static bool handle_canopen_data(CanopenDecoderData* data,
                                 const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    while (data->frame_data_received < data->dlc && *offset < buffer_size) {
        data->frame_data[data->frame_data_received++] = buffer[*offset];
        (*offset)++;
    }
    if (data->frame_data_received < data->dlc) return false;

    /* Parse protocol-specific data */
    canopen_parse_data(data);

    data->frame_count++;
    data->state = CANOPEN_STATE_COMPLETE;
    return true;
}

static void canopen_parse_data(CanopenDecoderData* data) {
    uint8_t fc = data->function_code;

    /* NMT */
    if (fc == CANOPEN_FC_NMT && data->dlc >= 2) {
        data->nmt_command = data->frame_data[0];
        data->nmt_node_id = data->frame_data[1];
        data->nmt_count++;

        LANG_PRINT("  [CANopen] NMT Command: 0x%02X (%s), Target Node: %u\n",
                   "[CANopen] NMT命令: 0x%02X (%s), 目标节点: %u\n",
                   data->nmt_command, canopen_nmt_cmd_name(data->nmt_command),
                   data->nmt_node_id);

        if (data->nmt_command == 0x81 || data->nmt_command == 0x82) {
            LANG_PRINT_SIMPLE("  [CANopen] [ANOMALY] NMT reset command detected\n",
                              "[CANopen] [异常] 检测到NMT复位命令\n");
        }
    }
    /* SDO */
    else if ((fc == CANOPEN_FC_TSDO || fc == CANOPEN_FC_RSDO) && data->dlc >= 4) {
        data->command_specifier = data->frame_data[0];
        data->sdo_index = (uint16_t)data->frame_data[1] | ((uint16_t)data->frame_data[2] << 8);
        data->sdo_subindex = data->frame_data[3];
        data->sdo_count++;

        LANG_PRINT("  [CANopen] SDO CS: 0x%02X, Index: 0x%04X, SubIndex: 0x%02X\n",
                   "[CANopen] SDO CS: 0x%02X, 索引: 0x%04X, 子索引: 0x%02X\n",
                   data->command_specifier, data->sdo_index, data->sdo_subindex);
    }
    /* PDO */
    else if (fc >= CANOPEN_FC_TPDO1 && fc <= CANOPEN_FC_RPDO4) {
        data->pdo_count++;
        LANG_PRINT("  [CANopen] PDO Data: %u bytes\n",
                   "[CANopen] PDO数据: %u 字节\n",
                   data->dlc);
    }
}

static bool handle_canopen_complete(CanopenDecoderData* data,
                                     const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("  [CANopen] Frame #%u complete\n",
               "[CANopen] 帧 #%u 完成\n", data->frame_count);

    if (*offset < buffer_size) {
        data->state = CANOPEN_STATE_FRAME_HEADER;
        data->data_received = 0;
        data->frame_data_received = 0;
        return true;
    }
    return true;
}

static bool handle_canopen_error(CanopenDecoderData* data,
                                  const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    (void)buffer; (void)buffer_size; (void)offset;
    LANG_PRINT_SIMPLE("  [CANopen] Error state\n", "[CANopen] 错误状态\n");
    data->error_count++;
    return false;
}

/* ============================================================ */
/* Decoder interface                                             */
/* ============================================================ */

Decoder* canopen_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_CANOPEN_DECODER);
    if (!decoder) { return NULL; }

    CanopenDecoderData* d = (CanopenDecoderData*)DEC_MALLOC_CAT(sizeof(CanopenDecoderData), MEM_CATEGORY_CANOPEN_DECODER);
    if (!d) { DEC_FREE_CAT(decoder); return NULL; }

    memset(d, 0, sizeof(CanopenDecoderData));
    strncpy(d->protocol, "canopen", sizeof(d->protocol) - 1);
    d->state = CANOPEN_STATE_FRAME_HEADER;

    decoder->private_data = d;
    decoder->init = canopen_init;
    decoder->reset = canopen_reset;
    decoder->decode = canopen_decode;
    decoder->get_protocol = canopen_get_protocol;
    decoder->destroy = canopen_destroy;
    decoder->get_metadata = NULL;
    decoder->free_metadata = NULL;
    decoder->mem_category = MEM_CATEGORY_CANOPEN_DECODER;
    return decoder;
}

static bool canopen_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    CanopenDecoderData* d = (CanopenDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = CANOPEN_STATE_FRAME_HEADER;
    d->data_received = 0;
    d->frame_data_received = 0;
    d->frame_count = 0;
    d->error_count = 0;
    d->nmt_count = 0;
    d->sdo_count = 0;
    d->pdo_count = 0;
    return true;
}

static void canopen_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    CanopenDecoderData* d = (CanopenDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = CANOPEN_STATE_FRAME_HEADER;
    d->data_received = 0;
    d->frame_data_received = 0;
    d->cob_id = 0;
    d->function_code = 0;
    d->node_id = 0;
    d->dlc = 0;
    d->frame_count = 0;
    d->error_count = 0;
    d->nmt_count = 0;
    d->sdo_count = 0;
    d->pdo_count = 0;
}

static size_t canopen_decode(Decoder* decoder, const uint8_t* data, size_t length,
                              bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    (void)is_final; (void)output_buffer; (void)output_capacity;
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;
    CanopenDecoderData* d = (CanopenDecoderData*)decoder->private_data;

    d->total_bytes += length;

    canopen_expand_buffer(d, d->buffer_size + length, decoder->mem_category);
    if (d->buffer_capacity < d->buffer_size + length) return 0;

    memcpy(d->buffer + d->buffer_size, data, length);
    d->buffer_size += length;

    size_t offset = 0;
    while (offset < d->buffer_size) {
        CanopenStateHandler handler = canopen_get_state_handler(d->state);
        if (!handler) { d->state = CANOPEN_STATE_ERROR; return 0; }

        bool success = handler(d, d->buffer, d->buffer_size, &offset);
        if (!success) {
            if (d->state == CANOPEN_STATE_ERROR) return 0;
            break;
        }
        if (d->state == CANOPEN_STATE_COMPLETE) {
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

static const char* canopen_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "canopen";
    return ((CanopenDecoderData*)decoder->private_data)->protocol;
}

static void canopen_destroy(Decoder* decoder) {
    if (!decoder) return;
    if (decoder->private_data) {
        CanopenDecoderData* d = (CanopenDecoderData*)decoder->private_data;
        if (d->buffer) DEC_FREE(decoder, d->buffer);
        DEC_FREE(decoder, d);
    }
    DEC_FREE(decoder, decoder);
}
