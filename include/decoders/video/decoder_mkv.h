#ifndef DECODER_MKV_H
#define DECODER_MKV_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// MKV解码器创建函数
Decoder* mkv_decoder_create(void);

// EBML元素头结构
#pragma pack(push, 1)
typedef struct {
    uint8_t id_bytes[4];      // 元素ID（可变长度）
    uint8_t size_bytes[8];    // 元素大小（可变长度）
    size_t id_length;         // ID实际长度
    size_t size_length;       // 大小实际长度
    uint64_t id;             // 解码后的ID
    uint64_t size;           // 解码后的大小
} EBMLElementHeader;

// EBML头结构
typedef struct {
    uint64_t ebml_version;
    uint64_t ebml_read_version;
    uint64_t ebml_max_id_length;
    uint64_t ebml_max_size_length;
    char doc_type[32];
    uint64_t doc_type_version;
    uint64_t doc_type_read_version;
} EBMLHeader;

// MKV Segment信息
typedef struct {
    uint64_t timecode_scale;  // 时间码刻度（纳秒）
    double duration;          // 片段时长（秒）
    char title[256];          // 片段标题
    char muxing_app[256];     // 混流应用
    char writing_app[256];    // 写入应用
} SegmentInfo;

// MKV Track条目
typedef struct {
    uint64_t track_number;
    uint64_t track_uid;
    uint64_t track_type;      // 1:视频, 2:音频, 3:复杂, 0x10:标志, 0x11:排除
    char codec_id[64];        // 编解码器ID
    char name[128];           // 轨道名称
    char language[16];        // 语言代码

    // 视频特定字段
    uint64_t video_width;
    uint64_t video_height;
    uint64_t video_display_width;
    uint64_t video_display_height;
    uint64_t video_pixel_width;
    uint64_t video_pixel_height;
    uint64_t video_frame_rate; // 帧率 * 1000
    uint64_t video_stereo_mode; // 立体模式

    // 音频特定字段
    uint64_t audio_channels;
    uint64_t audio_bit_depth;
    uint64_t audio_sampling_frequency;
    uint64_t audio_output_sampling_frequency;
} TrackEntry;

// Cluster时间码
typedef struct {
    uint64_t timecode;        // 簇时间码
    uint64_t position;        // 在文件中的位置
    uint64_t size;            // 簇大小
} ClusterInfo;

// Cue点
typedef struct {
    uint64_t time;            // 时间（以时间码刻度为单位）
    uint64_t track;           // 轨道号
    uint64_t cluster_position; // 簇位置
    uint64_t relative_position; // 相对位置
    uint64_t duration;        // 持续时间
} CuePoint;
#pragma pack(pop)

// MKV解码器私有数据
typedef struct {
    char protocol[16];        // 协议名称
    size_t total_bytes;       // 已处理总字节数
    uint8_t* buffer;          // 缓冲区
    size_t buffer_size;       // 缓冲区大小
    size_t buffer_capacity;   // 缓冲区容量

    // EBML/MKV解析状态
    enum {
        MKV_STATE_EBML_HEADER,      // 等待EBML头
        MKV_STATE_ELEMENT_HEADER,   // 等待元素头
        MKV_STATE_ELEMENT_DATA,     // 等待元素数据
        MKV_STATE_SEGMENT,          // 在Segment内
        MKV_STATE_TRACKS,           // 在Tracks内
        MKV_STATE_CLUSTER,          // 在Cluster内
        MKV_STATE_CUES              // 在Cues内
    } state;

    size_t bytes_needed;            // 当前状态需要的字节数
    size_t data_received;           // 当前元素已接收的数据字节数
    EBMLElementHeader current_element; // 当前正在解析的元素

    // 解析的元数据
    EBMLHeader ebml_header;
    SegmentInfo segment_info;

    TrackEntry* tracks;             // 轨道数组
    uint32_t track_count;
    uint32_t track_capacity;

    ClusterInfo* clusters;          // 簇数组
    uint32_t cluster_count;
    uint32_t cluster_capacity;

    CuePoint* cues;                 // Cue点数组
    uint32_t cue_count;
    uint32_t cue_capacity;

    // 提取的关键信息
    uint32_t video_width;
    uint32_t video_height;
    uint32_t video_frame_rate_num;
    uint32_t video_frame_rate_den;
    uint32_t audio_channels;
    uint32_t audio_sample_rate;
    uint32_t audio_bit_depth;
    uint32_t video_track_index;
    uint32_t audio_track_index;

    // 统计信息
    uint32_t element_count;
    uint32_t cluster_data_size;
    uint32_t parsed_video_frames;
    uint32_t parsed_audio_blocks;
} MKVDecoderData;

// EBML元素ID常量
#define EBML_ID_EBML                 0x1A45DFA3
#define EBML_ID_SEGMENT              0x18538067
#define EBML_ID_TRACKS               0x1654AE6B
#define EBML_ID_TRACK_ENTRY          0xAE
#define EBML_ID_CLUSTER              0x1F43B675
#define EBML_ID_CUES                 0x1C53BB6B
#define EBML_ID_INFO                 0x1549A966
#define EBML_ID_TIMECODE_SCALE       0x2AD7B1
#define EBML_ID_DURATION             0x4489
#define EBML_ID_TITLE                0x7BA9
#define EBML_ID_MUXING_APP           0x4D80
#define EBML_ID_WRITING_APP          0x5741

// Track相关元素ID
#define EBML_ID_TRACK_NUMBER         0xD7
#define EBML_ID_TRACK_UID            0x73C5
#define EBML_ID_TRACK_TYPE           0x83
#define EBML_ID_CODEC_ID             0x86
#define EBML_ID_NAME                 0x536E
#define EBML_ID_LANGUAGE             0x22B59C

// 视频相关元素ID
#define EBML_ID_VIDEO                0xE0
#define EBML_ID_PIXEL_WIDTH          0xB0
#define EBML_ID_PIXEL_HEIGHT         0xBA
#define EBML_ID_DISPLAY_WIDTH        0x54B0
#define EBML_ID_DISPLAY_HEIGHT       0x54BA
#define EBML_ID_FRAME_RATE           0x2383E3
#define EBML_ID_STEREO_MODE          0x53B8

// 音频相关元素ID
#define EBML_ID_AUDIO                0xE1
#define EBML_ID_CHANNELS             0x9F
#define EBML_ID_BIT_DEPTH            0x6264
#define EBML_ID_SAMPLING_FREQUENCY   0xB5
#define EBML_ID_OUTPUT_SAMPLING_FREQ 0x78B5

// Cluster相关元素ID
#define EBML_ID_TIMECODE             0xE7
#define EBML_ID_SIMPLE_BLOCK         0xA3
#define EBML_ID_BLOCK_GROUP          0xA0

// Cue相关元素ID
#define EBML_ID_CUE_TIME             0xB3
#define EBML_ID_CUE_TRACK            0xF7
#define EBML_ID_CUE_CLUSTER_POSITION 0xF1
#define EBML_ID_CUE_RELATIVE_POSITION 0xF0
#define EBML_ID_CUE_DURATION         0xB2

// 轨道类型常量
#define MKV_TRACK_TYPE_VIDEO         1
#define MKV_TRACK_TYPE_AUDIO         2
#define MKV_TRACK_TYPE_COMPLEX       3
#define MKV_TRACK_TYPE_LOGO          0x10
#define MKV_TRACK_TYPE_SUBTITLE      0x11
#define MKV_TRACK_TYPE_BUTTONS       0x12
#define MKV_TRACK_TYPE_CONTROL       0x20

#ifdef __cplusplus
}
#endif

#endif // DECODER_MKV_H
