#ifndef DECODER_OGG_H
#define DECODER_OGG_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// OGG解码器创建函数
Decoder* ogg_decoder_create(void);

// OGG页头结构 (27字节 + 段表)
#pragma pack(push, 1)
typedef struct {
    // 捕获模式: "OggS" (4字节)
    uint8_t capture_pattern[4];
    // 版本: 0 (1字节)
    uint8_t version;
    // 页类型标志 (1字节)
    uint8_t header_type;
    // 颗粒位置 (8字节，有符号64位)
    int64_t granule_position;
    // 位流序列号 (4字节)
    uint32_t bitstream_serial;
    // 页序列号 (4字节)
    uint32_t page_sequence;
    // 校验和 (4字节)
    uint32_t checksum;
    // 段数 (1字节)
    uint8_t page_segments;
    // 段大小表 (可变长度，最多255字节)
    uint8_t segment_table[255];
} OGGPageHeader;

// OGG文件信息
typedef struct {
    uint32_t version;          // OGG版本
    uint32_t channels;         // 声道数
    uint32_t sample_rate;      // 采样率 (Hz)
    uint32_t bitrate_nominal;  // 标称位率 (bps)
    uint32_t bitrate_maximum;  // 最大位率
    uint32_t bitrate_minimum;  // 最小位率
    uint32_t blocksize_0;      // 块大小0
    uint32_t blocksize_1;      // 块大小1
    char codec[16];            // 编解码器 (如"Vorbis", "Opus")
    uint32_t total_pages;      // 总页数
    uint64_t total_samples;    // 总样本数
    uint32_t duration_ms;      // 时长 (毫秒)
} OGGFileInfo;

#pragma pack(pop)

// OGG解码器私有数据
typedef struct {
    char protocol[16];        // 协议名称
    size_t total_bytes;       // 已处理总字节数
    uint8_t* buffer;          // 缓冲区
    size_t buffer_size;       // 缓冲区大小
    size_t buffer_capacity;   // 缓冲区容量

    // 解析状态
    enum {
        OGG_STATE_PAGE_SEARCH,    // 搜索页头
        OGG_STATE_PAGE_HEADER,    // 解析页头
        OGG_STATE_PAGE_DATA,      // 解析页数据
        OGG_STATE_ID_HEADER,      // 解析标识头
        OGG_STATE_COMMENT_HEADER, // 解析注释头
        OGG_STATE_SETUP_HEADER    // 解析设置头
    } state;

    size_t bytes_needed;      // 当前状态需要的字节数
    size_t data_received;     // 当前页/头已接收的数据字节数
    OGGPageHeader current_page; // 当前正在解析的页头

    // 文件信息
    OGGFileInfo file_info;

    // 统计信息
    uint32_t page_count;      // 已解析页数
    uint32_t valid_pages;     // 有效页数
    uint32_t parse_errors;    // 解析错误数

    // 音频参数
    uint32_t sample_rate;     // 采样率 (Hz)
    uint32_t channels;        // 声道数
    uint32_t bitrate;         // 位率 (bps)
    uint32_t duration_ms;     // 时长 (毫秒)

    // 数据位置
    size_t data_offset;       // 音频数据开始位置
} OGGDecoderData;

// OGG页类型标志
#define OGG_FLAG_CONTINUATION 0x01  // 继续包
#define OGG_FLAG_BOS          0x02  // 位流开始
#define OGG_FLAG_EOS          0x04  // 位流结束

// OGG捕获模式常量
#define OGG_CAPTURE_PATTERN 0x4F676753  // "OggS" 的十六进制表示

#ifdef __cplusplus
}
#endif

#endif // DECODER_OGG_H
