#ifndef DECODER_MODBUS_RTU_H
#define DECODER_MODBUS_RTU_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

Decoder* modbus_rtu_decoder_create(void);

/* Modbus RTU 常量 */
#define MODBUS_RTU_MIN_FRAME_SIZE  4   /* addr(1) + fc(1) + crc(2) */
#define MODBUS_RTU_MAX_FRAME_SIZE  256 /* Modbus RTU最大ADU */
#define MODBUS_RTU_CRC_SIZE        2

/* 功能码 (与Modbus TCP共用) */
#define MODBUS_RTU_FC_READ_COILS                    0x01
#define MODBUS_RTU_FC_READ_DISCRETE_INPUTS          0x02
#define MODBUS_RTU_FC_READ_HOLDING_REGISTERS        0x03
#define MODBUS_RTU_FC_READ_INPUT_REGISTERS          0x04
#define MODBUS_RTU_FC_WRITE_SINGLE_COIL             0x05
#define MODBUS_RTU_FC_WRITE_SINGLE_REGISTER         0x06
#define MODBUS_RTU_FC_DIAGNOSTICS                   0x08
#define MODBUS_RTU_FC_WRITE_MULTIPLE_COILS          0x0F
#define MODBUS_RTU_FC_WRITE_MULTIPLE_REGISTERS      0x10
#define MODBUS_RTU_FC_MASK_WRITE_REGISTER           0x16
#define MODBUS_RTU_FC_READ_WRITE_MULTIPLE_REGISTERS 0x17
#define MODBUS_RTU_FC_READ_FIFO_QUEUE               0x18

/* 异常码 */
#define MODBUS_RTU_EXC_ILLEGAL_FUNCTION        0x01
#define MODBUS_RTU_EXC_ILLEGAL_DATA_ADDRESS    0x02
#define MODBUS_RTU_EXC_ILLEGAL_DATA_VALUE      0x03
#define MODBUS_RTU_EXC_SERVER_DEVICE_FAILURE    0x04

/* 解码器状态 */
typedef enum {
    MODBUS_RTU_STATE_ADDR,          /* 等待从站地址 */
    MODBUS_RTU_STATE_FUNCTION_CODE, /* 等待功能码 */
    MODBUS_RTU_STATE_PDU_DATA,      /* 等待PDU数据 */
    MODBUS_RTU_STATE_CRC,           /* 等待CRC校验 */
    MODBUS_RTU_STATE_COMPLETE,      /* 帧解析完成 */
    MODBUS_RTU_STATE_ERROR          /* 错误状态 */
} ModbusRtuState;

/* 请求/响应详细信息 */
typedef struct {
    /* 读取操作 */
    uint16_t start_address;
    uint16_t quantity;

    /* 写入操作 */
    uint16_t write_address;
    uint16_t write_value;
    uint8_t  write_byte_count;

    /* 诊断 */
    uint16_t diag_subfunction;
    uint16_t diag_data;

    /* 掩码写入 */
    uint16_t and_mask;
    uint16_t or_mask;

    /* 读写多个寄存器 */
    uint16_t read_start_address;
    uint16_t read_quantity;
    uint16_t write_start_address;
    uint16_t write_quantity;

    /* 异常 */
    uint8_t exception_code;

    /* 响应数据 */
    uint8_t byte_count;
    uint8_t response_data[MODBUS_RTU_MAX_FRAME_SIZE];
    size_t  response_data_length;
} ModbusRtuRequestDetails;

/* 状态处理函数类型 */
typedef struct ModbusRtuDecoderData_ ModbusRtuDecoderData;
typedef bool (*ModbusRtuStateHandler)(ModbusRtuDecoderData* data,
                                       const uint8_t* buffer, size_t buffer_size, size_t* offset);

/* 状态机条目 */
typedef struct {
    ModbusRtuState state;
    ModbusRtuStateHandler handler;
} ModbusRtuStateMachineEntry;

/* Modbus RTU 解码器私有数据 */
struct ModbusRtuDecoderData_ {
    char protocol[24];
    uint8_t* buffer;
    size_t buffer_size;
    size_t buffer_capacity;
    size_t total_bytes;

    /* 状态机 */
    ModbusRtuState state;
    size_t bytes_needed;
    size_t data_received;

    /* 当前帧信息 */
    uint8_t slave_address;
    uint8_t function_code;
    bool is_exception;
    size_t pdu_data_length;
    size_t pdu_data_received;
    uint8_t pdu_data_buffer[MODBUS_RTU_MAX_FRAME_SIZE];

    /* CRC */
    uint16_t crc_received;
    uint16_t crc_calculated;
    bool crc_valid;
    uint8_t crc_buffer[2];
    size_t crc_received_bytes;

    /* 帧原始数据 (用于CRC计算) */
    uint8_t frame_buffer[MODBUS_RTU_MAX_FRAME_SIZE];
    size_t frame_buffer_size;

    /* 解析详情 */
    ModbusRtuRequestDetails details;

    /* 统计 */
    uint32_t frame_count;
    uint32_t request_count;
    uint32_t response_count;
    uint32_t exception_count;
    uint32_t error_count;
    uint32_t crc_error_count;
};

#ifdef __cplusplus
}
#endif

#endif /* DECODER_MODBUS_RTU_H */
