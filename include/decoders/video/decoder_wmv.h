#ifndef DECODE_WMV_H
#define DECODE_WMV_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// WMV解码器创建函数
Decoder* wmv_decoder_create(void);

// ASF/WMV格式关键结构定义
#pragma pack(push, 1)

// ASF对象头结构 (24字节: 16字节GUID + 8字节大小)
typedef struct {
    uint8_t guid[16];         // 对象GUID（小端字节序）
    uint64_t object_size;     // 对象大小（包括头和数据）
} ASFObjectHeader;

// ASF文件属性对象 (104字节，符合 ASF 规范：preroll 为 QWORD)
typedef struct {
    ASFObjectHeader header;   // 对象头
    uint8_t file_id[16];      // 文件ID GUID
    uint64_t file_size;       // 文件大小（字节）
    uint64_t creation_date;   // 创建日期（100纳秒间隔，从1601-01-01 UTC）
    uint64_t data_packets;    // 数据包数量
    uint64_t play_duration;   // 播放时长（100纳秒间隔）
    uint64_t send_duration;   // 发送时长（100纳秒间隔）
    uint64_t preroll;         // 预卷时间（100纳秒间隔，QWORD）
    uint32_t flags;           // 标志位
    uint32_t min_data_packet_size;    // 最小数据包大小
    uint32_t max_data_packet_size;    // 最大数据包大小
    uint32_t max_bitrate;             // 最大比特率（bps）
} ASFFilePropertiesObject;

// ASF流属性对象 (最小78字节)
typedef struct {
    ASFObjectHeader header;   // 对象头
    uint8_t stream_type[16];  // 流类型GUID（视频/音频）
    uint8_t error_correction_type[16]; // 错误纠正类型GUID
    uint64_t time_offset;     // 时间偏移（100纳秒间隔）
    uint32_t type_specific_data_size; // 类型特定数据大小
    uint32_t error_correction_data_size; // 错误纠正数据大小
    uint16_t flags;           // 流标志
    uint32_t reserved;        // 保留字段
    // 类型特定数据（变长，根据流类型不同）
} ASFStreamPropertiesObject;

// ASF视频流属性扩展数据 (符合 ASF 规范: 宽/高/1字节保留标志/格式数据大小)
typedef struct {
    uint32_t width;           // 视频宽度（像素）
    uint32_t height;          // 视频高度（像素）
    uint8_t reserved_flags;   // 保留标志（1字节）
    uint32_t format_data_size; // 格式数据大小
    // 格式数据（变长，以 16 字节编解码器 GUID 开头）
} ASFVideoStreamFormatData;

// ASF音频流属性扩展数据
typedef struct {
    uint16_t codec_id;        // 编解码器ID
    uint16_t channels;        // 声道数
    uint32_t samples_per_second; // 每秒采样数
    uint32_t avg_bytes_per_second; // 平均每秒字节数
    uint16_t block_align;     // 块对齐
    uint16_t bits_per_sample; // 每采样位数
    uint16_t codec_specific_data_size; // 编解码器特定数据大小
    // 编解码器特定数据（变长）
} ASFAudioStreamFormatData;

// ASF编解码器列表条目
typedef struct {
    uint16_t type;            // 条目类型（1=视频，2=音频）
    uint16_t codec_name_length; // 编解码器名称长度
    uint16_t codec_description_length; // 编解码器描述长度
    uint16_t codec_information_length; // 编解码器信息长度
    // 变长字段：名称、描述、信息
} ASFCodecListEntry;

#pragma pack(pop)

// ASF对象GUID常量（小端字节序表示）
#define ASF_GUID_HEADER_OBJECT {0x30, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C}
#define ASF_GUID_DATA_OBJECT {0x36, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C}
#define ASF_GUID_INDEX_OBJECT {0xE2, 0x29, 0xD6, 0xD3, 0xDA, 0x35, 0xD1, 0x11, 0x90, 0x34, 0x00, 0xA0, 0xC9, 0x03, 0x49, 0xBE}
#define ASF_GUID_FILE_PROPERTIES_OBJECT {0xA1, 0xDC, 0xAB, 0x8C, 0x47, 0xA9, 0xCF, 0x11, 0x8E, 0xE4, 0x00, 0xC0, 0x0C, 0x20, 0x53, 0x65}
#define ASF_GUID_STREAM_PROPERTIES_OBJECT {0xB7, 0xDC, 0xAB, 0x8C, 0x47, 0xA9, 0xCF, 0x11, 0x8E, 0xE4, 0x00, 0xC0, 0x0C, 0x20, 0x53, 0x65}
#define ASF_GUID_VIDEO_STREAM {0xBC, 0x19, 0xEF, 0xBD, 0x8F, 0x52, 0xCE, 0x11, 0x9F, 0x53, 0x00, 0x20, 0xAF, 0x0B, 0xA7, 0x70}
#define ASF_GUID_AUDIO_STREAM {0x40, 0x9E, 0x69, 0xF8, 0x4D, 0x5B, 0xCF, 0x11, 0xA8, 0xFD, 0x00, 0x80, 0x5F, 0x5C, 0x44, 0x2B}
#define ASF_GUID_COMMAND_STREAM {0x59, 0xDC, 0xAB, 0x8C, 0x47, 0xA9, 0xCF, 0x11, 0x8E, 0xE4, 0x00, 0xC0, 0x0C, 0x20, 0x53, 0x65}
#define ASF_GUID_CODEC_LIST_OBJECT {0x40, 0x52, 0xD1, 0x86, 0x1D, 0x31, 0xD0, 0x11, 0xA3, 0xA4, 0x00, 0xA0, 0xC9, 0x03, 0x48, 0xF6}

// WMV视频编解码器GUID常量
#define WMV_GUID_WMV1 {0x31, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}
#define WMV_GUID_WMV2 {0x32, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}
#define WMV_GUID_WMV3 {0x33, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}
#define WMV_GUID_WVC1 {0x57, 0x56, 0x43, 0x31, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}

// WMA音频编解码器GUID常量
#define WMA_GUID_WMA7 {0x61, 0x75, 0x64, 0x73, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}
#define WMA_GUID_WMA8 {0x40, 0x9E, 0x69, 0xF8, 0x4D, 0x5B, 0xCF, 0x11, 0xA8, 0xFD, 0x00, 0x80, 0x5F, 0x5C, 0x44, 0x2B}
#define WMA_GUID_WMA9 {0x16, 0x22, 0x56, 0x16, 0x64, 0xAC, 0xD2, 0x01, 0x96, 0x06, 0x00, 0x80, 0x66, 0x81, 0xF1, 0xF6}

// ASF文件标志
#define ASF_FLAG_BROADCAST    0x00000001  // 广播标志
#define ASF_FLAG_SEEKABLE     0x00000002  // 可查找标志

// ASF流标志
#define ASF_STREAM_FLAG_ENABLED   0x0001  // 流启用标志
#define ASF_STREAM_FLAG_MANDATORY 0x0002  // 流强制标志

// WMV解码器私有数据
typedef struct {
    char protocol[16];               // 协议名称
    size_t total_bytes;              // 已处理总字节数
    uint8_t* buffer;                 // 缓冲区
    size_t buffer_size;              // 缓冲区大小
    size_t buffer_capacity;          // 缓冲区容量

    // ASF解析状态
    enum {
        WMV_STATE_INITIAL,           // 初始状态，等待数据
        WMV_STATE_OBJECT_HEADER,     // 解析ASF对象头
        WMV_STATE_HEADER_OBJECT_DATA,// 解析Header Object数据
        WMV_STATE_DATA_OBJECT_HEADER,// 解析Data Object头
        WMV_STATE_DATA_OBJECT_DATA,  // 解析Data Object数据
        WMV_STATE_INDEX_OBJECT_DATA, // 解析Index Object数据
        WMV_STATE_COMPLETE           // 解析完成
    } state;

    // 当前解析的对象信息
    ASFObjectHeader current_object;  // 当前对象头
    size_t object_data_received;     // 当前对象已接收数据字节数
    size_t object_data_needed;       // 当前对象需要的数据字节数
    bool is_header_object;           // 当前是否为Header Object
    bool is_data_object;             // 当前是否为Data Object

    // 文件级元数据
    uint64_t file_size;              // 文件大小（字节）
    uint64_t duration_ms;            // 总时长（毫秒）
    uint64_t data_packets;           // 数据包数量
    uint32_t flags;                  // 文件标志
    uint32_t max_bitrate;            // 最大比特率（bps）
    uint32_t preroll_ms;             // 预卷时间（毫秒）

    // 流信息数组（动态分配）
    struct {
        uint8_t stream_type[16];     // 流类型GUID
        uint32_t stream_number;      // 流编号（1-based）
        uint16_t flags;              // 流标志
        uint64_t bitrate;            // 流比特率（bps）

        // 视频流信息
        uint32_t video_width;        // 视频宽度（像素）
        uint32_t video_height;       // 视频高度（像素）
        uint32_t frame_rate_num;     // 帧率分子
        uint32_t frame_rate_den;     // 帧率分母
        uint8_t video_codec_guid[16]; // 视频编解码器GUID
        char video_codec_name[32];   // 视频编解码器名称

        // 音频流信息
        uint32_t audio_sample_rate;  // 音频采样率（Hz）
        uint16_t audio_channels;     // 音频声道数
        uint16_t audio_bits_per_sample; // 音频每采样位数
        uint8_t audio_codec_guid[16]; // 音频编解码器GUID
        char audio_codec_name[32];   // 音频编解码器名称

        // 类型特定数据
        uint8_t* format_data;        // 格式数据（动态分配）
        size_t format_data_size;     // 格式数据大小
    } *streams;

    uint32_t stream_count;           // 流数量
    uint32_t stream_capacity;        // 流数组容量

    // 视频流统计（第一个视频流）
    uint32_t video_stream_index;     // 视频流索引（0表示无视频流）
    bool has_video;                  // 是否包含视频

    // 音频流统计（第一个音频流）
    uint32_t audio_stream_index;     // 音频流索引（0表示无音频流）
    bool has_audio;                  // 是否包含音频

    // 编解码器信息
    uint8_t** codec_list;            // 编解码器列表（动态分配）
    uint32_t codec_count;            // 编解码器数量

    // 解析统计
    uint32_t objects_parsed;         // 已解析的对象数量
    uint32_t parse_errors;           // 解析错误数
    bool parsing_complete;           // 解析是否完成
    bool metadata_extracted;         // 元数据是否已提取
} WMVDecoderData;

#ifdef __cplusplus
}
#endif

#endif // DECODE_WMV_H
