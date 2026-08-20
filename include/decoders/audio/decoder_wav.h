#ifndef DECODE_WAV_H
#define DECODE_WAV_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// WAV解码器创建函数
Decoder* wav_decoder_create(void);

// WAV文件结构 (RIFF格式)
#pragma pack(push, 1)

// RIFF头 (12字节)
typedef struct {
    char riff_id[4];          // "RIFF"
    uint32_t file_size;       // 文件大小 - 8
    char wave_id[4];          // "WAVE"
} WavRiffHeader;

// 块头 (8字节)
typedef struct {
    char chunk_id[4];         // 块ID
    uint32_t chunk_size;      // 块大小
} WavChunkHeader;

// fmt块 (16字节最小)
typedef struct {
    uint16_t audio_format;    // 音频格式 (1=PCM)
    uint16_t num_channels;    // 声道数
    uint32_t sample_rate;     // 采样率
    uint32_t byte_rate;       // 字节率
    uint16_t block_align;     // 块对齐
    uint16_t bits_per_sample; // 每样本位数
} WavFmtChunk;

#pragma pack(pop)

// WAV解码器状态定义
typedef enum {
    WAV_STATE_RIFF_HEADER,    // 等待RIFF头 (12字节)
    WAV_STATE_CHUNK_HEADER,   // 等待块头 (8字节)
    WAV_STATE_CHUNK_DATA,     // 处理块数据
    WAV_STATE_COMPLETE,       // 解析完成
    WAV_STATE_ERROR           // 错误状态
} WAVDecoderState;

// WAV解码器私有数据
typedef struct {
    char protocol[16];        // 协议名称
    size_t total_bytes;       // 已处理总字节数
    uint8_t* buffer;          // 缓冲区
    size_t buffer_size;       // 缓冲区大小
    size_t buffer_capacity;   // 缓冲区容量

    // WAV文件信息
    WavRiffHeader riff_header;
    WavChunkHeader current_chunk;
    WavFmtChunk fmt_chunk;

    // 音频参数
    uint16_t audio_format;    // 音频格式
    uint16_t num_channels;    // 声道数
    uint32_t sample_rate;     // 采样率
    uint16_t bits_per_sample; // 每样本位数
    uint32_t data_size;       // 数据大小
    uint8_t has_fmt;          // 是否有fmt块
    uint8_t has_data;         // 是否有data块

    // 状态机状态
    WAVDecoderState state;    // 当前解码状态
    size_t chunk_data_received; // 当前块已接收的数据字节数
    uint32_t chunk_count;     // 处理的块数量
} WAVDecoderData;

// 状态处理函数类型
typedef bool (*WAVStateHandler)(WAVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 状态机条目
typedef struct {
    WAVDecoderState state;
    WAVStateHandler handler;
} WAVStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif // DECODE_WAV_H
