#ifndef DECODER_MODBUS_TCP_H
#define DECODER_MODBUS_TCP_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Modbus TCP解码器创建函数
Decoder* modbus_tcp_decoder_create(void);

// Modbus TCP常量定义
#define MODBUS_TCP_MBAP_SIZE 7
#define MODBUS_TCP_DEFAULT_PORT 502
#define MODBUS_TCP_PROTOCOL_ID 0x0000
#define MODBUS_MAX_PDU_SIZE 253

// Modbus功能码定义
#define MODBUS_FC_READ_COILS                    0x01
#define MODBUS_FC_READ_DISCRETE_INPUTS          0x02
#define MODBUS_FC_READ_HOLDING_REGISTERS        0x03
#define MODBUS_FC_READ_INPUT_REGISTERS          0x04
#define MODBUS_FC_WRITE_SINGLE_COIL             0x05
#define MODBUS_FC_WRITE_SINGLE_REGISTER         0x06
#define MODBUS_FC_READ_EXCEPTION_STATUS         0x07
#define MODBUS_FC_DIAGNOSTICS                   0x08
#define MODBUS_FC_GET_COMM_EVENT_COUNTER        0x0B
#define MODBUS_FC_GET_COMM_EVENT_LOG            0x0C
#define MODBUS_FC_WRITE_MULTIPLE_COILS          0x0F
#define MODBUS_FC_WRITE_MULTIPLE_REGISTERS      0x10
#define MODBUS_FC_REPORT_SERVER_ID              0x11
#define MODBUS_FC_READ_FILE_RECORD              0x14
#define MODBUS_FC_WRITE_FILE_RECORD             0x15
#define MODBUS_FC_MASK_WRITE_REGISTER           0x16
#define MODBUS_FC_READ_WRITE_MULTIPLE_REGISTERS 0x17
#define MODBUS_FC_READ_FIFO_QUEUE               0x18
#define MODBUS_FC_ENCAPSULATED_INTERFACE_TRANSPORT 0x2B

// Modbus异常码定义
#define MODBUS_EXC_ILLEGAL_FUNCTION             0x01
#define MODBUS_EXC_ILLEGAL_DATA_ADDRESS         0x02
#define MODBUS_EXC_ILLEGAL_DATA_VALUE           0x03
#define MODBUS_EXC_SERVER_DEVICE_FAILURE        0x04
#define MODBUS_EXC_ACKNOWLEDGE                  0x05
#define MODBUS_EXC_SERVER_DEVICE_BUSY           0x06
#define MODBUS_EXC_MEMORY_PARITY_ERROR          0x08
#define MODBUS_EXC_GATEWAY_PATH_UNAVAILABLE     0x0A
#define MODBUS_EXC_GATEWAY_TARGET_FAILED        0x0B

// Modbus诊断子功能码
#define MODBUS_DIAG_RETURN_QUERY_DATA           0x0000
#define MODBUS_DIAG_RESTART_COMM                0x0001
#define MODBUS_DIAG_RETURN_DIAG_REGISTER        0x0002
#define MODBUS_DIAG_CHANGE_ASCII_DELIMITER      0x0003
#define MODBUS_DIAG_FORCE_LISTEN_ONLY           0x0004
#define MODBUS_DIAG_CLEAR_COUNTERS              0x000A
#define MODBUS_DIAG_RETURN_BUS_MESSAGE_COUNT    0x000B
#define MODBUS_DIAG_RETURN_BUS_COMM_ERROR_COUNT 0x000C
#define MODBUS_DIAG_RETURN_BUS_EXCEPTION_ERROR_COUNT 0x000D
#define MODBUS_DIAG_RETURN_SERVER_MESSAGE_COUNT 0x000E
#define MODBUS_DIAG_RETURN_SERVER_NO_RESPONSE_COUNT 0x000F

// MBAP头结构 (7字节)
#pragma pack(push, 1)
typedef struct {
    uint16_t transaction_id;  // 事务标识符 (大端)
    uint16_t protocol_id;     // 协议标识符 (大端，Modbus TCP固定为0)
    uint16_t length;          // 长度字段 (大端，后续字节数)
    uint8_t unit_id;          // 单元标识符
} ModbusMBAPHeader;
#pragma pack(pop)

// Modbus PDU结构
typedef struct {
    uint8_t function_code;    // 功能码
    uint8_t* data;            // PDU数据
    size_t data_length;       // PDU数据长度
} ModbusPDU;

// 解码器状态定义
typedef enum {
    MODBUS_TCP_STATE_MBAP_HEADER,    // 等待MBAP头 (7字节)
    MODBUS_TCP_STATE_FUNCTION_CODE,  // 等待功能码 (1字节)
    MODBUS_TCP_STATE_PDU_DATA,       // 等待PDU数据
    MODBUS_TCP_STATE_COMPLETE,       // 解析完成
    MODBUS_TCP_STATE_ERROR           // 错误状态
} ModbusTcpState;

// Modbus请求/响应详细信息
typedef struct {
    // 读取操作
    uint16_t start_address;
    uint16_t quantity;

    // 写入操作
    uint16_t write_address;
    uint16_t write_value;
    uint8_t write_byte_count;

    // 诊断
    uint16_t diag_subfunction;
    uint16_t diag_data;

    // 异常
    uint8_t exception_code;

    // 响应数据
    uint8_t byte_count;
    uint8_t* response_data;
    size_t response_data_length;
} ModbusRequestDetails;

// Modbus TCP解码器私有数据
typedef struct {
    char protocol[24];              // 协议名称
    uint8_t* buffer;                // 缓冲区
    size_t buffer_size;             // 缓冲区大小
    size_t buffer_capacity;         // 缓冲区容量
    size_t total_bytes;             // 已处理总字节数

    // 状态机状态
    ModbusTcpState state;           // 当前解码状态
    size_t bytes_needed;            // 当前状态需要的字节数
    size_t data_received;           // 当前状态已接收的字节数

    // 当前帧信息
    ModbusMBAPHeader current_mbap;  // 当前MBAP头
    uint8_t current_function_code;  // 当前功能码
    bool is_exception;              // 是否为异常响应
    size_t pdu_data_length;         // PDU数据长度
    size_t pdu_data_received;       // PDU数据已接收字节数
    uint8_t mbap_buffer[7];         // MBAP头缓冲区
    uint8_t* pdu_data_buffer;       // PDU数据缓冲区
    size_t pdu_data_buffer_capacity;// PDU数据缓冲区容量

    // 解析详情
    ModbusRequestDetails details;   // 请求/响应详情

    // 统计信息
    uint32_t frame_count;           // 帧计数
    uint32_t request_count;         // 请求计数
    uint32_t response_count;        // 响应计数
    uint32_t exception_count;       // 异常计数
    uint32_t error_count;           // 错误计数

    // 内存分配类别
    int mem_category;
} ModbusTcpDecoderData;

// 状态处理函数类型
typedef bool (*ModbusTcpStateHandler)(ModbusTcpDecoderData* data, const uint8_t* buffer,
                                       size_t buffer_size, size_t* offset);

// 状态机条目
typedef struct {
    ModbusTcpState state;
    ModbusTcpStateHandler handler;
} ModbusTcpStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif /* DECODER_MODBUS_TCP_H */
