#ifndef DECODER_FLAC_H
#define DECODER_FLAC_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// FLAC解码器创建函数
Decoder* flac_decoder_create(void);

// FLAC文件格式定义
#define FLAC_MARKER 0x664C6143  // "fLaC"的十六进制表示

// FLAC元数据块类型
typedef enum {
    FLAC_METADATA_STREAMINFO = 0,
    FLAC_METADATA_PADDING = 1,
    FLAC_METADATA_APPLICATION = 2,
    FLAC_METADATA_SEEKTABLE = 3,
    FLAC_METADATA_VORBIS_COMMENT = 4,
    FLAC_METADATA_CUESHEET = 5,
    FLAC_METADATA_PICTURE = 6,
    FLAC_METADATA_INVALID = 127
} FLACMetadataType;

// FLAC元数据块头（小端字节序）
#pragma pack(push, 1)
typedef struct {
    uint8_t is_last : 1;      // 是否是最后一个元数据块
    uint8_t type : 7;         // 元数据块类型
    uint8_t length[3];        // 块长度（24位）
} FLACMetadataBlockHeader;

// FLAC STREAMINFO 元数据块（34字节）
typedef struct {
    uint16_t min_block_size;   // 最小块大小（样本数）
    uint16_t max_block_size;   // 最大块大小（样本数）
    uint32_t min_frame_size;   // 最小帧大小（字节数）
    uint32_t max_frame_size;   // 最大帧大小（字节数）
    uint32_t sample_rate;      // 采样率（Hz）
    uint8_t channels;          // 声道数（1-8）
    uint8_t bits_per_sample;   // 位深度（4-32）
    uint64_t total_samples;    // 总样本数
    uint8_t md5_signature[16]; // MD5签名
} FLACStreamInfo;

// FLAC帧头（简化版本）
typedef struct {
    uint32_t sync_code : 14;   // 同步码（0x3FFE）
    uint32_t reserved : 1;     // 保留位
    uint32_t blocking_strategy : 1; // 块策略
    uint32_t block_size : 4;   // 块大小
    uint32_t sample_rate : 4;  // 采样率
    uint32_t channel_assignment : 4; // 声道分配
    uint32_t sample_size : 3;  // 样本大小
    uint32_t reserved2 : 1;    // 保留位
} FLACFrameHeader;
#pragma pack(pop)

// FLAC解码器私有数据
typedef struct {
    char protocol[16];               // 协议名称
    size_t total_bytes;              // 已处理总字节数
    uint8_t* buffer;                 // 缓冲区
    size_t buffer_size;              // 缓冲区大小
    size_t buffer_capacity;          // 缓冲区容量

    // FLAC格式特定字段
    bool marker_found;               // 是否找到FLAC标记
    bool streaminfo_parsed;          // 是否解析了STREAMINFO
    uint8_t metadata_blocks_count;   // 元数据块数量

    // STREAMINFO字段
    uint16_t min_block_size;         // 最小块大小（样本数）
    uint16_t max_block_size;         // 最大块大小（样本数）
    uint32_t min_frame_size;         // 最小帧大小（字节数）
    uint32_t max_frame_size;         // 最大帧大小（字节数）

    // 音频参数
    uint32_t sample_rate;            // 采样率（Hz）
    uint8_t channels;                // 声道数
    uint8_t bits_per_sample;         // 位深度
    uint64_t total_samples;          // 总样本数
    uint32_t duration_ms;            // 时长（毫秒）

    // 统计信息
    uint32_t frame_count;            // 帧数
    uint64_t audio_samples;          // 音频样本数

    // 状态标志
    bool in_frame;                   // 是否在帧中
    uint32_t frame_bytes_needed;     // 帧需要字节数
    uint32_t frame_bytes_received;   // 帧已接收字节数
} FLACDecoderData;

#ifdef __cplusplus
}
#endif

#endif // DECODER_FLAC_H
