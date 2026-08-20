#ifndef DECODE_WMA_H
#define DECODE_WMA_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// WMA解码器创建函数
Decoder* wma_decoder_create(void);

// ASF GUID定义 (16字节)
typedef struct {
    uint8_t data[16];
} AsfGuid;

// ASF对象头 (24字节)
#pragma pack(push, 1)
typedef struct {
    AsfGuid guid;             // 对象GUID
    uint64_t size;            // 对象大小
} AsfObjectHeader;
#pragma pack(pop)

// ASF Header Object GUID: 75B22630-668E-11CF-A6D9-00AA0062CE6C
#define ASF_HEADER_GUID {0x30, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C}

// ASF Data Object GUID: 75B22636-668E-11CF-A6D9-00AA0062CE6C
#define ASF_DATA_GUID {0x36, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C}

// WMA解码器状态定义
typedef enum {
    WMA_STATE_OBJECT_HEADER,  // 等待对象头 (24字节)
    WMA_STATE_OBJECT_DATA,    // 处理对象数据
    WMA_STATE_COMPLETE,       // 解析完成
    WMA_STATE_ERROR           // 错误状态
} WMADecoderState;

// WMA解码器私有数据
typedef struct {
    char protocol[16];        // 协议名称
    size_t total_bytes;       // 已处理总字节数
    uint8_t* buffer;          // 缓冲区
    size_t buffer_size;       // 缓冲区大小
    size_t buffer_capacity;   // 缓冲区容量

    // ASF文件信息
    uint8_t has_header;       // 是否有Header对象
    uint8_t has_data;         // 是否有Data对象
    uint32_t object_count;    // 对象数量
    uint64_t file_size;       // 文件大小

    // 状态机状态
    WMADecoderState state;    // 当前解码状态
    AsfObjectHeader current_object; // 当前对象头
    size_t object_data_received; // 当前对象已接收的数据字节数
} WMADecoderData;

// 状态处理函数类型
typedef bool (*WMAStateHandler)(WMADecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 状态机条目
typedef struct {
    WMADecoderState state;
    WMAStateHandler handler;
} WMAStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif // DECODE_WMA_H
