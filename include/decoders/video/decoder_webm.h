#ifndef DECODE_WEBM_H
#define DECODE_WEBM_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// WEBM解码器创建函数
Decoder* webm_decoder_create(void);

// EBML元素ID定义
#define EBML_ID_HEADER      0x1A45DFA3
#define EBML_ID_SEGMENT     0x18538067
#define EBML_ID_TRACKS      0x1654AE6B
#define EBML_ID_CLUSTER     0x1F43B675
#define EBML_ID_CUES        0x1C53BB6B

// WEBM解码器状态定义
typedef enum {
    WEBM_STATE_ELEMENT_ID,    // 等待元素ID
    WEBM_STATE_ELEMENT_SIZE,  // 等待元素大小
    WEBM_STATE_ELEMENT_DATA,  // 处理元素数据
    WEBM_STATE_COMPLETE,      // 解析完成
    WEBM_STATE_ERROR          // 错误状态
} WEBMDecoderState;

// WEBM解码器私有数据
typedef struct {
    char protocol[16];        // 协议名称
    size_t total_bytes;       // 已处理总字节数
    uint8_t* buffer;          // 缓冲区
    size_t buffer_size;       // 缓冲区大小
    size_t buffer_capacity;   // 缓冲区容量

    // EBML文件信息
    uint8_t has_header;       // 是否有EBML Header
    uint8_t has_segment;      // 是否有Segment
    uint8_t has_tracks;       // 是否有Tracks
    uint32_t element_count;   // 元素数量

    // 状态机状态
    WEBMDecoderState state;   // 当前解码状态
    uint32_t current_element_id; // 当前元素ID
    uint64_t current_element_size; // 当前元素大小
    size_t element_data_received; // 当前元素已接收的数据字节数
    uint8_t id_bytes_received; // 已接收的ID字节数
    uint8_t size_bytes_received; // 已接收的大小字节数
    uint8_t id_buffer[4];     // ID缓冲区
    uint8_t size_buffer[8];   // 大小缓冲区
} WEBMDecoderData;

// 状态处理函数类型
typedef bool (*WEBMStateHandler)(WEBMDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 状态机条目
typedef struct {
    WEBMDecoderState state;
    WEBMStateHandler handler;
} WEBMStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif // DECODE_WEBM_H
