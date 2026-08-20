#include "decoders/iot/decoder_iec104.h"
#include "memory_stats_helper.h"
#include "language_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* 内部函数声明 */
static bool iec104_init(Decoder* decoder);
static void iec104_reset(Decoder* decoder);
static size_t iec104_decode(Decoder* decoder, const uint8_t* data, size_t length,
                             bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* iec104_get_protocol(Decoder* decoder);
static void iec104_destroy(Decoder* decoder);

/* 状态处理函数声明 */
static bool handle_start(Iec104DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_length(Iec104DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_control(Iec104DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_asdu(Iec104DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_complete(Iec104DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_error(Iec104DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

/* 辅助函数 */
static void iec104_expand_buffer(Iec104DecoderData* data, size_t needed_size, int mem_category);
static Iec104StateHandler iec104_get_handler(Iec104State state);
static void iec104_parse_asdu(Iec104DecoderData* data);
static const char* iec104_type_name(uint8_t type_id);
static const char* iec104_cot_name(uint8_t cot);
static const char* iec104_u_func_name(uint8_t func);
static const char* iec104_frame_type_name(Iec104FrameType ft);

/* 状态机映射表 */
static const Iec104StateMachineEntry g_iec104_state_machine[] = {
    {IEC104_STATE_START,    handle_start},
    {IEC104_STATE_LENGTH,   handle_length},
    {IEC104_STATE_CONTROL,  handle_control},
    {IEC104_STATE_ASDU,     handle_asdu},
    {IEC104_STATE_COMPLETE, handle_complete},
    {IEC104_STATE_ERROR,    handle_error},
};

/* ============================================================ */
/* 辅助函数实现                                                  */
/* ============================================================ */

static const char* iec104_type_name(uint8_t type_id) {
    switch (type_id) {
    case 1:   return "M_SP_NA_1 (Single-point)";
    case 3:   return "M_DP_NA_1 (Double-point)";
    case 5:   return "M_ST_NA_1 (Step position)";
    case 7:   return "M_BO_NA_1 (Bitstring 32)";
    case 9:   return "M_ME_NA_1 (Measured normalized)";
    case 11:  return "M_ME_NB_1 (Measured scaled)";
    case 13:  return "M_ME_NC_1 (Measured short float)";
    case 15:  return "M_IT_NA_1 (Integrated totals)";
    case 30:  return "M_SP_TB_1 (Single-point w/ time)";
    case 31:  return "M_DP_TB_1 (Double-point w/ time)";
    case 45:  return "C_SC_NA_1 (Single command)";
    case 46:  return "C_DC_NA_1 (Double command)";
    case 47:  return "C_RC_NA_1 (Regulating step)";
    case 48:  return "C_SE_NA_1 (Set-point normalized)";
    case 49:  return "C_SE_NB_1 (Set-point scaled)";
    case 50:  return "C_SE_NC_1 (Set-point short float)";
    case 58:  return "C_SC_TA_1 (Single cmd w/ time)";
    case 100: return "C_IC_NA_1 (Interrogation)";
    case 101: return "C_CI_NA_1 (Counter interrogation)";
    case 102: return "C_RD_NA_1 (Read command)";
    case 103: return "C_CS_NA_1 (Clock sync)";
    case 104: return "C_TS_NA_1 (Test command)";
    case 105: return "C_RP_NA_1 (Reset process)";
    case 110: return "P_ME_NA_1 (Parameter normalized)";
    case 111: return "P_ME_NB_1 (Parameter scaled)";
    default:  return "Unknown";
    }
}

static const char* iec104_cot_name(uint8_t cot) {
    switch (cot & 0x3F) {
    case 1:  return "periodic/cyclic";
    case 2:  return "background";
    case 3:  return "spontaneous";
    case 4:  return "initialized";
    case 5:  return "request";
    case 6:  return "activation";
    case 7:  return "activation confirm";
    case 8:  return "deactivation";
    case 9:  return "deactivation confirm";
    case 10: return "activation termination";
    case 13: return "file transfer";
    case 20: return "interrogated by station";
    case 37: return "interrogated by group 1";
    case 44: return "unknown type";
    case 45: return "unknown cause";
    case 46: return "unknown ASDU address";
    case 47: return "unknown IOA";
    default: return "unknown";
    }
}

static const char* iec104_u_func_name(uint8_t func) {
    if (func & IEC104_U_STARTDT_ACT) return "STARTDT act";
    if (func & IEC104_U_STARTDT_CON) return "STARTDT con";
    if (func & IEC104_U_STOPDT_ACT)  return "STOPDT act";
    if (func & IEC104_U_STOPDT_CON)  return "STOPDT con";
    if (func & IEC104_U_TESTFR_ACT)  return "TESTFR act";
    if (func & IEC104_U_TESTFR_CON)  return "TESTFR con";
    return "Unknown";
}

static const char* iec104_frame_type_name(Iec104FrameType ft) {
    switch (ft) {
    case IEC104_FRAME_I: return "I-Frame";
    case IEC104_FRAME_S: return "S-Frame";
    case IEC104_FRAME_U: return "U-Frame";
    default: return "Unknown";
    }
}

static void iec104_expand_buffer(Iec104DecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;
    size_t new_cap = data->buffer_capacity * 2;
    if (new_cap < needed_size) new_cap = needed_size + 256;
    uint8_t* nb = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_cap, mem_category);
    if (nb) { data->buffer = nb; data->buffer_capacity = new_cap; }
}

static Iec104StateHandler iec104_get_handler(Iec104State state) {
    for (size_t i = 0; i < sizeof(g_iec104_state_machine) / sizeof(g_iec104_state_machine[0]); i++) {
        if (g_iec104_state_machine[i].state == state)
            return g_iec104_state_machine[i].handler;
    }
    return handle_error;
}

/* ============================================================ */
/* 状态处理函数                                                  */
/* ============================================================ */

static bool handle_start(Iec104DecoderData* data,
                          const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset >= buffer_size) return false;

    uint8_t b = buffer[*offset];
    if (b != IEC104_START_BYTE) {
        LANG_PRINT("  [IEC 104] Invalid start byte: 0x%02X (expected 0x68)\n",
                   "[IEC 104] 无效起始字节: 0x%02X (期望 0x68)\n", b);
        data->error_count++;
        data->state = IEC104_STATE_ERROR;
        return false;
    }
    (*offset)++;
    data->state = IEC104_STATE_LENGTH;
    return true;
}

static bool handle_length(Iec104DecoderData* data,
                           const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset >= buffer_size) return false;

    data->apdu_length = buffer[*offset];
    (*offset)++;

    if (data->apdu_length < IEC104_MIN_APDU_SIZE || data->apdu_length > IEC104_MAX_APDU_SIZE) {
        LANG_PRINT("  [IEC 104] Invalid APDU length: %u\n",
                   "[IEC 104] 无效APDU长度: %u\n", data->apdu_length);
        data->error_count++;
        data->state = IEC104_STATE_ERROR;
        return false;
    }

    data->control_received = 0;
    data->state = IEC104_STATE_CONTROL;
    return true;
}

static bool handle_control(Iec104DecoderData* data,
                            const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    while (data->control_received < IEC104_CTRL_SIZE && *offset < buffer_size) {
        data->control[data->control_received] = buffer[*offset];
        (*offset)++;
        data->control_received++;
    }
    if (data->control_received < IEC104_CTRL_SIZE) return false;

    /* 判断帧类型 */
    uint8_t ctrl1 = data->control[0];
    if ((ctrl1 & 0x03) == 0x03) {
        data->frame_type = IEC104_FRAME_U;
        data->u_function = ctrl1;
        data->u_frame_count++;

        LANG_PRINT("  [IEC 104] U-Frame: %s (APDU len=%u)\n",
                   "[IEC 104] U帧: %s (APDU长度=%u)\n",
                   iec104_u_func_name(ctrl1), data->apdu_length);

        /* 更新会话状态 */
        if (ctrl1 & IEC104_U_STARTDT_ACT) data->started = true;
        else if (ctrl1 & IEC104_U_STOPDT_ACT) data->started = false;

        data->frame_count++;
        data->state = IEC104_STATE_COMPLETE;
    } else if ((ctrl1 & 0x01) == 0x01) {
        data->frame_type = IEC104_FRAME_S;
        data->recv_seq = ((uint16_t)data->control[2] >> 1) | ((uint16_t)data->control[3] << 7);
        data->s_frame_count++;

        LANG_PRINT("  [IEC 104] S-Frame: Recv Seq=%u (APDU len=%u)\n",
                   "[IEC 104] S帧: 接收序号=%u (APDU长度=%u)\n",
                   data->recv_seq, data->apdu_length);

        data->frame_count++;
        data->state = IEC104_STATE_COMPLETE;
    } else {
        data->frame_type = IEC104_FRAME_I;
        data->send_seq = ((uint16_t)data->control[0] >> 1) | ((uint16_t)data->control[1] << 7);
        data->recv_seq = ((uint16_t)data->control[2] >> 1) | ((uint16_t)data->control[3] << 7);
        data->i_frame_count++;

        LANG_PRINT("  [IEC 104] I-Frame: Send Seq=%u, Recv Seq=%u (APDU len=%u)\n",
                   "[IEC 104] I帧: 发送序号=%u, 接收序号=%u (APDU长度=%u)\n",
                   data->send_seq, data->recv_seq, data->apdu_length);

        /* I-frame有ASDU数据 */
        data->asdu_expected = data->apdu_length - IEC104_CTRL_SIZE;
        data->asdu_received = 0;
        if (data->asdu_expected > 0) {
            data->state = IEC104_STATE_ASDU;
        } else {
            data->frame_count++;
            data->state = IEC104_STATE_COMPLETE;
        }
    }
    return true;
}

static bool handle_asdu(Iec104DecoderData* data,
                         const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    while (data->asdu_received < data->asdu_expected && *offset < buffer_size) {
        if (data->asdu_received < sizeof(data->asdu_buffer))
            data->asdu_buffer[data->asdu_received] = buffer[*offset];
        (*offset)++;
        data->asdu_received++;
    }
    if (data->asdu_received < data->asdu_expected) return false;

    /* 解析ASDU */
    iec104_parse_asdu(data);
    data->frame_count++;
    data->state = IEC104_STATE_COMPLETE;
    return true;
}

static bool handle_complete(Iec104DecoderData* data,
                             const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    /* 如果还有数据，准备解析下一帧 */
    if (*offset < buffer_size) {
        data->state = IEC104_STATE_START;
        data->control_received = 0;
        data->asdu_received = 0;
        return true;
    }
    return true;
}

static bool handle_error(Iec104DecoderData* data,
                          const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("  [IEC 104] Error state\n", "[IEC 104] 错误状态\n");
    data->error_count++;
    return false;
}

/* ============================================================ */
/* ASDU 解析                                                     */
/* ============================================================ */

static void iec104_parse_asdu(Iec104DecoderData* data) {
    memset(&data->asdu, 0, sizeof(Iec104AsduInfo));

    const uint8_t* buf = data->asdu_buffer;
    size_t len = data->asdu_received;

    if (len < IEC104_ASDU_HEADER_SIZE) {
        LANG_PRINT("  [IEC 104] ASDU too short: %zu bytes\n",
                   "[IEC 104] ASDU过短: %zu 字节\n", len);
        return;
    }

    data->asdu.type_id = buf[0];
    data->asdu.vsq = buf[1];
    data->asdu.num_objects = buf[1] & 0x7F;
    data->asdu.sq = (buf[1] & 0x80) != 0;
    data->asdu.cot = buf[2] & 0x3F;
    data->asdu.test_bit = (buf[2] & 0x80) != 0;
    data->asdu.pn_bit = (buf[2] & 0x40) != 0;
    data->asdu.originator_addr = buf[3];
    data->asdu.common_addr = (uint16_t)buf[4] | ((uint16_t)buf[5] << 8);

    LANG_PRINT("  [IEC 104] ASDU: Type=%u (%s)\n",
               "[IEC 104] ASDU: 类型=%u (%s)\n",
               data->asdu.type_id, iec104_type_name(data->asdu.type_id));
    LANG_PRINT("  [IEC 104]   VSQ: SQ=%u, NumObj=%u\n",
               "[IEC 104]   VSQ: SQ=%u, 对象数=%u\n",
               data->asdu.sq ? 1 : 0, data->asdu.num_objects);
    LANG_PRINT("  [IEC 104]   COT: %u (%s)%s%s\n",
               "[IEC 104]   传送原因: %u (%s)%s%s\n",
               data->asdu.cot, iec104_cot_name(data->asdu.cot),
               data->asdu.test_bit ? " [TEST]" : "",
               data->asdu.pn_bit ? " [NEG]" : "");
    LANG_PRINT("  [IEC 104]   Common Address: %u\n",
               "[IEC 104]   公共地址: %u\n", data->asdu.common_addr);

    /* 解析IOA */
    size_t pos = IEC104_ASDU_HEADER_SIZE;
    if (pos + IEC104_IOA_SIZE <= len) {
        data->asdu.ioa = (uint32_t)buf[pos] |
                          ((uint32_t)buf[pos + 1] << 8) |
                          ((uint32_t)buf[pos + 2] << 16);
        LANG_PRINT("  [IEC 104]   IOA: %u\n",
                   "[IEC 104]   信息对象地址: %u\n", data->asdu.ioa);
        pos += IEC104_IOA_SIZE;
    }

    /* 存储剩余数据 */
    if (pos < len) {
        size_t copy_len = len - pos;
        if (copy_len > sizeof(data->asdu.data))
            copy_len = sizeof(data->asdu.data);
        memcpy(data->asdu.data, buf + pos, copy_len);
        data->asdu.data_length = copy_len;
    }
}

/* ============================================================ */
/* 解码器接口实现                                                */
/* ============================================================ */

Decoder* iec104_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_IEC104_DECODER);
    if (!decoder) { return NULL; }

    Iec104DecoderData* d = (Iec104DecoderData*)DEC_MALLOC_CAT(sizeof(Iec104DecoderData), MEM_CATEGORY_IEC104_DECODER);
    if (!d) { DEC_FREE_CAT(decoder); return NULL; }

    memset(d, 0, sizeof(Iec104DecoderData));
    strncpy(d->protocol, "iec104", sizeof(d->protocol) - 1);
    d->state = IEC104_STATE_START;

    decoder->private_data = d;
    decoder->init = iec104_init;
    decoder->reset = iec104_reset;
    decoder->decode = iec104_decode;
    decoder->get_protocol = iec104_get_protocol;
    decoder->destroy = iec104_destroy;
    decoder->get_metadata = NULL;
    decoder->free_metadata = NULL;
    decoder->mem_category = MEM_CATEGORY_IEC104_DECODER;
    return decoder;
}

static bool iec104_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    Iec104DecoderData* d = (Iec104DecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = IEC104_STATE_START;
    d->control_received = 0;
    d->asdu_received = 0;
    d->send_seq = 0;
    d->recv_seq = 0;
    d->started = false;
    d->frame_count = 0;
    d->i_frame_count = 0;
    d->s_frame_count = 0;
    d->u_frame_count = 0;
    d->error_count = 0;
    return true;
}

static void iec104_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    Iec104DecoderData* d = (Iec104DecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = IEC104_STATE_START;
    d->control_received = 0;
    d->asdu_received = 0;
    d->send_seq = 0;
    d->recv_seq = 0;
    d->started = false;
    d->frame_count = 0;
    d->i_frame_count = 0;
    d->s_frame_count = 0;
    d->u_frame_count = 0;
    d->error_count = 0;
}

static size_t iec104_decode(Decoder* decoder, const uint8_t* data, size_t length,
                             bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;
    Iec104DecoderData* d = (Iec104DecoderData*)decoder->private_data;

    d->total_bytes += length;

    /* 扩展缓冲区并存储数据 */
    iec104_expand_buffer(d, d->buffer_size + length, decoder->mem_category);
    if (d->buffer_capacity < d->buffer_size + length) return 0;

    memcpy(d->buffer + d->buffer_size, data, length);
    d->buffer_size += length;

    /* 状态机解析 */
    size_t offset = 0;

    while (offset < d->buffer_size) {
        Iec104StateHandler handler = iec104_get_handler(d->state);
        if (!handler) {
            d->state = IEC104_STATE_ERROR;
            return 0;
        }

        bool success = handler(d, d->buffer, d->buffer_size, &offset);
        if (!success) {
            if (d->state == IEC104_STATE_ERROR) return 0;
            break;
        }

        if (d->state == IEC104_STATE_COMPLETE) {
            if (offset >= d->buffer_size) break;
            continue;
        }
    }

    /* 移除已处理的数据 */
    if (offset > 0) {
        size_t remaining = d->buffer_size - offset;
        if (remaining > 0)
            memmove(d->buffer, d->buffer + offset, remaining);
        d->buffer_size = remaining;
    }

    return 0;
}

static const char* iec104_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "iec104";
    return ((Iec104DecoderData*)decoder->private_data)->protocol;
}

static void iec104_destroy(Decoder* decoder) {
    if (!decoder) return;
    if (decoder->private_data) {
        Iec104DecoderData* d = (Iec104DecoderData*)decoder->private_data;
        if (d->buffer) DEC_FREE(decoder, d->buffer);
        DEC_FREE(decoder, d);
    }
    DEC_FREE(decoder, decoder);
}
