#ifndef DECODER_MPEG_H
#define DECODER_MPEG_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// MPEG解码器创建函数
Decoder* mpeg_decoder_create(void);

// MPEG起始码定义 (0x000001xx)
#define MPEG_START_CODE_PREFIX  0x000001
#define MPEG_SEQUENCE_HEADER    0x000001B3
#define MPEG_GOP_HEADER         0x000001B8
#define MPEG_PICTURE_HEADER     0x00000100
#define MPEG_SLICE_START_MIN    0x00000101
#define MPEG_SLICE_START_MAX    0x000001AF

// MPEG解码器状态定义
typedef enum {
    MPEG_STATE_START_CODE,    // 等待起始码 (4字节)
    MPEG_STATE_UNIT_DATA,     // 处理单元数据
    MPEG_STATE_COMPLETE,      // 解析完成
    MPEG_STATE_ERROR          // 错误状态
} MPEGDecoderState;

// MPEG解码器私有数据
typedef struct {
    char protocol[16];        // 协议名称
    size_t total_bytes;       // 已处理总字节数
    uint8_t* buffer;          // 缓冲区
    size_t buffer_size;       // 缓冲区大小
    size_t buffer_capacity;   // 缓冲区容量

    // MPEG文件信息
    uint8_t has_sequence;     // 是否有序列头
    uint8_t has_gop;          // 是否有GOP头
    uint8_t has_picture;      // 是否有图像头
    uint32_t unit_count;      // 单元数量

    // 状态机状态
    MPEGDecoderState state;   // 当前解码状态
    uint32_t current_start_code; // 当前起始码
    size_t start_code_bytes_received; // 已接收的起始码字节数
    uint8_t start_code_buffer[4]; // 起始码缓冲区
} MPEGDecoderData;

// 状态处理函数类型
typedef bool (*MPEGStateHandler)(MPEGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 状态机条目
typedef struct {
    MPEGDecoderState state;
    MPEGStateHandler handler;
} MPEGStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif // DECODER_MPEG_H
