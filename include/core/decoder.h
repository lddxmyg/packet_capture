#ifndef DECODER_H
#define DECODER_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Decoder structure
typedef struct Decoder Decoder;

// Decoder operation function pointer types
typedef bool (*DecoderInitFunc)(Decoder* decoder);
typedef void (*DecoderResetFunc)(Decoder* decoder);
typedef size_t (*DecoderDecodeFunc)(Decoder* decoder, const uint8_t* data, size_t length, bool is_final, uint8_t* output_buffer, size_t output_capacity);
typedef const char* (*DecoderGetProtocolFunc)(Decoder* decoder);
typedef void (*DecoderDestroyFunc)(Decoder* decoder);
typedef void* (*DecoderGetMetadataFunc)(Decoder* decoder);  // 新增：获取元数据函数类型
typedef void (*DecoderFreeMetadataFunc)(void* metadata);    // 新增：释放元数据函数类型

// 解码器元数据结构
typedef struct {
    // 通用信息
    const char* format_name;        // 格式名称 (如 "AVI", "MKV", "OGG", "M4A")
    const char* codec_name;         // 编解码器名称 (如 "H.264", "AAC", "MP3")
    const char* mime_type;          // MIME类型 (如 "video/avi", "audio/mpeg")

    // 视频参数 (视频文件适用)
    uint32_t video_width;           // 视频宽度 (像素)
    uint32_t video_height;          // 视频高度 (像素)
    uint32_t frame_rate_num;        // 帧率分子
    uint32_t frame_rate_den;        // 帧率分母
    uint32_t total_frames;          // 总帧数
    uint32_t video_bitrate;         // 视频位率 (bps)
    uint32_t video_stream_index;    // 视频流索引

    // 音频参数 (音频文件适用)
    uint32_t audio_sample_rate;     // 音频采样率 (Hz)
    uint16_t audio_channels;        // 音频声道数
    uint16_t audio_bits_per_sample; // 音频每采样位数
    uint32_t audio_bitrate;         // 音频位率 (bps)
    uint32_t audio_stream_index;    // 音频流索引

    // 容器参数
    uint64_t duration_ms;           // 总时长 (毫秒)
    uint64_t file_size;             // 文件大小 (字节)
    uint32_t stream_count;          // 流数量
    uint32_t parse_errors;          // 解析错误数

    // 解析状态
    bool is_complete;               // 解析是否完成
    bool has_video;                 // 是否包含视频
    bool has_audio;                 // 是否包含音频

    // 扩展字段 (保留给特定格式的额外信息)
    void* format_specific_data;     // 格式特定数据
    size_t format_specific_size;    // 格式特定数据大小
} DecoderMetadata;

// Decoder structure definition
struct Decoder {
    void* private_data;  // Decoder private data
    int mem_category;    // Memory allocation category for this decoder
    DecoderInitFunc init;
    DecoderResetFunc reset;
    DecoderDecodeFunc decode;
    DecoderGetProtocolFunc get_protocol;
    DecoderDestroyFunc destroy;
    DecoderGetMetadataFunc get_metadata;     // 新增：获取元数据
    DecoderFreeMetadataFunc free_metadata;   // 新增：释放元数据
};

// Decoder manager
typedef struct DecoderManager DecoderManager;

// Decoder factory function type
typedef Decoder* (*DecoderFactoryFunc)(void);

// Decoder manager functions
DecoderManager* decoder_manager_create(void);
void decoder_manager_destroy(DecoderManager* manager);
bool decoder_manager_register(DecoderManager* manager, const char* protocol, DecoderFactoryFunc factory);
Decoder* decoder_manager_create_decoder(DecoderManager* manager, const char* protocol);

// Decoder common functions
size_t decoder_decode(Decoder* decoder, const uint8_t* data, size_t length, bool is_final, uint8_t* output_buffer, size_t output_capacity);
const char* decoder_get_protocol(Decoder* decoder);
bool decoder_init(Decoder* decoder);
void decoder_reset(Decoder* decoder);
void decoder_destroy(Decoder* decoder);

// Metadata functions
DecoderMetadata* decoder_get_metadata(Decoder* decoder);
void decoder_free_metadata(DecoderMetadata* metadata);

#ifdef __cplusplus
}
#endif

#endif // DECODER_H