#ifndef DECODER_AAC_H
#define DECODER_AAC_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// AAC解码器创建函数
Decoder* aac_decoder_create(void);

// ADTS头部结构 (7字节或9字节带CRC)
#pragma pack(push, 1)
typedef struct {
    // 第一个32位字
    uint16_t syncword:12;     // 同步字 0xFFF
    uint8_t mpeg_version:1;   // MPEG版本: 0=MPEG-4, 1=MPEG-2
    uint8_t layer:2;          // 层: 总是00
    uint8_t protection_absent:1; // 保护缺失: 1=无CRC, 0=有CRC
    // 第二个32位字
    uint8_t profile:2;        // 对象类型: 0=Main, 1=LC, 2=SSR, 3=reserved
    uint8_t sampling_frequency_index:4; // 采样频率索引
    uint8_t private_bit:1;    // 私有位
    uint8_t channel_configuration:3; // 声道配置
    uint8_t original_copy:1;  // 原始/复制
    uint8_t home:1;           // 家
    // 第三个32位字
    uint8_t copyright_identification_bit:1; // 版权标识位
    uint8_t copyright_identification_start:1; // 版权标识开始
    uint16_t frame_length:13; // 帧长度 (包括头部)
    // 第四个32位字
    uint16_t buffer_fullness:11; // 缓冲器充满度
    uint8_t number_of_frames:2; // 帧数: 一般为1
    // CRC (可选，如果protection_absent=0)
    uint16_t crc_check;       // CRC校验
} ADTSHeader;

// ADIF头部结构
typedef struct {
    uint32_t syncword;        // 同步字 "ADIF"
    uint8_t copyright_id_present; // 版权标识存在
    uint8_t original_copy;    // 原始/复制
    uint8_t home;             // 家
    uint8_t bitstream_type;   // 比特流类型
    uint32_t bitrate;         // 比特率
    uint32_t num_program_config_elements; // 程序配置元素数量
    // 可变长度字段
} ADIFHeader;

// Audio Element结构
typedef struct {
    uint8_t element_type;     // 元素类型
    uint8_t sampling_frequency_index; // 采样频率索引
    uint8_t channel_configuration; // 声道配置
    uint8_t profile;          // 对象类型
} AudioElement;

// Program Config结构
typedef struct {
    uint8_t config_index;     // 配置索引
    uint8_t sampling_frequency_index; // 采样频率索引
    uint8_t channel_configuration; // 声道配置
    uint8_t profile;          // 对象类型
} ProgramConfig;
#pragma pack(pop)

// AAC解码器私有数据
typedef struct {
    char protocol[16];        // 协议名称
    size_t total_bytes;       // 已处理总字节数
    uint8_t* buffer;          // 缓冲区
    size_t buffer_size;       // 缓冲区大小
    size_t buffer_capacity;   // 缓冲区容量

    // 格式检测
    uint8_t format_type;      // 0=未知, 1=ADTS, 2=ADIF, 3=RAW
    bool header_parsed;       // 头部是否已解析

    // ADTS格式数据
    ADTSHeader adts_header;   // ADTS头部信息
    uint32_t adts_frame_count; // ADTS帧计数

    // ADIF格式数据
    ADIFHeader adif_header;   // ADIF头部信息

    // 音频参数
    uint32_t sample_rate;     // 采样率 (Hz)
    uint16_t channels;        // 声道数
    uint8_t profile;          // AAC对象类型: 0=Main, 1=LC, 2=SSR, 3=reserved
    uint8_t bit_depth;        // 位深度 (通常16位)

    // 统计信息
    uint32_t frame_count;     // 已解码帧数
    uint32_t total_samples;   // 总样本数
    uint64_t bitrate;         // 比特率 (bps)

    // 流状态
    bool in_frame;            // 是否在帧中
    size_t frame_bytes_needed; // 当前帧需要的字节数
    size_t frame_bytes_received; // 当前帧已接收字节数

} AACDecoderData;

#ifdef __cplusplus
}
#endif

#endif // DECODER_AAC_H
