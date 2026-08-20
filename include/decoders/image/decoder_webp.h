#ifndef DECODE_WEBP_H
#define DECODE_WEBP_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// WEBP解码器创建函数
Decoder* webp_decoder_create(void);

// WebP文件结构
#pragma pack(push, 1)

// RIFF头 (12字节)
typedef struct {
    char riff_fourcc[4];      // "RIFF"
    uint32_t file_size;       // 文件大小 - 8
    char webp_fourcc[4];      // "WEBP"
} WebpRiffHeader;

// VP8/VP8L/VP8X块头 (8字节)
typedef struct {
    char fourcc[4];           // "VP8 ", "VP8L", "VP8X"
    uint32_t chunk_size;      // 块大小
} WebpChunkHeader;

// VP8X扩展头 (10字节)
typedef struct {
    uint8_t flags;            // 标志位
    uint8_t reserved[3];      // 保留
    uint32_t canvas_width_minus_one : 24;  // 画布宽度-1 (24位)
    uint32_t canvas_height_minus_one : 24; // 画布高度-1 (24位)
} WebpVp8xHeader;

#pragma pack(pop)

// WebP解码器状态定义
typedef enum {
    WEBP_STATE_RIFF_HEADER,   // 等待RIFF头 (12字节)
    WEBP_STATE_CHUNK_HEADER,  // 等待块头 (8字节)
    WEBP_STATE_CHUNK_DATA,    // 处理块数据
    WEBP_STATE_COMPLETE,      // 解析完成
    WEBP_STATE_ERROR          // 错误状态
} WEBPDecoderState;

// WEBP解码器私有数据
typedef struct {
    char protocol[16];        // 协议名称
    size_t total_bytes;       // 已处理总字节数
    uint8_t* buffer;          // 缓冲区
    size_t buffer_size;       // 缓冲区大小
    size_t buffer_capacity;   // 缓冲区容量

    // WebP文件头信息
    WebpRiffHeader riff_header;
    WebpChunkHeader current_chunk;
    WebpVp8xHeader vp8x_header;

    // 图像参数
    uint32_t width;           // 图像宽度
    uint32_t height;          // 图像高度
    uint8_t has_alpha;        // 是否有Alpha通道
    uint8_t has_animation;    // 是否有动画
    uint8_t has_icc;          // 是否有ICC配置文件
    uint8_t has_exif;         // 是否有EXIF元数据
    uint8_t has_xmp;          // 是否有XMP元数据
    uint8_t is_lossy;         // 是否有损压缩 (VP8)
    uint8_t is_lossless;      // 是否无损压缩 (VP8L)

    // 状态机状态
    WEBPDecoderState state;   // 当前解码状态
    size_t bytes_needed;      // 当前状态需要的字节数
    size_t chunk_data_received; // 当前块已接收的数据字节数
    uint32_t chunk_count;     // 处理的块数量
} WEBPDecoderData;

// 状态处理函数类型
typedef bool (*WEBPStateHandler)(WEBPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 状态机条目
typedef struct {
    WEBPDecoderState state;
    WEBPStateHandler handler;
} WEBPStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif // DECODE_WEBP_H
