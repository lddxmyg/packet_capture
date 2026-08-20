#include "decoders/iot/decoder_modbus_tcp.h"
#include "memory_stats_helper.h"
#include "language_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool modbus_tcp_decoder_init(Decoder* decoder);
static void modbus_tcp_decoder_reset(Decoder* decoder);
static size_t modbus_tcp_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                         bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* modbus_tcp_decoder_get_protocol(Decoder* decoder);
static void modbus_tcp_decoder_destroy(Decoder* decoder);

// 状态处理函数声明
static bool handle_mbap_header(ModbusTcpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_function_code(ModbusTcpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_pdu_data(ModbusTcpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_complete(ModbusTcpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_error(ModbusTcpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 辅助函数
static void expand_buffer(ModbusTcpDecoderData* data, size_t needed_size, int mem_category);
static ModbusTcpStateHandler get_state_handler(ModbusTcpState state);
static uint16_t read_be16(const uint8_t* data);
static void parse_pdu_data(ModbusTcpDecoderData* data);
static const char* get_function_name(uint8_t fc);
static const char* get_exception_name(uint8_t code);
static const char* get_diag_subfunction_name(uint16_t subfunction);

// 状态机映射表
static const ModbusTcpStateMachineEntry g_state_machine[] = {
    {MODBUS_TCP_STATE_MBAP_HEADER, handle_mbap_header},
    {MODBUS_TCP_STATE_FUNCTION_CODE, handle_function_code},
    {MODBUS_TCP_STATE_PDU_DATA, handle_pdu_data},
    {MODBUS_TCP_STATE_COMPLETE, handle_complete},
    {MODBUS_TCP_STATE_ERROR, handle_error},
};

// 读取大端16位整数
static uint16_t read_be16(const uint8_t* data) {
    return ((uint16_t)data[0] << 8) | (uint16_t)data[1];
}

// 获取功能码名称
static const char* get_function_name(uint8_t fc) {
    switch (fc) {
    case MODBUS_FC_READ_COILS: return "Read Coils";
    case MODBUS_FC_READ_DISCRETE_INPUTS: return "Read Discrete Inputs";
    case MODBUS_FC_READ_HOLDING_REGISTERS: return "Read Holding Registers";
    case MODBUS_FC_READ_INPUT_REGISTERS: return "Read Input Registers";
    case MODBUS_FC_WRITE_SINGLE_COIL: return "Write Single Coil";
    case MODBUS_FC_WRITE_SINGLE_REGISTER: return "Write Single Register";
    case MODBUS_FC_READ_EXCEPTION_STATUS: return "Read Exception Status";
    case MODBUS_FC_DIAGNOSTICS: return "Diagnostics";
    case MODBUS_FC_GET_COMM_EVENT_COUNTER: return "Get Comm Event Counter";
    case MODBUS_FC_GET_COMM_EVENT_LOG: return "Get Comm Event Log";
    case MODBUS_FC_WRITE_MULTIPLE_COILS: return "Write Multiple Coils";
    case MODBUS_FC_WRITE_MULTIPLE_REGISTERS: return "Write Multiple Registers";
    case MODBUS_FC_REPORT_SERVER_ID: return "Report Server ID";
    case MODBUS_FC_READ_FILE_RECORD: return "Read File Record";
    case MODBUS_FC_WRITE_FILE_RECORD: return "Write File Record";
    case MODBUS_FC_MASK_WRITE_REGISTER: return "Mask Write Register";
    case MODBUS_FC_READ_WRITE_MULTIPLE_REGISTERS: return "Read/Write Multiple Registers";
    case MODBUS_FC_READ_FIFO_QUEUE: return "Read FIFO Queue";
    case MODBUS_FC_ENCAPSULATED_INTERFACE_TRANSPORT: return "Encapsulated Interface Transport";
    default: return "Unknown";
    }
}

// 获取异常码名称
static const char* get_exception_name(uint8_t code) {
    switch (code) {
    case MODBUS_EXC_ILLEGAL_FUNCTION: return "Illegal Function";
    case MODBUS_EXC_ILLEGAL_DATA_ADDRESS: return "Illegal Data Address";
    case MODBUS_EXC_ILLEGAL_DATA_VALUE: return "Illegal Data Value";
    case MODBUS_EXC_SERVER_DEVICE_FAILURE: return "Server Device Failure";
    case MODBUS_EXC_ACKNOWLEDGE: return "Acknowledge";
    case MODBUS_EXC_SERVER_DEVICE_BUSY: return "Server Device Busy";
    case MODBUS_EXC_MEMORY_PARITY_ERROR: return "Memory Parity Error";
    case MODBUS_EXC_GATEWAY_PATH_UNAVAILABLE: return "Gateway Path Unavailable";
    case MODBUS_EXC_GATEWAY_TARGET_FAILED: return "Gateway Target Failed";
    default: return "Unknown Exception";
    }
}

// 获取诊断子功能名称
static const char* get_diag_subfunction_name(uint16_t subfunction) {
    switch (subfunction) {
    case MODBUS_DIAG_RETURN_QUERY_DATA: return "Return Query Data";
    case MODBUS_DIAG_RESTART_COMM: return "Restart Communications";
    case MODBUS_DIAG_RETURN_DIAG_REGISTER: return "Return Diagnostic Register";
    case MODBUS_DIAG_CHANGE_ASCII_DELIMITER: return "Change ASCII Input Delimiter";
    case MODBUS_DIAG_FORCE_LISTEN_ONLY: return "Force Listen Only Mode";
    case MODBUS_DIAG_CLEAR_COUNTERS: return "Clear Counters and Diagnostic Register";
    case MODBUS_DIAG_RETURN_BUS_MESSAGE_COUNT: return "Return Bus Message Count";
    case MODBUS_DIAG_RETURN_BUS_COMM_ERROR_COUNT: return "Return Bus Communication Error Count";
    case MODBUS_DIAG_RETURN_BUS_EXCEPTION_ERROR_COUNT: return "Return Bus Exception Error Count";
    case MODBUS_DIAG_RETURN_SERVER_MESSAGE_COUNT: return "Return Server Message Count";
    case MODBUS_DIAG_RETURN_SERVER_NO_RESPONSE_COUNT: return "Return Server No Response Count";
    default: return "Unknown Diagnostic";
    }
}

// 创建Modbus TCP解码器
Decoder* modbus_tcp_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_MODBUS_TCP_DECODER);
    if (!decoder) {
        return NULL;
    }

    ModbusTcpDecoderData* data = (ModbusTcpDecoderData*)DEC_MALLOC_CAT(sizeof(ModbusTcpDecoderData), MEM_CATEGORY_MODBUS_TCP_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(ModbusTcpDecoderData));
    strncpy(data->protocol, "modbus_tcp", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;
    data->mem_category = MEM_CATEGORY_MODBUS_TCP_DECODER;

    // 初始状态为等待MBAP头
    data->state = MODBUS_TCP_STATE_MBAP_HEADER;
    data->bytes_needed = MODBUS_TCP_MBAP_SIZE;
    data->data_received = 0;

    decoder->private_data = data;
    decoder->init = modbus_tcp_decoder_init;
    decoder->reset = modbus_tcp_decoder_reset;
    decoder->decode = modbus_tcp_decoder_decode;
    decoder->get_protocol = modbus_tcp_decoder_get_protocol;
    decoder->destroy = modbus_tcp_decoder_destroy;
    decoder->get_metadata = NULL;
    decoder->free_metadata = NULL;

    decoder->mem_category = MEM_CATEGORY_MODBUS_TCP_DECODER;
    return decoder;
}

// 初始化解码器
static bool modbus_tcp_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    ModbusTcpDecoderData* data = (ModbusTcpDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;

    // 重置状态机
    data->state = MODBUS_TCP_STATE_MBAP_HEADER;
    data->bytes_needed = MODBUS_TCP_MBAP_SIZE;
    data->data_received = 0;
    data->pdu_data_received = 0;

    // 重置统计
    data->frame_count = 0;
    data->request_count = 0;
    data->response_count = 0;
    data->exception_count = 0;
    data->error_count = 0;

    return true;
}

// 重置解码器
static void modbus_tcp_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    ModbusTcpDecoderData* data = (ModbusTcpDecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;

    // 重置状态机
    data->state = MODBUS_TCP_STATE_MBAP_HEADER;
    data->bytes_needed = MODBUS_TCP_MBAP_SIZE;
    data->data_received = 0;
    data->pdu_data_received = 0;
    data->current_function_code = 0;
    data->is_exception = false;
    data->pdu_data_length = 0;

    // 重置统计
    data->frame_count = 0;
    data->request_count = 0;
    data->response_count = 0;
    data->exception_count = 0;
    data->error_count = 0;
}

// 扩展缓冲区
static void expand_buffer(ModbusTcpDecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;

    size_t new_capacity = data->buffer_capacity * 2;
    if (new_capacity < needed_size) {
        new_capacity = needed_size + 1024;
    }

    uint8_t* new_buffer = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_capacity, mem_category);
    if (new_buffer) {
        data->buffer = new_buffer;
        data->buffer_capacity = new_capacity;
    }
}

// 获取状态处理函数
static ModbusTcpStateHandler get_state_handler(ModbusTcpState state) {
    for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
        if (g_state_machine[i].state == state) {
            return g_state_machine[i].handler;
        }
    }
    return handle_error;
}

// 处理MBAP头状态
static bool handle_mbap_header(ModbusTcpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    // 收集7字节MBAP头
    while (data->data_received < MODBUS_TCP_MBAP_SIZE && *offset < buffer_size) {
        data->mbap_buffer[data->data_received] = buffer[*offset];
        (*offset)++;
        data->data_received++;
    }

    if (data->data_received < MODBUS_TCP_MBAP_SIZE) {
        data->bytes_needed = MODBUS_TCP_MBAP_SIZE - data->data_received;
        return false; // 需要更多数据
    }

    // 解析MBAP头
    data->current_mbap.transaction_id = read_be16(data->mbap_buffer);
    data->current_mbap.protocol_id = read_be16(data->mbap_buffer + 2);
    data->current_mbap.length = read_be16(data->mbap_buffer + 4);
    data->current_mbap.unit_id = data->mbap_buffer[6];

    data->frame_count++;

    LANG_PRINT("  [Modbus TCP] Frame #%u: Transaction ID=0x%04X, Protocol ID=0x%04X, Length=%u, Unit ID=0x%02X\n",
               "[Modbus TCP] 帧 #%u: 事务ID=0x%04X, 协议ID=0x%04X, 长度=%u, 单元ID=0x%02X\n",
               data->frame_count, data->current_mbap.transaction_id, data->current_mbap.protocol_id,
               data->current_mbap.length, data->current_mbap.unit_id);

    // 验证协议ID
    if (data->current_mbap.protocol_id != MODBUS_TCP_PROTOCOL_ID) {
        LANG_PRINT("  [Modbus TCP] Warning: Invalid protocol ID (expected 0x0000, got 0x%04X)\n",
                   "[Modbus TCP] 警告：无效的协议ID（期望0x0000，得到0x%04X）\n",
                   data->current_mbap.protocol_id);
        data->error_count++;
    }

    // 验证长度字段
    if (data->current_mbap.length < 2 || data->current_mbap.length > MODBUS_MAX_PDU_SIZE + 1) {
        LANG_PRINT("  [Modbus TCP] Error: Invalid length field (%u)\n",
                   "[Modbus TCP] 错误：无效的长度字段（%u）\n",
                   data->current_mbap.length);
        data->state = MODBUS_TCP_STATE_ERROR;
        data->error_count++;
        return false;
    }

    // 转到功能码状态
    data->state = MODBUS_TCP_STATE_FUNCTION_CODE;
    data->bytes_needed = 1;
    data->data_received = 0;
    return true;
}

// 处理功能码状态
static bool handle_function_code(ModbusTcpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset >= buffer_size) {
        return false; // 需要更多数据
    }

    data->current_function_code = buffer[*offset];
    (*offset)++;

    // 检查是否为异常响应
    data->is_exception = (data->current_function_code & 0x80) != 0;
    uint8_t real_fc = data->is_exception ? (data->current_function_code & 0x7F) : data->current_function_code;

    LANG_PRINT("  [Modbus TCP] Function Code: 0x%02X (%s)%s\n",
               "[Modbus TCP] 功能码：0x%02X（%s）%s\n",
               data->current_function_code, get_function_name(real_fc),
               data->is_exception ? " [EXCEPTION]" : "");

    if (data->is_exception) {
        data->exception_count++;
        // 异常响应只有1字节异常码
        data->pdu_data_length = 1;
    } else {
        // 根据功能码确定PDU数据长度
        // length字段包含unit_id(1字节) + function_code(1字节) + PDU数据
        data->pdu_data_length = data->current_mbap.length - 2;
    }

    // 分配PDU数据缓冲区
    if (data->pdu_data_length > 0) {
        if (data->pdu_data_buffer_capacity < data->pdu_data_length) {
            uint8_t* new_buffer = (uint8_t*)DEC_REALLOC_CAT(data->pdu_data_buffer, data->pdu_data_length, data->mem_category);
            if (new_buffer) {
                data->pdu_data_buffer = new_buffer;
                data->pdu_data_buffer_capacity = data->pdu_data_length;
            } else {
                data->state = MODBUS_TCP_STATE_ERROR;
                data->error_count++;
                return false;
            }
        }

        data->state = MODBUS_TCP_STATE_PDU_DATA;
        data->bytes_needed = data->pdu_data_length;
        data->pdu_data_received = 0;
    } else {
        // 没有PDU数据，直接完成
        data->state = MODBUS_TCP_STATE_COMPLETE;
    }

    return true;
}

// 解析PDU数据
static void parse_pdu_data(ModbusTcpDecoderData* data) {
    memset(&data->details, 0, sizeof(ModbusRequestDetails));

    if (data->is_exception) {
        // 解析异常响应
        if (data->pdu_data_length >= 1) {
            data->details.exception_code = data->pdu_data_buffer[0];
            LANG_PRINT("  [Modbus TCP] Exception Code: 0x%02X (%s)\n",
                       "[Modbus TCP] 异常码：0x%02X（%s）\n",
                       data->details.exception_code, get_exception_name(data->details.exception_code));
        }
        return;
    }

    uint8_t real_fc = data->current_function_code;
    const uint8_t* pdu = data->pdu_data_buffer;
    size_t pdu_len = data->pdu_data_length;

    switch (real_fc) {
    case MODBUS_FC_READ_COILS:
    case MODBUS_FC_READ_DISCRETE_INPUTS:
    case MODBUS_FC_READ_HOLDING_REGISTERS:
    case MODBUS_FC_READ_INPUT_REGISTERS:
        if (pdu_len >= 4) {
            // 请求：起始地址(2) + 数量(2)
            data->details.start_address = read_be16(pdu);
            data->details.quantity = read_be16(pdu + 2);
            data->request_count++;
            LANG_PRINT("  [Modbus TCP] Request: Start Address=0x%04X, Quantity=%u\n",
                       "[Modbus TCP] 请求：起始地址=0x%04X，数量=%u\n",
                       data->details.start_address, data->details.quantity);
        } else if (pdu_len >= 1) {
            // 响应：字节数(1) + 数据(N)
            data->details.byte_count = pdu[0];
            data->details.response_data = (uint8_t*)(pdu + 1);
            data->details.response_data_length = pdu_len - 1;
            data->response_count++;
            LANG_PRINT("  [Modbus TCP] Response: Byte Count=%u, Data Length=%zu\n",
                       "[Modbus TCP] 响应：字节数=%u，数据长度=%zu\n",
                       data->details.byte_count, data->details.response_data_length);
        }
        break;

    case MODBUS_FC_WRITE_SINGLE_COIL:
    case MODBUS_FC_WRITE_SINGLE_REGISTER:
        if (pdu_len >= 4) {
            data->details.write_address = read_be16(pdu);
            data->details.write_value = read_be16(pdu + 2);
            data->request_count++;
            LANG_PRINT("  [Modbus TCP] Write: Address=0x%04X, Value=0x%04X\n",
                       "[Modbus TCP] 写入：地址=0x%04X，值=0x%04X\n",
                       data->details.write_address, data->details.write_value);
        }
        break;

    case MODBUS_FC_WRITE_MULTIPLE_COILS:
    case MODBUS_FC_WRITE_MULTIPLE_REGISTERS:
        if (pdu_len >= 5) {
            // 请求：起始地址(2) + 数量(2) + 字节数(1) + 数据(N)
            data->details.start_address = read_be16(pdu);
            data->details.quantity = read_be16(pdu + 2);
            data->details.write_byte_count = pdu[4];
            data->details.response_data = (uint8_t*)(pdu + 5);
            data->details.response_data_length = pdu_len - 5;
            data->request_count++;
            LANG_PRINT("  [Modbus TCP] Write Multiple: Start Address=0x%04X, Quantity=%u, Byte Count=%u\n",
                       "[Modbus TCP] 写入多个：起始地址=0x%04X，数量=%u，字节数=%u\n",
                       data->details.start_address, data->details.quantity, data->details.write_byte_count);
        } else if (pdu_len >= 4) {
            // 响应：起始地址(2) + 数量(2)
            data->details.start_address = read_be16(pdu);
            data->details.quantity = read_be16(pdu + 2);
            data->response_count++;
            LANG_PRINT("  [Modbus TCP] Write Multiple Response: Start Address=0x%04X, Quantity=%u\n",
                       "[Modbus TCP] 写入多个响应：起始地址=0x%04X，数量=%u\n",
                       data->details.start_address, data->details.quantity);
        }
        break;

    case MODBUS_FC_DIAGNOSTICS:
        if (pdu_len >= 4) {
            data->details.diag_subfunction = read_be16(pdu);
            data->details.diag_data = read_be16(pdu + 2);
            LANG_PRINT("  [Modbus TCP] Diagnostics: Subfunction=0x%04X (%s), Data=0x%04X\n",
                       "[Modbus TCP] 诊断：子功能=0x%04X（%s），数据=0x%04X\n",
                       data->details.diag_subfunction, get_diag_subfunction_name(data->details.diag_subfunction),
                       data->details.diag_data);
        }
        break;

    case MODBUS_FC_READ_WRITE_MULTIPLE_REGISTERS:
        if (pdu_len >= 9) {
            // 请求：读起始地址(2) + 读数量(2) + 写起始地址(2) + 写数量(2) + 写字节数(1) + 写数据(N)
            data->details.start_address = read_be16(pdu);
            data->details.quantity = read_be16(pdu + 2);
            data->details.write_address = read_be16(pdu + 4);
            uint16_t write_qty = read_be16(pdu + 6);
            data->details.write_byte_count = pdu[8];
            data->details.response_data = (uint8_t*)(pdu + 9);
            data->details.response_data_length = pdu_len - 9;
            data->request_count++;
            LANG_PRINT("  [Modbus TCP] Read/Write Multiple: Read Addr=0x%04X, Read Qty=%u, Write Addr=0x%04X, Write Qty=%u\n",
                       "[Modbus TCP] 读写多个：读地址=0x%04X，读数量=%u，写地址=0x%04X，写数量=%u\n",
                       data->details.start_address, data->details.quantity, data->details.write_address, write_qty);
        } else if (pdu_len >= 1) {
            // 响应：字节数(1) + 数据(N)
            data->details.byte_count = pdu[0];
            data->details.response_data = (uint8_t*)(pdu + 1);
            data->details.response_data_length = pdu_len - 1;
            data->response_count++;
            LANG_PRINT("  [Modbus TCP] Read/Write Multiple Response: Byte Count=%u\n",
                       "[Modbus TCP] 读写多个响应：字节数=%u\n",
                       data->details.byte_count);
        }
        break;

    case MODBUS_FC_MASK_WRITE_REGISTER:
        if (pdu_len >= 6) {
            data->details.write_address = read_be16(pdu);
            uint16_t and_mask = read_be16(pdu + 2);
            uint16_t or_mask = read_be16(pdu + 4);
            LANG_PRINT("  [Modbus TCP] Mask Write: Address=0x%04X, AND Mask=0x%04X, OR Mask=0x%04X\n",
                       "[Modbus TCP] 掩码写入：地址=0x%04X，AND掩码=0x%04X，OR掩码=0x%04X\n",
                       data->details.write_address, and_mask, or_mask);
        }
        break;

    case MODBUS_FC_READ_FIFO_QUEUE:
        if (pdu_len >= 2) {
            // 请求：FIFO地址(2)
            data->details.start_address = read_be16(pdu);
            data->request_count++;
            LANG_PRINT("  [Modbus TCP] Read FIFO Queue: Address=0x%04X\n",
                       "[Modbus TCP] 读取FIFO队列：地址=0x%04X\n",
                       data->details.start_address);
        } else if (pdu_len >= 4) {
            // 响应：字节数(2) + FIFO数量(2) + FIFO数据(N)
            uint16_t byte_count = read_be16(pdu);
            uint16_t fifo_count = read_be16(pdu + 2);
            data->details.response_data = (uint8_t*)(pdu + 4);
            data->details.response_data_length = pdu_len - 4;
            data->response_count++;
            LANG_PRINT("  [Modbus TCP] Read FIFO Queue Response: Byte Count=%u, FIFO Count=%u\n",
                       "[Modbus TCP] 读取FIFO队列响应：字节数=%u，FIFO数量=%u\n",
                       byte_count, fifo_count);
        }
        break;

    default:
        // 未知功能码，记录原始数据
        if (pdu_len > 0) {
            data->details.response_data = (uint8_t*)pdu;
            data->details.response_data_length = pdu_len;
            LANG_PRINT("  [Modbus TCP] Unknown function code, PDU data length: %zu\n",
                       "[Modbus TCP] 未知功能码，PDU数据长度：%zu\n",
                       pdu_len);
        }
        break;
    }
}

// 处理PDU数据状态
static bool handle_pdu_data(ModbusTcpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    // 收集PDU数据
    while (data->pdu_data_received < data->pdu_data_length && *offset < buffer_size) {
        data->pdu_data_buffer[data->pdu_data_received] = buffer[*offset];
        (*offset)++;
        data->pdu_data_received++;
    }

    if (data->pdu_data_received < data->pdu_data_length) {
        data->bytes_needed = data->pdu_data_length - data->pdu_data_received;
        return false; // 需要更多数据
    }

    // PDU数据收集完成，解析
    parse_pdu_data(data);

    // 转到完成状态
    data->state = MODBUS_TCP_STATE_COMPLETE;
    return true;
}

// 处理完成状态
static bool handle_complete(ModbusTcpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("  [Modbus TCP] Frame parsing complete - Total frames: %u, Requests: %u, Responses: %u, Exceptions: %u, Errors: %u\n",
               "[Modbus TCP] 帧解析完成 - 总帧数：%u，请求：%u，响应：%u，异常：%u，错误：%u\n",
               data->frame_count, data->request_count, data->response_count, data->exception_count, data->error_count);

    // 检查是否还有更多数据
    if (*offset < buffer_size) {
        // 重置状态机，准备解析下一帧
        data->state = MODBUS_TCP_STATE_MBAP_HEADER;
        data->bytes_needed = MODBUS_TCP_MBAP_SIZE;
        data->data_received = 0;
        data->pdu_data_received = 0;
        return true;
    }

    return true;
}

// 处理错误状态
static bool handle_error(ModbusTcpDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("  [Modbus TCP] Error state encountered\n", "[Modbus TCP] 遇到错误状态\n");
    data->error_count++;
    return false;
}

// Modbus TCP解码函数
static size_t modbus_tcp_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                         bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    ModbusTcpDecoderData* modbus_data = (ModbusTcpDecoderData*)decoder->private_data;

    // 更新统计
    modbus_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(modbus_data, modbus_data->buffer_size + length, decoder->mem_category);
    if (modbus_data->buffer_capacity < modbus_data->buffer_size + length) {
        return 0;
    }

    memcpy(modbus_data->buffer + modbus_data->buffer_size, data, length);
    modbus_data->buffer_size += length;

    // 解析Modbus TCP数据
    size_t offset = 0;
    size_t processed = 0;

    // 状态机解析
    while (offset < modbus_data->buffer_size) {
        ModbusTcpStateHandler handler = get_state_handler(modbus_data->state);
        if (!handler) {
            LANG_PRINT("  [Modbus TCP] Error: No handler for state %d\n",
                      "[Modbus TCP] 错误：状态 %d 没有处理函数\n",
                      modbus_data->state);
            modbus_data->state = MODBUS_TCP_STATE_ERROR;
            return 0;
        }

        bool success = handler(modbus_data, modbus_data->buffer, modbus_data->buffer_size, &offset);

        if (!success) {
            if (modbus_data->state == MODBUS_TCP_STATE_ERROR) {
                return 0;
            }
            break;
        }

        if (modbus_data->state == MODBUS_TCP_STATE_COMPLETE) {
            processed = offset;
            // 继续处理可能的下一帧
            if (offset < modbus_data->buffer_size) {
                continue;
            }
            break;
        }

        processed = offset;
    }

    // 移除已处理的数据
    if (processed > 0) {
        size_t remaining = modbus_data->buffer_size - processed;
        if (remaining > 0) {
            memmove(modbus_data->buffer, modbus_data->buffer + processed, remaining);
        }
        modbus_data->buffer_size = remaining;
    }

    LANG_PRINT("  [Modbus TCP] Processed %zu bytes, total %zu bytes, is_final: %d\n",
               "[Modbus TCP] 处理 %zu 字节，累计 %zu 字节，是否结束: %d\n",
               length, modbus_data->total_bytes, is_final);

    // Modbus TCP解码器主要用于协议分析，不产生输出数据
    return 0;
}

// 获取协议名称
static const char* modbus_tcp_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    ModbusTcpDecoderData* data = (ModbusTcpDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void modbus_tcp_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        ModbusTcpDecoderData* data = (ModbusTcpDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data->pdu_data_buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}

