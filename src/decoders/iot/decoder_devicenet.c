#include "decoders/iot/decoder_devicenet.h"
#include "language_mode.h"
#include "memory_stats_helper.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static bool devicenet_init(Decoder* decoder);
static void devicenet_reset(Decoder* decoder);
static size_t devicenet_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* devicenet_get_protocol(Decoder* decoder);
static void devicenet_destroy(Decoder* decoder);

static bool handle_devicenet_frame_header(DevicenetDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_devicenet_data(DevicenetDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_devicenet_complete(DevicenetDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_devicenet_error(DevicenetDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

static void devicenet_expand_buffer(DevicenetDecoderData* data, size_t needed_size, int mem_category);
static DevicenetStateHandler devicenet_get_state_handler(DevicenetState state);
static void devicenet_parse_data(DevicenetDecoderData* data);

static const DevicenetStateMachineEntry g_devicenet_state_machine[] = {
    {DEVICENET_STATE_FRAME_HEADER, handle_devicenet_frame_header},
    {DEVICENET_STATE_DATA,         handle_devicenet_data},
    {DEVICENET_STATE_COMPLETE,     handle_devicenet_complete},
    {DEVICENET_STATE_ERROR,        handle_devicenet_error},
};

static const char* devicenet_service_name(uint8_t svc) {
    switch (svc) {
    case 0x01: return "Get Attribute All";
    case 0x0E: return "Get Attribute Single";
    case 0x10: return "Set Attribute Single";
    case 0x4B: return "Execute PCCC";
    case 0x4C: return "Read Modify Write";
    case 0x4D: return "Read Tag";
    case 0x4E: return "Write Tag";
    default:   return "Unknown";
    }
}

static const char* devicenet_group_name(uint8_t group) {
    switch (group) {
    case 0: return "Group 1 (Message)";
    case 1: return "Group 2 (I/O Poll)";
    case 2: return "Group 3 (Explicit)";
    case 3: return "Group 4 (Reserved)";
    default: return "Unknown";
    }
}

static void devicenet_expand_buffer(DevicenetDecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;
    size_t new_cap = data->buffer_capacity * 2;
    if (new_cap < needed_size) new_cap = needed_size + 256;
    uint8_t* nb = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_cap, mem_category);
    if (nb) { data->buffer = nb; data->buffer_capacity = new_cap; }
}

static DevicenetStateHandler devicenet_get_state_handler(DevicenetState state) {
    for (size_t i = 0; i < sizeof(g_devicenet_state_machine) / sizeof(g_devicenet_state_machine[0]); i++) {
        if (g_devicenet_state_machine[i].state == state)
            return g_devicenet_state_machine[i].handler;
    }
    return handle_devicenet_error;
}

static bool handle_devicenet_frame_header(DevicenetDecoderData* data,
                                           const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (buffer_size - *offset < DEVICENET_FRAME_HEADER_SIZE) return false;

    const uint8_t* p = buffer + *offset;
    data->can_id = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    data->dlc = p[4];
    *offset += DEVICENET_FRAME_HEADER_SIZE;

    data->group = (data->can_id >> 9) & 0x03;
    data->mac_id = (data->can_id >> 3) & 0x3F;
    data->msg_id = data->can_id & 0x07;

    LANG_PRINT("  [DeviceNet] CAN ID: 0x%08X, Group: %s, MAC: %u, DLC: %u\n",
               "[DeviceNet] CAN ID: 0x%08X, 组: %s, MAC: %u, DLC: %u\n",
               data->can_id, devicenet_group_name(data->group), data->mac_id, data->dlc);

    if (data->dlc > DEVICENET_MAX_DATA_SIZE) {
        data->state = DEVICENET_STATE_ERROR;
        return true;
    }

    data->frame_data_received = 0;
    if (data->dlc == 0) {
        data->frame_count++;
        data->state = DEVICENET_STATE_COMPLETE;
    } else {
        data->state = DEVICENET_STATE_DATA;
    }
    return true;
}

static bool handle_devicenet_data(DevicenetDecoderData* data,
                                   const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    while (data->frame_data_received < data->dlc && *offset < buffer_size) {
        data->frame_data[data->frame_data_received++] = buffer[*offset];
        (*offset)++;
    }
    if (data->frame_data_received < data->dlc) return false;

    devicenet_parse_data(data);
    data->frame_count++;
    data->state = DEVICENET_STATE_COMPLETE;
    return true;
}

static void devicenet_parse_data(DevicenetDecoderData* data) {
    if (data->group == 2 && data->dlc >= 3) {
        /* Group 3 explicit message */
        data->service_code = data->frame_data[1];
        data->class_id = data->frame_data[2];
        data->instance_id = (data->dlc >= 4) ? data->frame_data[3] : 0;
        data->explicit_count++;

        LANG_PRINT("  [DeviceNet] Explicit: Service=%s (0x%02X), Class=%u\n",
                   "[DeviceNet] 显式消息: 服务=%s (0x%02X), 类=%u\n",
                   devicenet_service_name(data->service_code), data->service_code, data->class_id);
    } else if (data->group == 1) {
        data->io_poll_count++;
        LANG_PRINT("  [DeviceNet] I/O Poll Data: %u bytes\n",
                   "[DeviceNet] I/O轮询数据: %u 字节\n", data->dlc);
    }
}

static bool handle_devicenet_complete(DevicenetDecoderData* data,
                                       const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("  [DeviceNet] Frame #%u complete\n",
               "[DeviceNet] 帧 #%u 完成\n", data->frame_count);

    if (*offset < buffer_size) {
        data->state = DEVICENET_STATE_FRAME_HEADER;
        data->data_received = 0;
        data->frame_data_received = 0;
        return true;
    }
    return true;
}

static bool handle_devicenet_error(DevicenetDecoderData* data,
                                    const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    (void)buffer; (void)buffer_size; (void)offset;
    LANG_PRINT_SIMPLE("  [DeviceNet] Error state\n", "[DeviceNet] 错误状态\n");
    data->error_count++;
    return false;
}

Decoder* devicenet_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_DEVICENET_DECODER);
    if (!decoder) { return NULL; }

    DevicenetDecoderData* d = (DevicenetDecoderData*)DEC_MALLOC_CAT(sizeof(DevicenetDecoderData), MEM_CATEGORY_DEVICENET_DECODER);
    if (!d) { DEC_FREE_CAT(decoder); return NULL; }

    memset(d, 0, sizeof(DevicenetDecoderData));
    strncpy(d->protocol, "devicenet", sizeof(d->protocol) - 1);
    d->state = DEVICENET_STATE_FRAME_HEADER;

    decoder->private_data = d;
    decoder->init = devicenet_init;
    decoder->reset = devicenet_reset;
    decoder->decode = devicenet_decode;
    decoder->get_protocol = devicenet_get_protocol;
    decoder->destroy = devicenet_destroy;
    decoder->get_metadata = NULL;
    decoder->free_metadata = NULL;
    decoder->mem_category = MEM_CATEGORY_DEVICENET_DECODER;
    return decoder;
}

static bool devicenet_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    DevicenetDecoderData* d = (DevicenetDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = DEVICENET_STATE_FRAME_HEADER;
    d->data_received = 0;
    d->frame_data_received = 0;
    d->frame_count = 0;
    d->error_count = 0;
    d->explicit_count = 0;
    d->io_poll_count = 0;
    return true;
}

static void devicenet_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    DevicenetDecoderData* d = (DevicenetDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = DEVICENET_STATE_FRAME_HEADER;
    d->data_received = 0;
    d->frame_data_received = 0;
    d->frame_count = 0;
    d->error_count = 0;
    d->explicit_count = 0;
    d->io_poll_count = 0;
}

static size_t devicenet_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    (void)is_final; (void)output_buffer; (void)output_capacity;
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;
    DevicenetDecoderData* d = (DevicenetDecoderData*)decoder->private_data;

    d->total_bytes += length;
    devicenet_expand_buffer(d, d->buffer_size + length, decoder->mem_category);
    if (d->buffer_capacity < d->buffer_size + length) return 0;

    memcpy(d->buffer + d->buffer_size, data, length);
    d->buffer_size += length;

    size_t offset = 0;
    while (offset < d->buffer_size) {
        DevicenetStateHandler handler = devicenet_get_state_handler(d->state);
        if (!handler) { d->state = DEVICENET_STATE_ERROR; return 0; }

        bool success = handler(d, d->buffer, d->buffer_size, &offset);
        if (!success) {
            if (d->state == DEVICENET_STATE_ERROR) return 0;
            break;
        }
        if (d->state == DEVICENET_STATE_COMPLETE) {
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

static const char* devicenet_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "devicenet";
    return ((DevicenetDecoderData*)decoder->private_data)->protocol;
}

static void devicenet_destroy(Decoder* decoder) {
    if (!decoder) return;
    if (decoder->private_data) {
        DevicenetDecoderData* d = (DevicenetDecoderData*)decoder->private_data;
        if (d->buffer) DEC_FREE(decoder, d->buffer);
        DEC_FREE(decoder, d);
    }
    DEC_FREE(decoder, decoder);
}
