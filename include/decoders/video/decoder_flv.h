#ifndef DECODER_FLV_H
#define DECODER_FLV_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// FLV解码器创建函数
Decoder* flv_decoder_create(void);

// FLV文件头结构 (9字节)
#pragma pack(push, 1)
typedef struct {
    uint8_t signature[3];     // "FLV"
    uint8_t version;          // 版本，通常为1
    uint8_t flags;            // 标志位：第0位=1表示有音频，第2位=1表示有视频
    uint32_t header_size;     // 头部大小，通常为9 (big-endian)
} FLVHeader;

// FLV标签头结构 (11字节)
typedef struct {
    uint8_t tag_type;         // 标签类型：8=音频，9=视频，18=脚本数据
    uint32_t data_size;       // 数据大小 (24位，big-endian)
    uint32_t timestamp;       // 时间戳 (24位，big-endian)
    uint8_t timestamp_ext;    // 时间戳扩展 (高8位)
    uint32_t stream_id;       // 流ID (24位，big-endian，通常为0)
} FLVTagHeader;

// FLV音频标签数据头 (1字节，当tag_type=8时)
typedef struct {
    uint8_t sound_format : 4; // 声音格式
    uint8_t sound_rate : 2;   // 采样率
    uint8_t sound_size : 1;   // 采样大小
    uint8_t sound_type : 1;   // 声道
} FLVAudioTagHeader;

// FLV视频标签数据头 (1字节，当tag_type=9时)
typedef struct {
    uint8_t frame_type : 4;   // 帧类型
    uint8_t codec_id : 4;     // 编码ID
} FLVVideoTagHeader;

// AAC音频包类型 (当sound_format=10时的第二个字节)
typedef enum {
    AAC_SEQUENCE_HEADER = 0,  // AAC序列头 (AudioSpecificConfig)
    AAC_RAW_DATA = 1          // AAC原始数据
} AACPacketType;

// AVC视频包类型 (当codec_id=7时的第二个字节)
typedef enum {
    AVC_SEQUENCE_HEADER = 0,  // AVC序列头 (AVCDecoderConfigurationRecord)
    AVC_NALU = 1,             // AVC NALU
    AVC_END_OF_SEQUENCE = 2   // AVC序列结束
} AVCPacketType;

// AMF数据类型
typedef enum {
    AMF_NUMBER = 0x00,
    AMF_BOOLEAN = 0x01,
    AMF_STRING = 0x02,
    AMF_OBJECT = 0x03,
    AMF_NULL = 0x05,
    AMF_UNDEFINED = 0x06,
    AMF_ECMA_ARRAY = 0x08,
    AMF_OBJECT_END = 0x09,
    AMF_STRICT_ARRAY = 0x0A,
    AMF_DATE = 0x0B,
    AMF_LONG_STRING = 0x0C
} AMFDataType;

// AVC配置信息
typedef struct {
    uint8_t configuration_version;
    uint8_t avc_profile_indication;
    uint8_t profile_compatibility;
    uint8_t avc_level_indication;
    uint8_t length_size_minus_one;
    uint8_t num_of_sps;
    uint16_t sps_length;
    uint8_t num_of_pps;
    uint16_t pps_length;
} AVCDecoderConfig;

// AAC配置信息
typedef struct {
    uint8_t audio_object_type;
    uint8_t sampling_frequency_index;
    uint32_t sampling_frequency;
    uint8_t channel_configuration;
} AudioSpecificConfig;

// 脚本数据元信息
typedef struct {
    double duration;          // 时长（秒）
    double width;             // 视频宽度
    double height;            // 视频高度
    double videodatarate;     // 视频码率（kbps）
    double framerate;         // 帧率
    double videocodecid;      // 视频编码ID
    double audiodatarate;     // 音频码率（kbps）
    double audiosamplerate;   // 音频采样率
    double audiosamplesize;   // 音频采样大小
    uint8_t stereo;           // 是否立体声
    double audiocodecid;      // 音频编码ID
    double filesize;          // 文件大小
    uint8_t has_video;        // 是否有视频
    uint8_t has_audio;        // 是否有音频
    uint8_t has_metadata;     // 是否有元数据
} FLVMetadata;
#pragma pack(pop)

// FLV解码器私有数据
typedef struct {
    char protocol[16];              // 协议名称
    size_t total_bytes;             // 已处理总字节数
    uint8_t* buffer;                // 缓冲区
    size_t buffer_size;             // 缓冲区大小
    size_t buffer_capacity;         // 缓冲区容量

    // FLV格式特定字段
    FLVHeader header;               // FLV文件头
    uint32_t previous_tag_size;     // 上一个标签大小
    uint32_t tag_count;             // 已处理的标签数量
    uint32_t audio_tag_count;       // 音频标签数量
    uint32_t video_tag_count;       // 视频标签数量
    uint32_t script_tag_count;      // 脚本标签数量
    uint32_t keyframe_count;        // 关键帧数量

    // 编码配置信息
    AVCDecoderConfig avc_config;    // AVC配置
    AudioSpecificConfig aac_config; // AAC配置
    FLVMetadata metadata;           // 元数据
    uint8_t has_avc_config;         // 是否已解析AVC配置
    uint8_t has_aac_config;         // 是否已解析AAC配置

    // 当前解析状态
    enum {
        FLV_STATE_HEADER,           // 等待文件头
        FLV_STATE_TAG_SIZE,         // 等待上一个标签大小
        FLV_STATE_TAG_HEADER,       // 等待标签头
        FLV_STATE_TAG_DATA          // 等待标签数据
    } state;

    size_t bytes_needed;            // 当前状态需要的字节数
    FLVTagHeader current_tag;       // 当前正在解析的标签头
    size_t data_received;           // 当前标签已接收的数据字节数
} FLVDecoderData;

#ifdef __cplusplus
}
#endif

#endif // DECODER_FLV_H
