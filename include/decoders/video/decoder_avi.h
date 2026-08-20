#ifndef DECODER_AVI_H
#define DECODER_AVI_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// AVI解码器创建函数
Decoder* avi_decoder_create(void);

// AVI RIFF块头结构 (8字节)
#pragma pack(push, 1)
typedef struct {
    char chunk_id[4];        // 块ID: "RIFF", "LIST", "avih", "strh", "strf", "idx1"等
    uint32_t chunk_size;     // 块大小 (不包括chunk_id和chunk_size)
} AVIChunkHeader;

// AVI主文件头结构 (12字节)
typedef struct {
    char riff_id[4];         // "RIFF"
    uint32_t file_size;      // 文件大小-8
    char avi_id[4];          // "AVI "
} AVIRIFFHeader;

// AVI列表头结构 (12字节)
typedef struct {
    char list_id[4];         // "LIST"
    uint32_t list_size;      // 列表大小
    char list_type[4];       // 列表类型: "hdrl", "movi", "info"等
} AVIListHeader;

// AVI主文件头结构 (56字节)
typedef struct {
    uint32_t microsec_per_frame;    // 每帧微秒数
    uint32_t max_bytes_per_sec;     // 最大数据传输率
    uint32_t padding_granularity;   // 对齐粒度
    uint32_t flags;                 // AVI文件标志
    uint32_t total_frames;          // 总帧数
    uint32_t initial_frames;        // 初始帧数（用于交错格式）
    uint32_t streams;               // 流数量
    uint32_t suggested_buffer_size; // 建议缓冲区大小
    uint32_t width;                 // 视频宽度（像素）
    uint32_t height;                // 视频高度（像素）
    uint32_t reserved[4];           // 保留字段
} AVIMainHeader;

// AVI流头结构 (56字节)
typedef struct {
    char stream_type[4];            // 流类型: "vids", "auds", "txts"
    char codec[4];                  // 编解码器FourCC
    uint32_t flags;                 // 流标志
    uint16_t priority;              // 流优先级
    uint16_t language;              // 语言标识
    uint32_t initial_frames;        // 初始帧数
    uint32_t scale;                 // 时间尺度
    uint32_t rate;                  // 采样率/帧率 (rate/scale = 采样/秒)
    uint32_t start;                 // 流开始时间
    uint32_t length;                // 流长度（以scale为单位）
    uint32_t suggested_buffer_size; // 建议缓冲区大小
    uint32_t quality;               // 质量因子
    uint32_t sample_size;           // 样本大小
    struct {
        int16_t left;
        int16_t top;
        int16_t right;
        int16_t bottom;
    } rect;                         // 视频显示矩形
} AVIStreamHeader;

// AVI位图信息头 (40字节) - 用于视频流
typedef struct {
    uint32_t size;                  // 结构大小 (至少40)
    int32_t width;                  // 图像宽度（像素）
    int32_t height;                 // 图像高度（像素）
    uint16_t planes;                // 颜色平面数 (必须为1)
    uint16_t bit_count;             // 每像素位数
    uint32_t compression;           // 压缩类型FourCC
    uint32_t size_image;            // 图像数据大小（字节）
    int32_t x_pels_per_meter;       // 水平分辨率（像素/米）
    int32_t y_pels_per_meter;       // 垂直分辨率（像素/米）
    uint32_t clr_used;              // 使用的颜色数
    uint32_t clr_important;         // 重要颜色数
} AVIBitmapInfoHeader;

// AVI音频格式结构 (18+字节) - 用于音频流
typedef struct {
    uint16_t format_tag;            // 音频格式代码
    uint16_t channels;              // 声道数
    uint32_t samples_per_sec;       // 采样率
    uint32_t avg_bytes_per_sec;     // 平均字节率
    uint16_t block_align;           // 块对齐
    uint16_t bits_per_sample;       // 每采样位数
    uint16_t cb_size;               // 额外信息大小（0 for PCM）
    // 注意：对于非PCM格式，后面可能有额外数据
} AVIAudioFormat;

// AVI索引条目结构 (16字节)
typedef struct {
    char chunk_id[4];               // 块ID ("##dc", "##wb", "##db"等)
    uint32_t flags;                 // 标志位
    uint32_t offset;                // 块偏移（相对'movi'列表）
    uint32_t size;                  // 块大小
} AVIIndexEntry;

#pragma pack(pop)

// AVI解码器私有数据
typedef struct {
    char protocol[16];              // 协议名称
    size_t total_bytes;             // 已处理总字节数
    uint8_t* buffer;                // 缓冲区
    size_t buffer_size;             // 缓冲区大小
    size_t buffer_capacity;         // 缓冲区容量

    // AVI格式特定字段
    AVIRIFFHeader riff_header;      // RIFF头
    uint32_t chunk_count;           // 已处理的块数量
    uint32_t list_count;            // 列表块数量

    // 元数据存储
    AVIMainHeader main_header;      // AVI主文件头
    AVIStreamHeader* stream_headers;// 流头数组（动态分配）
    uint32_t stream_count;          // 流数量

    // 视频流信息
    uint32_t video_stream_index;    // 视频流索引（第一个视频流）
    uint32_t width;                 // 视频宽度
    uint32_t height;                // 视频高度
    uint32_t frame_rate_num;        // 帧率分子
    uint32_t frame_rate_den;        // 帧率分母
    uint32_t total_frames;          // 总帧数
    uint32_t video_format_size;     // 视频格式数据大小
    uint8_t* video_format_data;     // 视频格式数据（BITMAPINFOHEADER等）

    // 音频流信息
    uint32_t audio_stream_index;    // 音频流索引（第一个音频流）
    uint32_t audio_sample_rate;     // 音频采样率
    uint16_t audio_channels;        // 音频声道数
    uint16_t audio_bits_per_sample; // 音频每采样位数
    uint32_t audio_format_size;     // 音频格式数据大小
    uint8_t* audio_format_data;     // 音频格式数据（WAVEFORMATEX等）

    // 索引管理
    AVIIndexEntry* index_entries;   // 索引条目数组
    uint32_t index_count;           // 索引条目数量
    uint32_t index_capacity;        // 索引数组容量

    // 当前解析状态
    enum {
        AVI_STATE_RIFF_HEADER,      // 等待RIFF头 (12字节)
        AVI_STATE_CHUNK_HEADER,     // 等待块头 (8字节)
        AVI_STATE_CHUNK_DATA,       // 等待块数据
        AVI_STATE_LIST_HEADER,      // 等待列表头 (12字节)
        AVI_STATE_LIST_DATA,        // 等待列表数据
        AVI_STATE_SUBCHUNK_HEADER   // 等待子块头（列表内的块）
    } state;

    // 列表类型识别
    enum {
        AVI_LIST_NONE,              // 不在列表中
        AVI_LIST_HDRL,              // 在hdrl列表中（头列表）
        AVI_LIST_MOVI,              // 在movi列表中（数据列表）
        AVI_LIST_INFO               // 在info列表中（信息列表）
    } current_list_type;

    size_t bytes_needed;            // 当前状态需要的字节数
    AVIChunkHeader current_chunk;   // 当前正在解析的块头
    AVIListHeader current_list;     // 当前正在解析的列表头
    size_t data_received;           // 当前块/列表已接收的数据字节数
    size_t list_remaining;          // 列表中剩余字节数
    uint32_t current_stream_index;  // 当前处理的流索引
} AVIDecoderData;

// AVI块类型常量
#define AVI_CHUNK_RIFF    "RIFF"
#define AVI_CHUNK_LIST    "LIST"
#define AVI_CHUNK_AVIH    "avih"
#define AVI_CHUNK_STRH    "strh"
#define AVI_CHUNK_STRF    "strf"
#define AVI_CHUNK_IDX1    "idx1"
#define AVI_CHUNK_STRN    "strn"
#define AVI_CHUNK_JUNK    "JUNK"

// AVI列表类型常量
#define AVI_LIST_HDRL_TYPE "hdrl"
#define AVI_LIST_MOVI_TYPE "movi"
#define AVI_LIST_INFO_TYPE "info"

// 流类型常量
#define AVI_STREAM_VIDEO   "vids"
#define AVI_STREAM_AUDIO   "auds"
#define AVI_STREAM_TEXT    "txts"

// 视频压缩类型常量
#define AVI_VIDEO_RAW      "DIB "
#define AVI_VIDEO_RLE8     "RLE8"
#define AVI_VIDEO_RLE4     "RLE4"
#define AVI_VIDEO_MJPG     "MJPG"
#define AVI_VIDEO_MP42     "MP42"
#define AVI_VIDEO_MP43     "MP43"
#define AVI_VIDEO_DIVX     "DIVX"
#define AVI_VIDEO_XVID     "XVID"
#define AVI_VIDEO_H264     "H264"

// 音频格式常量
#define AVI_AUDIO_PCM      0x0001  // PCM格式
#define AVI_AUDIO_MP3      0x0055  // MP3格式
#define AVI_AUDIO_AC3      0x2000  // AC3格式

// AVI文件标志
#define AVI_FLAG_HASINDEX       0x00000010  // 文件包含索引
#define AVI_FLAG_MUSTUSEINDEX   0x00000020  // 必须使用索引
#define AVI_FLAG_ISINTERLEAVED  0x00000100  // 文件是交错格式
#define AVI_FLAG_TRUSTCKTYPE    0x00000800  // 信任块类型
#define AVI_FLAG_WASCAPTUREFILE 0x00010000  // 是捕获文件

// 索引标志
#define AVI_INDEX_KEYFRAME      0x00000010  // 关键帧
#define AVI_INDEX_LIST          0x00000001  // LIST块的索引
#define AVI_INDEX_SUBCHUNK      0x00000000  // 普通数据块索引

#ifdef __cplusplus
}
#endif

#endif // DECODER_AVI_H
