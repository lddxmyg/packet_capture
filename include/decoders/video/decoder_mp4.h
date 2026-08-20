#ifndef DECODE_MP4_H
#define DECODE_MP4_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// MP4解码器创建函数
Decoder* mp4_decoder_create(void);

// MP4元数据获取和释放函数（在解码器内部使用）
static void* mp4_decoder_get_metadata(Decoder* decoder);
static void mp4_decoder_free_metadata(void* metadata);

// MP4 box (atom) 基础结构
#pragma pack(push, 1)
typedef struct {
    uint32_t size;          // box大小（包括头和内容），大端字节序
    char type[4];           // box类型，如'ftyp', 'moov', 'mdat'等
} MP4BoxHeader;

// 扩展大小的box（当size==1时使用）
typedef struct {
    uint32_t size;          // 必须为1
    char type[4];           // box类型
    uint64_t large_size;    // 扩展的64位大小
} MP4FullBoxHeader;

// ftyp box结构
typedef struct {
    MP4BoxHeader header;    // 基础头
    char major_brand[4];    // 主要品牌
    uint32_t minor_version; // 次要版本
    // 兼容品牌列表（变长）
} MP4FileTypeBox;

// mvhd box结构（影片头）
typedef struct {
    MP4BoxHeader header;    // 基础头
    uint8_t version;        // 版本（0或1）
    uint8_t flags[3];       // 标志
    uint32_t creation_time; // 创建时间（秒，从1904-01-01）
    uint32_t modification_time; // 修改时间
    uint32_t timescale;     // 时间尺度（每秒的刻度数）
    uint32_t duration;      // 时长（刻度数），version==0时是32位
    // version==1时使用64位duration，但这里简化处理
    int32_t rate;           // 播放速率（16.16定点数）
    int16_t volume;         // 音量（8.8定点数）
    // 其他字段省略...
} MP4MovieHeaderBox;

// tkhd box结构（轨道头）
typedef struct {
    MP4BoxHeader header;    // 基础头
    uint8_t version;        // 版本（0或1）
    uint8_t flags[3];       // 标志
    uint32_t creation_time; // 创建时间
    uint32_t modification_time; // 修改时间
    uint32_t track_id;      // 轨道ID
    uint32_t reserved1;     // 保留
    uint32_t duration;      // 时长（version==0时32位）
    // 更多字段省略...
} MP4TrackHeaderBox;

// 支持的MP4 box类型常量
#define MP4_BOX_FTYP 0x66747970  // 'ftyp'
#define MP4_BOX_MOOV 0x6D6F6F76  // 'moov'
#define MP4_BOX_MDAT 0x6D646174  // 'mdat'
#define MP4_BOX_MVHD 0x6D766864  // 'mvhd'
#define MP4_BOX_TRAK 0x7472616B  // 'trak'
#define MP4_BOX_TKHD 0x746B6864  // 'tkhd'
#define MP4_BOX_MDIA 0x6D646961  // 'mdia'
#define MP4_BOX_MINF 0x6D696E66  // 'minf'
#define MP4_BOX_STBL 0x7374626C  // 'stbl'
#pragma pack(pop)

// MP4解码器状态定义
typedef enum {
    MP4_STATE_BOX_HEADER,       // 等待Box头 (8字节)
    MP4_STATE_BOX_EXTENDED,     // 等待扩展大小 (8字节，当size==1时)
    MP4_STATE_BOX_DATA,         // 处理Box数据
    MP4_STATE_COMPLETE,         // 解析完成
    MP4_STATE_ERROR             // 错误状态
} MP4DecoderState;

// MP4解码器私有数据
typedef struct {
    char protocol[16];               // 协议名称
    size_t total_bytes;              // 已处理总字节数
    uint8_t* buffer;                 // 缓冲区
    size_t buffer_size;              // 缓冲区大小
    size_t buffer_capacity;          // 缓冲区容量

    // 状态机状态
    MP4DecoderState state;           // 当前解码状态
    size_t bytes_needed;             // 当前状态需要的字节数
    size_t data_received;            // 当前状态已接收的字节数

    // 当前Box信息
    uint32_t current_box_size;       // 当前Box大小（32位）
    uint64_t current_box_size_64;    // 当前Box大小（64位，当size==1时）
    uint32_t current_box_type;       // 当前Box类型
    size_t current_box_data_size;    // 当前Box数据大小
    size_t box_data_received;        // 当前Box已接收的数据字节数
    uint8_t box_header_buffer[16];   // Box头缓冲区（最多16字节）

    // 解析状态
    uint32_t box_count;              // 已解析的box数量
    bool found_ftyp;                 // 是否找到ftyp box
    bool found_moov;                 // 是否找到moov box
    bool found_mdat;                 // 是否找到mdat box
    bool parsed_moov;                // 是否已解析moov box

    // 文件级元数据
    char major_brand[5];             // 主要品牌（如'mp42', 'isom'等），以null结尾
    uint32_t minor_version;          // 次要版本
    uint32_t timescale;              // 时间尺度（每秒刻度数）
    uint64_t duration;               // 总时长（刻度数）
    uint64_t duration_ms;            // 总时长（毫秒）

    // 视频流信息（第一个视频轨道）
    bool has_video;                  // 是否包含视频
    uint32_t video_track_id;         // 视频轨道ID
    uint32_t video_width;            // 视频宽度（像素）
    uint32_t video_height;           // 视频高度（像素）
    uint32_t video_frame_rate_num;   // 帧率分子
    uint32_t video_frame_rate_den;   // 帧率分母
    uint32_t video_total_frames;     // 总帧数
    char video_codec[5];             // 视频编解码器FourCC，以null结尾

    // 音频流信息（第一个音频轨道）
    bool has_audio;                  // 是否包含音频
    uint32_t audio_track_id;         // 音频轨道ID
    uint32_t audio_sample_rate;      // 音频采样率（Hz）
    uint16_t audio_channels;         // 音频声道数
    uint16_t audio_bits_per_sample;  // 音频每采样位数
    char audio_codec[5];             // 音频编解码器FourCC，以null结尾

    // 轨道计数
    uint32_t track_count;            // 总轨道数
    uint32_t video_track_count;      // 视频轨道数
    uint32_t audio_track_count;      // 音频轨道数
    uint32_t other_track_count;      // 其他轨道数

    // 文件大小和位置信息
    uint64_t file_size;              // 文件大小（如果知道）
    uint64_t moov_position;          // moov box位置
    uint64_t mdat_position;          // mdat box位置

    // 解析统计
    uint32_t parse_errors;           // 解析错误数
    bool parsing_complete;           // 解析是否完成
} MP4DecoderData;

// 状态处理函数类型
typedef bool (*MP4StateHandler)(MP4DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 状态机条目
typedef struct {
    MP4DecoderState state;
    MP4StateHandler handler;
} MP4StateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif // DECODER_MP4_H
