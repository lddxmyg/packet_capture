#include "decoders/iot/decoder_powerlink.h"
#include "language_mode.h"
#include "memory_stats_helper.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static bool powerlink_init(Decoder* decoder);
static void powerlink_reset(Decoder* decoder);
static size_t powerlink_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* powerlink_get_protocol(Decoder* decoder);
static void powerlink_destroy(Decoder* decoder);

static bool handle_epl_msg_type(PowerlinkDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_epl_data(PowerlinkDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_epl_complete(PowerlinkDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_epl_error(PowerlinkDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

static void powerlink_expand_buffer(PowerlinkDecoderData* data, size_t needed_size, int mem_category);
static PowerlinkStateHandler powerlink_get_state_handler(PowerlinkState state);

static const PowerlinkStateMachineEntry g_powerlink_state_machine[] = {
    {POWERLINK_STATE_MSG_TYPE, handle_epl_msg_type},
    {POWERLINK_STATE_DATA,     handle_epl_data},
    {POWERLINK_STATE_COMPLETE, handle_epl_complete},
    {POWERLINK_STATE_ERROR,    handle_epl_error},
};

static const char* epl_msg_type_name(uint8_t mt) {
    switch (mt) {
    case 0x01: return "SoC (Start of Cycle)";
    case 0x03: return "PReq (Poll Request)";
    case 0x04: return "PRes (Poll Response)";
    case 0x05: return "SoA (Start of Async)";
    case 0x06: return "ASnd (Async Send)";
    case 0x07: return "AMNI";
    case 0x08: return "AINV";
    case 0xFF: return "Reserved";
    default:   return "Unknown";
    }
}

static const char* epl_nmt_cmd_name(uint8_t cmd) {
    switch (cmd) {
    case 0x01: return "NMT_StartNode";
    case 0x02: return "NMT_StopNode";
    case 0x03: return "NMT_EnterPreOperational2";
    case 0x04: return "NMT_EnableReadyToOperate";
    case 0x05: return "NMT_ResetNode";
    case 0x06: return "NMT_ResetCommunication";
    case 0x07: return "NMT_ResetConfiguration";
    case 0x08: return "NMT_SwReset";
    default:   return "Unknown";
    }
}

static void powerlink_expand_buffer(PowerlinkDecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;
    size_t new_cap = data->buffer_capacity * 2;
    if (new_cap < needed_size) new_cap = needed_size + 256;
    uint8_t* nb = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_cap, mem_category);
    if (nb) { data->buffer = nb; data->buffer_capacity = new_cap; }
}

static PowerlinkStateHandler powerlink_get_state_handler(PowerlinkState state) {
    for (size_t i = 0; i < sizeof(g_powerlink_state_machine) / sizeof(g_powerlink_state_machine[0]); i++) {
        if (g_powerlink_state_machine[i].state == state)
            return g_powerlink_state_machine[i].handler;
    }
    return handle_epl_error;
}

static bool handle_epl_msg_type(PowerlinkDecoderData* data,
                                 const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (buffer_size - *offset < POWERLINK_MSG_TYPE_SIZE) return false;

    data->msg_type = buffer[*offset];
    data->destination = buffer[*offset + 1];
    data->source = buffer[*offset + 2];
    *offset += POWERLINK_MSG_TYPE_SIZE;

    LANG_PRINT("  [POWERLINK] Type: %s, Dst: %u, Src: %u\n",
               "[POWERLINK] 类型: %s, 目标: %u, 源: %u\n",
               epl_msg_type_name(data->msg_type), data->destination, data->source);

    if (data->destination == 0xFF) {
        LANG_PRINT_SIMPLE("  [POWERLINK] [ANOMALY] Broadcast destination\n",
                          "[POWERLINK] [异常] 广播目标\n");
    }

    /* Determine data length based on msg_type */
    switch (data->msg_type) {
    case 0x01: data->msg_data_length = 5; data->soc_count++; break;   /* SoC: flags(1)+nettime(4) */
    case 0x03: case 0x04: data->msg_data_length = 4; break;           /* PReq/PRes: nm(1)+flags(1)+size(2) */
    case 0x06: data->msg_data_length = 2; data->asnd_count++; break;  /* ASnd: service(1)+flags(1) */
    default: data->msg_data_length = 0; break;
    }

    if (data->msg_type == 0x03) data->preq_count++;
    else if (data->msg_type == 0x04) data->pres_count++;

    data->msg_data_received = 0;
    if (data->msg_data_length == 0) {
        data->frame_count++;
        data->state = POWERLINK_STATE_COMPLETE;
    } else {
        data->state = POWERLINK_STATE_DATA;
    }
    return true;
}

static bool handle_epl_data(PowerlinkDecoderData* data,
                             const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (buffer_size - *offset < data->msg_data_length - data->msg_data_received) return false;

    const uint8_t* p = buffer + *offset;
    size_t avail = data->msg_data_length - data->msg_data_received;

    switch (data->msg_type) {
    case 0x01: { /* SoC */
        data->soc_flags = p[0];
        data->net_time = (uint32_t)p[1] | ((uint32_t)p[2] << 8) | ((uint32_t)p[3] << 16) | ((uint32_t)p[4] << 24);
        LANG_PRINT("  [POWERLINK] SoC: Flags=0x%02X, NetTime=%u\n",
                   "[POWERLINK] SoC: 标志=0x%02X, 网络时间=%u\n",
                   data->soc_flags, data->net_time);
        break;
    }
    case 0x03: case 0x04: { /* PReq/PRes */
        data->nm_status = p[0];
        data->pres_flags = p[1];
        data->payload_size = (uint16_t)p[2] | ((uint16_t)p[3] << 8);
        LANG_PRINT("  [POWERLINK] %s: NMStatus=%u, PayloadSize=%u\n",
                   "[POWERLINK] %s: NM状态=%u, 载荷大小=%u\n",
                   (data->msg_type == 0x03) ? "PReq" : "PRes",
                   data->nm_status, data->payload_size);
        break;
    }
    case 0x06: { /* ASnd */
        data->asnd_service_id = p[0];
        data->asnd_flags = p[1];
        LANG_PRINT("  [POWERLINK] ASnd: ServiceID=%u, Flags=0x%02X\n",
                   "[POWERLINK] ASnd: 服务ID=%u, 标志=0x%02X\n",
                   data->asnd_service_id, data->asnd_flags);
        break;
    }
    }

    *offset += avail;
    data->msg_data_received = data->msg_data_length;

    /* For ASnd with NMT command service */
    if (data->msg_type == 0x06 && data->asnd_service_id == 0x01 && *offset < buffer_size) {
        data->nmt_command = buffer[*offset];
        (*offset)++;
        LANG_PRINT("  [POWERLINK] NMT Command: %s (0x%02X)\n",
                   "[POWERLINK] NMT命令: %s (0x%02X)\n",
                   epl_nmt_cmd_name(data->nmt_command), data->nmt_command);
        if (data->nmt_command == 0x05 || data->nmt_command == 0x06 || data->nmt_command == 0x07) {
            LANG_PRINT_SIMPLE("  [POWERLINK] [ANOMALY] NMT reset command detected\n",
                              "[POWERLINK] [异常] 检测到NMT复位命令\n");
        }
    }

    /* Skip remaining payload for PReq/PRes */
    if ((data->msg_type == 0x03 || data->msg_type == 0x04) && data->payload_size > 0) {
        size_t skip = data->payload_size;
        if (*offset + skip > buffer_size) skip = buffer_size - *offset;
        *offset += skip;
    }

    data->frame_count++;
    data->state = POWERLINK_STATE_COMPLETE;
    return true;
}

static bool handle_epl_complete(PowerlinkDecoderData* data,
                                 const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("  [POWERLINK] Frame #%u complete\n",
               "[POWERLINK] 帧 #%u 完成\n", data->frame_count);

    if (*offset < buffer_size) {
        data->state = POWERLINK_STATE_MSG_TYPE;
        data->data_received = 0;
        data->msg_data_received = 0;
        return true;
    }
    return true;
}

static bool handle_epl_error(PowerlinkDecoderData* data,
                              const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    (void)buffer; (void)buffer_size; (void)offset;
    LANG_PRINT_SIMPLE("  [POWERLINK] Error state\n", "[POWERLINK] 错误状态\n");
    data->error_count++;
    return false;
}

Decoder* powerlink_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_POWERLINK_DECODER);
    if (!decoder) { return NULL; }

    PowerlinkDecoderData* d = (PowerlinkDecoderData*)DEC_MALLOC_CAT(sizeof(PowerlinkDecoderData), MEM_CATEGORY_POWERLINK_DECODER);
    if (!d) { DEC_FREE_CAT(decoder); return NULL; }

    memset(d, 0, sizeof(PowerlinkDecoderData));
    strncpy(d->protocol, "powerlink", sizeof(d->protocol) - 1);
    d->state = POWERLINK_STATE_MSG_TYPE;

    decoder->private_data = d;
    decoder->init = powerlink_init;
    decoder->reset = powerlink_reset;
    decoder->decode = powerlink_decode;
    decoder->get_protocol = powerlink_get_protocol;
    decoder->destroy = powerlink_destroy;
    decoder->get_metadata = NULL;
    decoder->free_metadata = NULL;
    decoder->mem_category = MEM_CATEGORY_POWERLINK_DECODER;
    return decoder;
}

static bool powerlink_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    PowerlinkDecoderData* d = (PowerlinkDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = POWERLINK_STATE_MSG_TYPE;
    d->data_received = 0;
    d->msg_data_received = 0;
    d->frame_count = 0;
    d->error_count = 0;
    d->soc_count = 0;
    d->preq_count = 0;
    d->pres_count = 0;
    d->asnd_count = 0;
    return true;
}

static void powerlink_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    PowerlinkDecoderData* d = (PowerlinkDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = POWERLINK_STATE_MSG_TYPE;
    d->data_received = 0;
    d->msg_data_received = 0;
    d->frame_count = 0;
    d->error_count = 0;
    d->soc_count = 0;
    d->preq_count = 0;
    d->pres_count = 0;
    d->asnd_count = 0;
}

static size_t powerlink_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    (void)is_final; (void)output_buffer; (void)output_capacity;
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;
    PowerlinkDecoderData* d = (PowerlinkDecoderData*)decoder->private_data;

    d->total_bytes += length;
    powerlink_expand_buffer(d, d->buffer_size + length, decoder->mem_category);
    if (d->buffer_capacity < d->buffer_size + length) return 0;

    memcpy(d->buffer + d->buffer_size, data, length);
    d->buffer_size += length;

    size_t offset = 0;
    while (offset < d->buffer_size) {
        PowerlinkStateHandler handler = powerlink_get_state_handler(d->state);
        if (!handler) { d->state = POWERLINK_STATE_ERROR; return 0; }

        bool success = handler(d, d->buffer, d->buffer_size, &offset);
        if (!success) {
            if (d->state == POWERLINK_STATE_ERROR) return 0;
            break;
        }
        if (d->state == POWERLINK_STATE_COMPLETE) {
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

static const char* powerlink_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "powerlink";
    return ((PowerlinkDecoderData*)decoder->private_data)->protocol;
}

static void powerlink_destroy(Decoder* decoder) {
    if (!decoder) return;
    if (decoder->private_data) {
        PowerlinkDecoderData* d = (PowerlinkDecoderData*)decoder->private_data;
        if (d->buffer) DEC_FREE(decoder, d->buffer);
        DEC_FREE(decoder, d);
    }
    DEC_FREE(decoder, decoder);
}
