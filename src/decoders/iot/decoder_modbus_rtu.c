#include "decoders/iot/decoder_modbus_rtu.h"
#include "memory_stats_helper.h"
#include "language_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* 内部函数声明 */
static bool modbus_rtu_init(Decoder* decoder);
static void modbus_rtu_reset(Decoder* decoder);
static size_t modbus_rtu_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                 bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* modbus_rtu_get_protocol(Decoder* decoder);
static void modbus_rtu_destroy(Decoder* decoder);

/* 状态处理函数声明 */
static bool handle_rtu_addr(ModbusRtuDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_rtu_function_code(ModbusRtuDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_rtu_pdu_data(ModbusRtuDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_rtu_crc(ModbusRtuDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_rtu_complete(ModbusRtuDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_rtu_error(ModbusRtuDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

/* 辅助函数 */
static void rtu_expand_buffer(ModbusRtuDecoderData* data, size_t needed_size, int mem_category);
static ModbusRtuStateHandler rtu_get_state_handler(ModbusRtuState state);
static uint16_t read_be16(const uint8_t* p);
static uint16_t crc16_modbus(const uint8_t* data, size_t len);
static void rtu_parse_pdu_data(ModbusRtuDecoderData* data);
static const char* rtu_fc_name(uint8_t fc);
static const char* rtu_exception_name(uint8_t code);
static size_t rtu_determine_pdu_length(uint8_t fc, bool is_exception, uint16_t mbap_length);

/* 状态机映射表 */
static const ModbusRtuStateMachineEntry g_rtu_state_machine[] = {
    {MODBUS_RTU_STATE_ADDR, handle_rtu_addr},
    {MODBUS_RTU_STATE_FUNCTION_CODE, handle_rtu_function_code},
    {MODBUS_RTU_STATE_PDU_DATA, handle_rtu_pdu_data},
    {MODBUS_RTU_STATE_CRC, handle_rtu_crc},
    {MODBUS_RTU_STATE_COMPLETE, handle_rtu_complete},
    {MODBUS_RTU_STATE_ERROR, handle_rtu_error},
};

/* ============================================================ */
/* 辅助函数实现                                                  */
/* ============================================================ */

static uint16_t read_be16(const uint8_t* p) {
    return ((uint16_t)p[0] << 8) | (uint16_t)p[1];
}

static uint16_t crc16_modbus(const uint8_t* data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int j = 0; j < 8; j++) {
            if (crc & 1) crc = (crc >> 1) ^ 0xA001;
            else crc >>= 1;
        }
    }
    return crc;
}

static const char* rtu_fc_name(uint8_t fc) {
    switch (fc) {
    case MODBUS_RTU_FC_READ_COILS: return "Read Coils";
    case MODBUS_RTU_FC_READ_DISCRETE_INPUTS: return "Read Discrete Inputs";
    case MODBUS_RTU_FC_READ_HOLDING_REGISTERS: return "Read Holding Registers";
    case MODBUS_RTU_FC_READ_INPUT_REGISTERS: return "Read Input Registers";
    case MODBUS_RTU_FC_WRITE_SINGLE_COIL: return "Write Single Coil";
    case MODBUS_RTU_FC_WRITE_SINGLE_REGISTER: return "Write Single Register";
    case MODBUS_RTU_FC_DIAGNOSTICS: return "Diagnostics";
    case MODBUS_RTU_FC_WRITE_MULTIPLE_COILS: return "Write Multiple Coils";
    case MODBUS_RTU_FC_WRITE_MULTIPLE_REGISTERS: return "Write Multiple Registers";
    case MODBUS_RTU_FC_MASK_WRITE_REGISTER: return "Mask Write Register";
    case MODBUS_RTU_FC_READ_WRITE_MULTIPLE_REGISTERS: return "Read/Write Multiple Registers";
    case MODBUS_RTU_FC_READ_FIFO_QUEUE: return "Read FIFO Queue";
    default: return "Unknown";
    }
}

static const char* rtu_exception_name(uint8_t code) {
    switch (code) {
    case MODBUS_RTU_EXC_ILLEGAL_FUNCTION: return "Illegal Function";
    case MODBUS_RTU_EXC_ILLEGAL_DATA_ADDRESS: return "Illegal Data Address";
    case MODBUS_RTU_EXC_ILLEGAL_DATA_VALUE: return "Illegal Data Value";
    case MODBUS_RTU_EXC_SERVER_DEVICE_FAILURE: return "Server Device Failure";
    default: return "Unknown Exception";
    }
}

static void rtu_expand_buffer(ModbusRtuDecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;
    size_t new_cap = data->buffer_capacity * 2;
    if (new_cap < needed_size) new_cap = needed_size + 256;
    uint8_t* nb = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_cap, mem_category);
    if (nb) { data->buffer = nb; data->buffer_capacity = new_cap; }
}

static ModbusRtuStateHandler rtu_get_state_handler(ModbusRtuState state) {
    for (size_t i = 0; i < sizeof(g_rtu_state_machine) / sizeof(g_rtu_state_machine[0]); i++) {
        if (g_rtu_state_machine[i].state == state)
            return g_rtu_state_machine[i].handler;
    }
    return handle_rtu_error;
}

/*
 * Modbus RTU帧结构: [地址(1)] [功能码(1)] [数据(N)] [CRC(2)]
 * 由于RTU没有长度字段，需要根据功能码推断PDU数据长度。
 * 这里我们采用"整帧缓冲"策略：先收集所有数据到buffer，
 * 在is_final时或buffer中有足够数据时进行解析。
 */

/* ============================================================ */
/* 状态处理函数                                                  */
/* ============================================================ */

static bool handle_rtu_addr(ModbusRtuDecoderData* data,
                             const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset >= buffer_size) return false;

    data->slave_address = buffer[*offset];
    data->frame_buffer[0] = buffer[*offset];
    data->frame_buffer_size = 1;
    (*offset)++;

    LANG_PRINT("  [Modbus RTU] Slave Address: 0x%02X (%u)\n",
               "[Modbus RTU] 从站地址: 0x%02X (%u)\n",
               data->slave_address, data->slave_address);

    data->state = MODBUS_RTU_STATE_FUNCTION_CODE;
    return true;
}

static bool handle_rtu_function_code(ModbusRtuDecoderData* data,
                                      const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset >= buffer_size) return false;

    data->function_code = buffer[*offset];
    data->frame_buffer[data->frame_buffer_size++] = buffer[*offset];
    (*offset)++;

    data->is_exception = (data->function_code & 0x80) != 0;
    uint8_t real_fc = data->is_exception ? (data->function_code & 0x7F) : data->function_code;

    LANG_PRINT("  [Modbus RTU] Function Code: 0x%02X (%s)%s\n",
               "[Modbus RTU] 功能码: 0x%02X (%s)%s\n",
               data->function_code, rtu_fc_name(real_fc),
               data->is_exception ? " [EXCEPTION]" : "");

    if (data->is_exception) {
        data->exception_count++;
        data->pdu_data_length = 1; /* 异常码1字节 */
    } else {
        /* 根据功能码确定PDU数据长度 */
        switch (real_fc) {
        case MODBUS_RTU_FC_READ_COILS:
        case MODBUS_RTU_FC_READ_DISCRETE_INPUTS:
        case MODBUS_RTU_FC_READ_HOLDING_REGISTERS:
        case MODBUS_RTU_FC_READ_INPUT_REGISTERS:
        case MODBUS_RTU_FC_WRITE_SINGLE_COIL:
        case MODBUS_RTU_FC_WRITE_SINGLE_REGISTER:
        case MODBUS_RTU_FC_DIAGNOSTICS:
            data->pdu_data_length = 4; /* 2+2 */
            break;
        case MODBUS_RTU_FC_MASK_WRITE_REGISTER:
            data->pdu_data_length = 6; /* addr(2)+and(2)+or(2) */
            break;
        case MODBUS_RTU_FC_READ_FIFO_QUEUE:
            data->pdu_data_length = 2; /* FIFO地址(2) */
            break;
        default:
            /* 对于变长帧(0x0F,0x10等)，先读5字节(addr+qty+byte_count) */
            /* 0x17需要先读9字节 */
            if (real_fc == MODBUS_RTU_FC_READ_WRITE_MULTIPLE_REGISTERS)
                data->pdu_data_length = 9;
            else
                data->pdu_data_length = 5;
            break;
        }
    }

    data->pdu_data_received = 0;
    data->state = MODBUS_RTU_STATE_PDU_DATA;
    return true;
}

static bool handle_rtu_pdu_data(ModbusRtuDecoderData* data,
                                 const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    uint8_t real_fc = data->is_exception ? (data->function_code & 0x7F) : data->function_code;

    while (data->pdu_data_received < data->pdu_data_length && *offset < buffer_size) {
        data->pdu_data_buffer[data->pdu_data_received] = buffer[*offset];
        data->frame_buffer[data->frame_buffer_size++] = buffer[*offset];
        (*offset)++;
        data->pdu_data_received++;

        /* 对于变长帧，在收到byte_count后动态调整长度 */
        if (!data->is_exception && data->pdu_data_received == 5) {
            switch (real_fc) {
            case MODBUS_RTU_FC_WRITE_MULTIPLE_COILS:
            case MODBUS_RTU_FC_WRITE_MULTIPLE_REGISTERS: {
                /* 格式: start_addr(2) + quantity(2) + byte_count(1) + data(N) */
                uint8_t bc = data->pdu_data_buffer[4];
                data->pdu_data_length = 5 + bc;
                break;
            }
            default:
                break;
            }
        }
        if (!data->is_exception && data->pdu_data_received == 9 &&
            real_fc == MODBUS_RTU_FC_READ_WRITE_MULTIPLE_REGISTERS) {
            /* 格式: read_addr(2)+read_qty(2)+write_addr(2)+write_qty(2)+byte_count(1)+data(N) */
            uint8_t bc = data->pdu_data_buffer[8];
            data->pdu_data_length = 9 + bc;
        }
    }

    if (data->pdu_data_received < data->pdu_data_length) {
        return false; /* 需要更多数据 */
    }

    /* PDU数据收集完成，转到CRC状态 */
    data->state = MODBUS_RTU_STATE_CRC;
    data->crc_received_bytes = 0;
    return true;
}

static bool handle_rtu_crc(ModbusRtuDecoderData* data,
                            const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    while (data->crc_received_bytes < 2 && *offset < buffer_size) {
        data->crc_buffer[data->crc_received_bytes] = buffer[*offset];
        (*offset)++;
        data->crc_received_bytes++;
    }

    if (data->crc_received_bytes < 2) return false;

    /* CRC是小端序 */
    data->crc_received = (uint16_t)data->crc_buffer[0] | ((uint16_t)data->crc_buffer[1] << 8);
    data->crc_calculated = crc16_modbus(data->frame_buffer, data->frame_buffer_size);
    data->crc_valid = (data->crc_received == data->crc_calculated);

    if (!data->crc_valid) {
        data->crc_error_count++;
        LANG_PRINT("  [Modbus RTU] CRC mismatch: received=0x%04X, calculated=0x%04X\n",
                   "[Modbus RTU] CRC不匹配: 接收=0x%04X, 计算=0x%04X\n",
                   data->crc_received, data->crc_calculated);
    }

    /* 解析PDU数据 */
    rtu_parse_pdu_data(data);

    data->frame_count++;
    data->state = MODBUS_RTU_STATE_COMPLETE;
    return true;
}

/* 解析PDU数据到结构体字段 */
static void rtu_parse_pdu_data(ModbusRtuDecoderData* data) {
    memset(&data->details, 0, sizeof(ModbusRtuRequestDetails));

    if (data->is_exception) {
        if (data->pdu_data_length >= 1) {
            data->details.exception_code = data->pdu_data_buffer[0];
            LANG_PRINT("  [Modbus RTU] Exception Code: 0x%02X (%s)\n",
                       "[Modbus RTU] 异常码: 0x%02X (%s)\n",
                       data->details.exception_code, rtu_exception_name(data->details.exception_code));
        }
        return;
    }

    uint8_t fc = data->function_code;
    const uint8_t* pdu = data->pdu_data_buffer;
    size_t pdu_len = data->pdu_data_received;

    switch (fc) {
    case MODBUS_RTU_FC_READ_COILS:
    case MODBUS_RTU_FC_READ_DISCRETE_INPUTS:
    case MODBUS_RTU_FC_READ_HOLDING_REGISTERS:
    case MODBUS_RTU_FC_READ_INPUT_REGISTERS:
        if (pdu_len >= 4) {
            data->details.start_address = read_be16(pdu);
            data->details.quantity = read_be16(pdu + 2);
            data->request_count++;
            LANG_PRINT("  [Modbus RTU] Request: Start Address=0x%04X, Quantity=%u\n",
                       "[Modbus RTU] 请求: 起始地址=0x%04X, 数量=%u\n",
                       data->details.start_address, data->details.quantity);
        }
        break;

    case MODBUS_RTU_FC_WRITE_SINGLE_COIL:
    case MODBUS_RTU_FC_WRITE_SINGLE_REGISTER:
        if (pdu_len >= 4) {
            data->details.write_address = read_be16(pdu);
            data->details.write_value = read_be16(pdu + 2);
            data->request_count++;
            LANG_PRINT("  [Modbus RTU] Write: Address=0x%04X, Value=0x%04X\n",
                       "[Modbus RTU] 写入: 地址=0x%04X, 值=0x%04X\n",
                       data->details.write_address, data->details.write_value);
        }
        break;

    case MODBUS_RTU_FC_DIAGNOSTICS:
        if (pdu_len >= 4) {
            data->details.diag_subfunction = read_be16(pdu);
            data->details.diag_data = read_be16(pdu + 2);
            LANG_PRINT("  [Modbus RTU] Diagnostics: Subfunction=0x%04X, Data=0x%04X\n",
                       "[Modbus RTU] 诊断: 子功能=0x%04X, 数据=0x%04X\n",
                       data->details.diag_subfunction, data->details.diag_data);
        }
        break;

    case MODBUS_RTU_FC_WRITE_MULTIPLE_COILS:
    case MODBUS_RTU_FC_WRITE_MULTIPLE_REGISTERS:
        if (pdu_len >= 5) {
            data->details.start_address = read_be16(pdu);
            data->details.quantity = read_be16(pdu + 2);
            data->details.write_byte_count = pdu[4];
            if (pdu_len > 5) {
                size_t copy_len = pdu_len - 5;
                if (copy_len > sizeof(data->details.response_data))
                    copy_len = sizeof(data->details.response_data);
                memcpy(data->details.response_data, pdu + 5, copy_len);
                data->details.response_data_length = copy_len;
            }
            data->request_count++;
            LANG_PRINT("  [Modbus RTU] Write Multiple: Start=0x%04X, Qty=%u, ByteCount=%u\n",
                       "[Modbus RTU] 写入多个: 起始=0x%04X, 数量=%u, 字节数=%u\n",
                       data->details.start_address, data->details.quantity, data->details.write_byte_count);
        }
        break;

    case MODBUS_RTU_FC_MASK_WRITE_REGISTER:
        if (pdu_len >= 6) {
            data->details.write_address = read_be16(pdu);
            data->details.and_mask = read_be16(pdu + 2);
            data->details.or_mask = read_be16(pdu + 4);
            data->request_count++;
            LANG_PRINT("  [Modbus RTU] Mask Write: Addr=0x%04X, AND=0x%04X, OR=0x%04X\n",
                       "[Modbus RTU] 掩码写入: 地址=0x%04X, AND=0x%04X, OR=0x%04X\n",
                       data->details.write_address, data->details.and_mask, data->details.or_mask);
        }
        break;

    case MODBUS_RTU_FC_READ_WRITE_MULTIPLE_REGISTERS:
        if (pdu_len >= 9) {
            data->details.read_start_address = read_be16(pdu);
            data->details.read_quantity = read_be16(pdu + 2);
            data->details.write_start_address = read_be16(pdu + 4);
            data->details.write_quantity = read_be16(pdu + 6);
            data->details.write_byte_count = pdu[8];
            if (pdu_len > 9) {
                size_t copy_len = pdu_len - 9;
                if (copy_len > sizeof(data->details.response_data))
                    copy_len = sizeof(data->details.response_data);
                memcpy(data->details.response_data, pdu + 9, copy_len);
                data->details.response_data_length = copy_len;
            }
            data->request_count++;
        }
        break;

    case MODBUS_RTU_FC_READ_FIFO_QUEUE:
        if (pdu_len >= 2) {
            data->details.start_address = read_be16(pdu);
            data->request_count++;
            LANG_PRINT("  [Modbus RTU] Read FIFO: Address=0x%04X\n",
                       "[Modbus RTU] 读FIFO: 地址=0x%04X\n",
                       data->details.start_address);
        }
        break;

    default:
        if (pdu_len > 0) {
            size_t copy_len = pdu_len;
            if (copy_len > sizeof(data->details.response_data))
                copy_len = sizeof(data->details.response_data);
            memcpy(data->details.response_data, pdu, copy_len);
            data->details.response_data_length = copy_len;
        }
        break;
    }
}

static bool handle_rtu_complete(ModbusRtuDecoderData* data,
                                 const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("  [Modbus RTU] Frame #%u complete - CRC %s\n",
               "[Modbus RTU] 帧 #%u 完成 - CRC %s\n",
               data->frame_count, data->crc_valid ? "OK" : "FAIL");

    /* 如果还有数据，准备解析下一帧 */
    if (*offset < buffer_size) {
        data->state = MODBUS_RTU_STATE_ADDR;
        data->data_received = 0;
        data->pdu_data_received = 0;
        data->frame_buffer_size = 0;
        data->crc_received_bytes = 0;
        return true;
    }
    return true;
}

static bool handle_rtu_error(ModbusRtuDecoderData* data,
                              const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("  [Modbus RTU] Error state\n", "[Modbus RTU] 错误状态\n");
    data->error_count++;
    return false;
}

/* ============================================================ */
/* 解码器接口实现                                                */
/* ============================================================ */

Decoder* modbus_rtu_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_MODBUS_RTU_DECODER);
    if (!decoder) { return NULL; }

    ModbusRtuDecoderData* d = (ModbusRtuDecoderData*)DEC_MALLOC_CAT(sizeof(ModbusRtuDecoderData), MEM_CATEGORY_MODBUS_RTU_DECODER);
    if (!d) { DEC_FREE_CAT(decoder); return NULL; }

    memset(d, 0, sizeof(ModbusRtuDecoderData));
    strncpy(d->protocol, "modbus_rtu", sizeof(d->protocol) - 1);
    d->state = MODBUS_RTU_STATE_ADDR;

    decoder->private_data = d;
    decoder->init = modbus_rtu_init;
    decoder->reset = modbus_rtu_reset;
    decoder->decode = modbus_rtu_decode;
    decoder->get_protocol = modbus_rtu_get_protocol;
    decoder->destroy = modbus_rtu_destroy;
    decoder->get_metadata = NULL;
    decoder->free_metadata = NULL;
    decoder->mem_category = MEM_CATEGORY_MODBUS_RTU_DECODER;
    return decoder;
}

static bool modbus_rtu_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    ModbusRtuDecoderData* d = (ModbusRtuDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = MODBUS_RTU_STATE_ADDR;
    d->data_received = 0;
    d->pdu_data_received = 0;
    d->frame_buffer_size = 0;
    d->crc_received_bytes = 0;
    d->frame_count = 0;
    d->request_count = 0;
    d->response_count = 0;
    d->exception_count = 0;
    d->error_count = 0;
    d->crc_error_count = 0;
    return true;
}

static void modbus_rtu_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    ModbusRtuDecoderData* d = (ModbusRtuDecoderData*)decoder->private_data;
    d->total_bytes = 0;
    d->buffer_size = 0;
    d->state = MODBUS_RTU_STATE_ADDR;
    d->data_received = 0;
    d->pdu_data_received = 0;
    d->frame_buffer_size = 0;
    d->crc_received_bytes = 0;
    d->function_code = 0;
    d->is_exception = false;
    d->slave_address = 0;
    d->frame_count = 0;
    d->request_count = 0;
    d->response_count = 0;
    d->exception_count = 0;
    d->error_count = 0;
    d->crc_error_count = 0;
}

static size_t modbus_rtu_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                 bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;
    ModbusRtuDecoderData* d = (ModbusRtuDecoderData*)decoder->private_data;

    d->total_bytes += length;

    /* 扩展缓冲区并存储数据 */
    rtu_expand_buffer(d, d->buffer_size + length, decoder->mem_category);
    if (d->buffer_capacity < d->buffer_size + length) return 0;

    memcpy(d->buffer + d->buffer_size, data, length);
    d->buffer_size += length;

    /* 状态机解析 */
    size_t offset = 0;

    while (offset < d->buffer_size) {
        ModbusRtuStateHandler handler = rtu_get_state_handler(d->state);
        if (!handler) {
            d->state = MODBUS_RTU_STATE_ERROR;
            return 0;
        }

        bool success = handler(d, d->buffer, d->buffer_size, &offset);
        if (!success) {
            if (d->state == MODBUS_RTU_STATE_ERROR) return 0;
            break;
        }

        if (d->state == MODBUS_RTU_STATE_COMPLETE) {
            if (offset >= d->buffer_size) break;
            /* 还有数据，继续解析下一帧 */
            continue;
        }
    }

    /* 移除已处理的数据 — offset始终反映实际消费的字节数 */
    if (offset > 0) {
        size_t remaining = d->buffer_size - offset;
        if (remaining > 0)
            memmove(d->buffer, d->buffer + offset, remaining);
        d->buffer_size = remaining;
    }

    /* Modbus RTU解码器：解析结果存入结构体，不产生输出数据 */
    return 0;
}

static const char* modbus_rtu_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return "modbus_rtu";
    return ((ModbusRtuDecoderData*)decoder->private_data)->protocol;
}

static void modbus_rtu_destroy(Decoder* decoder) {
    if (!decoder) return;
    if (decoder->private_data) {
        ModbusRtuDecoderData* d = (ModbusRtuDecoderData*)decoder->private_data;
        if (d->buffer) DEC_FREE(decoder, d->buffer);
        DEC_FREE(decoder, d);
    }
    DEC_FREE(decoder, decoder);
}
