#include "decoders/iot/decoder_dnp3.h"
#include "memory_stats_helper.h"
#include "language_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* 内部函数声明 */
static bool dnp3_init(Decoder* decoder);
static void dnp3_reset(Decoder* decoder);
static size_t dnp3_decode(Decoder* decoder, const uint8_t* data, size_t length,
                           bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* dnp3_get_protocol(Decoder* decoder);
static void dnp3_destroy(Decoder* decoder);

/* 状态处理函数声明 */
static bool handle_dnp3_start(Dnp3DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_dnp3_link_header(Dnp3DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_dnp3_data_blocks(Dnp3DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_dnp3_complete(Dnp3DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_dnp3_error(Dnp3DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

/* 辅助函数 */
static void dnp3_expand_buffer(Dnp3DecoderData* data, size_t needed_size, int mem_category);
static Dnp3StateHandler dnp3_get_handler(Dnp3State state);
static const char* dnp3_fc_name(uint8_t fc);
static void dnp3_strip_crcs(Dnp3DecoderData* data);
static void dnp3_parse_transport(Dnp3DecoderData* data);
static void dnp3_parse_application(Dnp3DecoderData* data);

/* 状态机映射表 */
static const Dnp3StateMachineEntry g_dnp3_state_machine[] = {
    {DNP3_STATE_START,       handle_dnp3_start},
    {DNP3_STATE_LINK_HEADER, handle_dnp3_link_header},
    {DNP3_STATE_DATA_BLOCKS, handle_dnp3_data_blocks},
    {DNP3_STATE_COMPLETE,    handle_dnp3_complete},
    {DNP3_STATE_ERROR,       handle_dnp3_error},
};

/* ============================================================ */
/* 辅助函数实现                                                  */
/* ============================================================ */

static const char* dnp3_fc_name(uint8_t fc) {
    switch (fc) {
    case DNP3_FC_CONFIRM:           return "Confirm";
    case DNP3_FC_READ:              return "Read";
    case DNP3_FC_WRITE:             return "Write";
    case DNP3_FC_SELECT:            return "Select";
    case DNP3_FC_OPERATE:           return "Operate";
    case DNP3_FC_DIRECT_OPERATE:    return "Direct Operate";
    case DNP3_FC_DIRECT_OPERATE_NR: return "Direct Operate No Ack";
    case DNP3_FC_IMMED_FREEZE:      return "Immediate Freeze";
    case DNP3_FC_IMMED_FREEZE_NR:   return "Immediate Freeze No Ack";
    case DNP3_FC_FREEZE_CLEAR:      return "Freeze and Clear";
    case DNP3_FC_FREEZE_CLEAR_NR:   return "Freeze and Clear No Ack";
    case DNP3_FC_FREEZE_AT_TIME:    return "Freeze With Time";
    case DNP3_FC_FREEZE_AT_TIME_NR: return "Freeze With Time No Ack";
    case DNP3_FC_COLD_RESTART:      return "Cold Restart";
    case DNP3_FC_WARM_RESTART:      return "Warm Restart";
    case DNP3_FC_INIT_DATA:         return "Initialize Data";
    case DNP3_FC_INIT_APP:          return "Initialize Application";
    case DNP3_FC_START_APP:         return "Start Application";
    case DNP3_FC_STOP_APP:          return "Stop Application";
    case DNP3_FC_DISABLE_UNSOL:     return "Disable Unsolicited";
    case DNP3_FC_ENABLE_UNSOL:      return "Enable Unsolicited";
    case DNP3_FC_ASSIGN_CLASS:      return "Assign Class";
    case DNP3_FC_DELAY_MEASURE:     return "Delay Measurement";
    case DNP3_FC_RESPONSE:          return "Response";
    case DNP3_FC_UNSOLICITED_RESP:  return "Unsolicited Response";
    default:                        return "Unknown";
    }
}

static void dnp3_expand_buffer(Dnp3DecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;
    size_t new_cap = data->buffer_capacity * 2;
    if (new_cap < needed_size) new_cap = needed_size + 256;
    uint8_t* nb = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_cap, mem_category);
    if (nb) { data->buffer = nb; data->buffer_capacity = new_cap; }
}

static Dnp3StateHandler dnp3_get_handler(Dnp3State state) {
    for (size_t i = 0; i < sizeof(g_dnp3_state_machine) / sizeof(g_dnp3_state_machine[0]); i++) {
        if (g_dnp3_state_machine[i].state == state)
            return g_dnp3_state_machine[i].handler;
    }
    return handle_dnp3_error;
}

static void dnp3_strip_crcs(Dnp3DecoderData* data) {
    data->stripped_len = 0;
    size_t rpos = 0;
    size_t raw_len = data->data_received;
    while (rpos < raw_len && data->stripped_len < sizeof(data->stripped_data)) {
        size_t remaining = raw_len - rpos;
        size_t block_data;
        if (remaining >= 18) block_data = 16;
        else if (remaining > 2) block_data = remaining - 2;
        else break;
        size_t copy = block_data;
        if (data->stripped_len + copy > sizeof(data->stripped_data))
            copy = sizeof(data->stripped_data) - data->stripped_len;
        memcpy(data->stripped_data + data->stripped_len, data->raw_data + rpos, copy);
        data->stripped_len += copy;
        rpos += block_data + 2;
    }
}

static void dnp3_parse_transport(Dnp3DecoderData* data) {
    if (data->stripped_len < 1) return;
    uint8_t t = data->stripped_data[0];
    data->transport.fir = (t & 0x40) != 0;
    data->transport.fin = (t & 0x80) != 0;
    data->transport.sequence = t & 0x3F;

    LANG_PRINT("  [DNP3] Transport: FIR=%u, FIN=%u, SEQ=%u\n",
               "[DNP3] 传输层: FIR=%u, FIN=%u, SEQ=%u\n",
               data->transport.fir ? 1 : 0, data->transport.fin ? 1 : 0,
               data->transport.sequence);
}

static void dnp3_parse_application(Dnp3DecoderData* data) {
    if (data->stripped_len < 3) return;

    uint8_t ctrl = data->stripped_data[1];
    data->app.control = ctrl;
    data->app.fir = (ctrl & 0x80) != 0;
    data->app.fin = (ctrl & 0x40) != 0;
    data->app.con = (ctrl & 0x20) != 0;
    data->app.uns = (ctrl & 0x10) != 0;
    data->app.sequence = ctrl & 0x0F;
    data->app.function_code = data->stripped_data[2];
    data->app.has_iin = false;

    LANG_PRINT("  [DNP3] Application: FC=0x%02X (%s), SEQ=%u\n",
               "[DNP3] 应用层: FC=0x%02X (%s), SEQ=%u\n",
               data->app.function_code, dnp3_fc_name(data->app.function_code),
               data->app.sequence);

    size_t pos = 3;

    /* 响应帧有IIN */
    if (data->app.function_code == DNP3_FC_RESPONSE ||
        data->app.function_code == DNP3_FC_UNSOLICITED_RESP) {
        if (data->stripped_len >= 5) {
            data->app.iin = (uint16_t)data->stripped_data[3] | ((uint16_t)data->stripped_data[4] << 8);
            data->app.has_iin = true;
            data->response_count++;
            LANG_PRINT("  [DNP3] IIN: 0x%04X\n", "[DNP3] IIN: 0x%04X\n", data->app.iin);
            pos = 5;
        }
    } else {
        data->request_count++;
    }

    /* 解析对象头 */
    data->object_count = 0;
    while (pos + 3 <= data->stripped_len && data->object_count < 16) {
        Dnp3ObjectHeader* obj = &data->objects[data->object_count];
        obj->group = data->stripped_data[pos];
        obj->variation = data->stripped_data[pos + 1];
        obj->qualifier = data->stripped_data[pos + 2];
        obj->range_code = obj->qualifier & 0x0F;
        obj->start = 0;
        obj->stop = 0;
        obj->count = 0;
        pos += 3;

        /* 根据qualifier解析范围 */
        switch (obj->range_code) {
        case 0x00: /* 1-byte start/stop */
            if (pos + 2 <= data->stripped_len) {
                obj->start = data->stripped_data[pos];
                obj->stop = data->stripped_data[pos + 1];
                pos += 2;
            }
            break;
        case 0x01: /* 2-byte start/stop */
            if (pos + 4 <= data->stripped_len) {
                obj->start = (uint16_t)data->stripped_data[pos] | ((uint16_t)data->stripped_data[pos + 1] << 8);
                obj->stop = (uint16_t)data->stripped_data[pos + 2] | ((uint16_t)data->stripped_data[pos + 3] << 8);
                pos += 4;
            }
            break;
        case 0x06: /* all objects, no range */
            break;
        case 0x07: /* 1-byte count */
            if (pos + 1 <= data->stripped_len) {
                obj->count = data->stripped_data[pos];
                pos += 1;
            }
            break;
        case 0x08: /* 2-byte count */
            if (pos + 2 <= data->stripped_len) {
                obj->count = (uint16_t)data->stripped_data[pos] | ((uint16_t)data->stripped_data[pos + 1] << 8);
                pos += 2;
            }
            break;
        default:
            break;
        }

        LANG_PRINT("  [DNP3] Object: Group=%u, Var=%u, Qualifier=0x%02X\n",
                   "[DNP3] 对象: 组=%u, 变体=%u, 限定符=0x%02X\n",
                   obj->group, obj->variation, obj->qualifier);
        data->object_count++;
        break; /* 简化：只解析第一个对象头 */
    }
}

/* ============================================================ */
/* 状态处理函数                                                  */
/* ============================================================ */

static bool handle_dnp3_start(Dnp3DecoderData* data,
                               const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    while (data->start_received < 2 && *offset < buffer_size) {
        uint8_t b = buffer[*offset];
        if (data->start_received == 0) {
            if (b != DNP3_START_BYTES_0) {
                LANG_PRINT("  [DNP3] Invalid start byte 0: 0x%02X\n",
                           "[DNP3] 无效起始字节0: 0x%02X\n", b);
                data->state = DNP3_STATE_ERROR;
                return false;
            }
        } else {
            if (b != DNP3_START_BYTES_1) {
                LANG_PRINT("  [DNP3] Invalid start byte 1: 0x%02X\n",
                           "[DNP3] 无效起始字节1: 0x%02X\n", b);
                data->state = DNP3_STATE_ERROR;
                return false;
            }
        }
        data->start_received++;
        (*offset)++;
    }
    if (data->start_received < 2) return false;

    data->link_header_received = 0;
    data->state = DNP3_STATE_LINK_HEADER;
    return true;
}

static bool handle_dnp3_link_header(Dnp3DecoderData* data,
                                     const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    /* 需要: len(1) + ctrl(1) + dest(2) + src(2) + crc(2) = 8 bytes */
    while (data->link_header_received < 8 && *offset < buffer_size) {
        data->link_header_buf[data->link_header_received] = buffer[*offset];
        (*offset)++;
        data->link_header_received++;
    }
    if (data->link_header_received < 8) return false;

    data->link.length = data->link_header_buf[0];
    data->link.control = data->link_header_buf[1];
    data->link.dir = (data->link.control & 0x80) != 0;
    data->link.prm = (data->link.control & 0x40) != 0;
    data->link.fcb = (data->link.control & 0x20) != 0;
    data->link.fcv = (data->link.control & 0x10) != 0;
    data->link.link_fc = data->link.control & 0x0F;
    data->link.destination = (uint16_t)data->link_header_buf[2] | ((uint16_t)data->link_header_buf[3] << 8);
    data->link.source = (uint16_t)data->link_header_buf[4] | ((uint16_t)data->link_header_buf[5] << 8);
    data->link.crc = (uint16_t)data->link_header_buf[6] | ((uint16_t)data->link_header_buf[7] << 8);

    LANG_PRINT("  [DNP3] Link: Len=%u, Ctrl=0x%02X (DIR=%u, PRM=%u), Dest=%u, Src=%u\n",
               "[DNP3] 链路层: 长度=%u, 控制=0x%02X (DIR=%u, PRM=%u), 目标=%u, 源=%u\n",
               data->link.length, data->link.control,
               data->link.dir ? 1 : 0, data->link.prm ? 1 : 0,
               data->link.destination, data->link.source);

    /* link.length 包含 ctrl(1) + dest(2) + src(2) + user_data
     * user_data = link.length - 5 */
    if (data->link.length <= 5) {
        /* 无数据块 */
        data->data_expected = 0;
        data->data_received = 0;
        data->frame_count++;
        data->state = DNP3_STATE_COMPLETE;
        return true;
    }

    size_t user_data_len = data->link.length - 5;
    /* 数据块: 每16字节数据+2字节CRC, 最后一块可能不满 */
    size_t full_blocks = user_data_len / 16;
    size_t remainder = user_data_len % 16;
    data->data_expected = full_blocks * 18 + (remainder > 0 ? remainder + 2 : 0);
    data->data_received = 0;
    data->state = DNP3_STATE_DATA_BLOCKS;
    return true;
}

static bool handle_dnp3_data_blocks(Dnp3DecoderData* data,
                                     const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    while (data->data_received < data->data_expected && *offset < buffer_size) {
        if (data->data_received < sizeof(data->raw_data))
            data->raw_data[data->data_received] = buffer[*offset];
        (*offset)++;
        data->data_received++;
    }
    if (data->data_received < data->data_expected) return false;

    /* 剥离CRC */
    dnp3_strip_crcs(data);

    /* 解析传输层和应用层 */
    dnp3_parse_transport(data);
    dnp3_parse_application(data);

    data->frame_count++;
    data->state = DNP3_STATE_COMPLETE;
    return true;
}

static bool handle_dnp3_complete(Dnp3DecoderData* data,
                                  const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset < buffer_size) {
        data->state = DNP3_STATE_START;
        data->start_received = 0;
        data->link_header_received = 0;
        data->data_received = 0;
        return true;
    }
    return true;
}

static bool handle_dnp3_error(Dnp3DecoderData* data,
                               const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("  [DNP3] Error state\n", "[DNP3] 错误状态\n");
    data->error_count++;
    return false;
}

/* ============================================================ */
/* 解码器接口实现                                                */
/* ============================================================ */

Decoder* dnp3_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_DNP3_DECODER);
    if (!decoder) { return NULL; }

    Dnp3DecoderData* d = (Dnp3DecoderData*)DEC_MALLOC_CAT(sizeof(Dnp3DecoderData), MEM_CATEGORY_DNP3_DECODER);
    if (!d) { DEC_FREE_CAT(decoder); return NULL; }

    memset(d, 0, sizeof(Dnp3DecoderData));
    strncpy(d->protocol, "dnp3", sizeof(d->protocol) - 1);
    d->state = DNP3_STATE_START;

    decoder->private_data = d;
    decoder->init = dnp3_init;
    decoder->reset = dnp3_reset;
    decoder->decode = dnp3_decode;
    decoder->get_protocol = dnp3_get_protocol;
    decoder->destroy = dnp3_destroy;
    decoder->get_metadata = NULL;
    decoder->free_metadata = NULL;
    decoder->mem_category = MEM_CATEGORY_DNP3_DECODER;
    return decoder;
}

static bool dnp3_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    Dnp3DecoderData* d = (Dnp3DecoderData*)decoder->private_data;
    memset(&d->link, 0, sizeof(d->link));
    memset(&d->transport, 0, sizeof(d->transport));
    memset(&d->app, 0, sizeof(d->app));
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = DNP3_STATE_START;
    d->start_received = 0;
    d->link_header_received = 0;
    d->data_received = 0;
    d->stripped_len = 0;
    d->object_count = 0;
    d->frame_count = 0;
    d->request_count = 0;
    d->response_count = 0;
    d->error_count = 0;
    return true;
}

static void dnp3_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    Dnp3DecoderData* d = (Dnp3DecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = DNP3_STATE_START;
    d->start_received = 0;
    d->link_header_received = 0;
    d->data_received = 0;
    d->stripped_len = 0;
    d->object_count = 0;
    d->frame_count = 0;
    d->request_count = 0;
    d->response_count = 0;
    d->error_count = 0;
}

static size_t dnp3_decode(Decoder* decoder, const uint8_t* data, size_t length,
                           bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;
    Dnp3DecoderData* d = (Dnp3DecoderData*)decoder->private_data;

    d->total_bytes += length;

    dnp3_expand_buffer(d, d->buffer_size + length, decoder->mem_category);
    if (d->buffer_capacity < d->buffer_size + length) return 0;

    memcpy(d->buffer + d->buffer_size, data, length);
    d->buffer_size += length;

    size_t offset = 0;
    while (offset < d->buffer_size) {
        Dnp3StateHandler handler = dnp3_get_handler(d->state);
        if (!handler) { d->state = DNP3_STATE_ERROR; return 0; }

        bool success = handler(d, d->buffer, d->buffer_size, &offset);
        if (!success) {
            if (d->state == DNP3_STATE_ERROR) return 0;
            break;
        }
        if (d->state == DNP3_STATE_COMPLETE) {
            if (offset >= d->buffer_size) break;
            continue;
        }
    }

    if (offset > 0) {
        size_t remaining = d->buffer_size - offset;
        if (remaining > 0) memmove(d->buffer, d->buffer + offset, remaining);
        d->buffer_size = remaining;
    }

    /* 如果成功解析了帧，输出解码结果 */
    if (d->frame_count > 0 && output_buffer && output_capacity > 0) {
        const char* fc_name = dnp3_fc_name(d->app.function_code);
        bool is_anomaly = false;

        /* 检测异常：Direct Operate等危险操作 */
        if (d->app.function_code == DNP3_FC_DIRECT_OPERATE ||
            d->app.function_code == DNP3_FC_DIRECT_OPERATE_NR ||
            d->app.function_code == DNP3_FC_COLD_RESTART ||
            d->app.function_code == DNP3_FC_WARM_RESTART) {
            is_anomaly = true;
        }

        int written;
        if (is_anomaly) {
            written = snprintf((char*)output_buffer, output_capacity,
                "[DNP3] Frame: FC=0x%02X (%s), Src=%u, Dst=%u, Frames=%u [ANOMALY]",
                d->app.function_code, fc_name,
                d->link.source, d->link.destination, d->frame_count);
        } else {
            written = snprintf((char*)output_buffer, output_capacity,
                "[DNP3] Frame: FC=0x%02X (%s), Src=%u, Dst=%u, Frames=%u",
                d->app.function_code, fc_name,
                d->link.source, d->link.destination, d->frame_count);
        }

        if (written > 0) {
            return (size_t)written < output_capacity ? (size_t)written : output_capacity - 1;
        }
    }

    return 0;
}

static const char* dnp3_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "dnp3";
    return ((Dnp3DecoderData*)decoder->private_data)->protocol;
}

static void dnp3_destroy(Decoder* decoder) {
    if (!decoder) return;
    if (decoder->private_data) {
        Dnp3DecoderData* d = (Dnp3DecoderData*)decoder->private_data;
        if (d->buffer) DEC_FREE(decoder, d->buffer);
        DEC_FREE(decoder, d);
    }
    DEC_FREE(decoder, decoder);
}
