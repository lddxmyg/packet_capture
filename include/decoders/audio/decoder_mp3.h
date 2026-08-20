#ifndef DECODE_MP3_H
#define DECODE_MP3_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// MP3解码器创建函数
Decoder* mp3_decoder_create(void);

// MP3帧头结构 (4字节)
#pragma pack(push, 1)
typedef struct {
    // 字节1
    uint8_t sync1 : 8;        // 同步字第一部分 (0xFF)

    // 字节2
    uint8_t sync2 : 3;        // 同步字第二部分 (0x7)
    uint8_t version : 2;      // MPEG版本: 00=2.5, 01=保留, 10=2, 11=1
    uint8_t layer : 2;        // 层: 00=保留, 01=III, 10=II, 11=I
    uint8_t protection : 1;   // 保护位: 0=CRC保护, 1=无CRC

    // 字节3
    uint8_t bitrate_index : 4; // 位率索引
    uint8_t sampling_freq : 2; // 采样率索引
    uint8_t padding : 1;       // 填充位
    uint8_t private_bit : 1;   // 私有位

    // 字节4
    uint8_t channel_mode : 2;  // 声道模式: 00=立体声, 01=联合立体声, 10=双声道, 11=单声道
    uint8_t mode_extension : 2; // 模式扩展 (仅联合立体声)
    uint8_t copyright : 1;     // 版权位
    uint8_t original : 1;      // 原版位
    uint8_t emphasis : 2;      // 加重模式: 00=无, 01=50/15ms, 10=保留, 11=CCIT J.17
} MP3FrameHeader;

// MP3帧信息
typedef struct {
    MP3FrameHeader header;     // 帧头
    uint32_t frame_size;       // 帧大小 (字节)
    uint32_t samples_per_frame; // 每帧样本数
    uint32_t bitrate;          // 位率 (bps)
    uint32_t sampling_rate;    // 采样率 (Hz)
    uint32_t duration_ms;      // 帧时长 (毫秒)
} MP3FrameInfo;

// ID3v2头结构 (10字节)
typedef struct {
    char identifier[3];      // "ID3"
    uint8_t version_major;   // 主版本号 (如2、3、4)
    uint8_t version_minor;   // 次版本号
    uint8_t flags;           // 标志位
    uint32_t size;           // 标签大小 (不包括头的10字节，同步安全编码)
} ID3v2Header;

// ID3v2帧头 (至少10字节)
typedef struct {
    char frame_id[4];        // 帧ID (如"TIT2", "TPE1")
    uint32_t size;           // 帧大小 (不包括帧头，同步安全编码)
    uint16_t flags;          // 标志位
} ID3v2FrameHeader;

// ID3v1标签结构 (128字节)
typedef struct {
    char identifier[3];      // "TAG"
    char title[30];          // 标题
    char artist[30];         // 艺术家
    char album[30];          // 专辑
    char year[4];            // 年份
    char comment[30];        // 注释
    uint8_t genre;           // 流派
} ID3v1Tag;

// ID3v1.1扩展 (注释最后两个字节为0，跟踪号在注释[28])
typedef struct {
    ID3v1Tag base;
    uint8_t zero_byte;       // 注释[28] (应为0)
    uint8_t track_number;    // 注释[29] (音轨号)
} ID3v1_1Tag;

// Xing/Info头结构 (可变大小)
typedef struct {
    char header[4];          // "Xing" 或 "Info"
    uint32_t flags;          // 标志位
    uint32_t frames;         // 总帧数
    uint32_t bytes;          // 总字节数
    uint32_t toc[100];       // TOC表 (可选)
    uint32_t quality;        // 质量指示器 (可选)
} XingHeader;

// VBRI头结构 (Xing的替代，用于Fraunhofer编码器)
typedef struct {
    char header[4];          // "VBRI"
    uint16_t version;        // 版本
    uint16_t delay;          // 延迟
    uint16_t quality;        // 质量
    uint32_t bytes;          // 总字节数
    uint32_t frames;         // 总帧数
} VBRIHeader;

// LAME头扩展 (位于Xing头后)
typedef struct {
    char encoder[9];         // 编码器字符串 "LAME" 或其它
    uint8_t version[5];      // 版本信息
    uint8_t revision;        // 修订号
    uint8_t vbr_method;      // VBR方法
    uint8_t lowpass_filter;  // 低通滤波器值
} LAMEHeader;

// MP3文件信息
typedef struct {
    uint32_t total_frames;     // 总帧数
    uint32_t total_samples;    // 总样本数
    uint32_t total_duration_ms; // 总时长 (毫秒)
    uint32_t audio_size;       // 音频数据大小 (字节)
    uint32_t tag_size;         // ID3标签大小 (字节)
    char version[16];          // MPEG版本字符串
    char layer[16];            // 层描述
    char channel_mode_str[32]; // 声道模式字符串
} MP3FileInfo;
#pragma pack(pop)

// MP3解码器私有数据
typedef struct {
    char protocol[16];        // 协议名称
    size_t total_bytes;       // 已处理总字节数
    uint8_t* buffer;          // 缓冲区
    size_t buffer_size;       // 缓冲区大小
    size_t buffer_capacity;   // 缓冲区容量

    // 解析状态
    enum {
        MP3_STATE_SYNC_SEARCH,    // 搜索同步字
        MP3_STATE_FRAME_HEADER,   // 解析帧头
        MP3_STATE_FRAME_DATA,     // 解析帧数据
        MP3_STATE_ID3_TAG,        // 解析ID3标签
        MP3_STATE_XING_HEADER     // 解析Xing头
    } state;

    size_t bytes_needed;      // 当前状态需要的字节数
    size_t data_received;     // 当前帧/标签已接收的数据字节数
    MP3FrameHeader current_frame; // 当前正在解析的帧头

    // 元数据
    MP3FrameInfo frame_info;  // 当前帧信息
    MP3FileInfo file_info;    // 文件信息

    // 统计信息
    uint32_t frame_count;     // 已解析帧数
    uint32_t valid_frames;    // 有效帧数
    uint32_t sync_errors;     // 同步错误数
    uint32_t crc_errors;      // CRC错误数

    // 音频参数
    uint32_t bitrate;         // 平均位率 (bps)
    uint32_t sampling_rate;   // 采样率 (Hz)
    uint32_t channels;        // 声道数
    uint32_t duration_ms;     // 估算时长 (毫秒)

    // ID3标签信息
    struct {
        // ID3v1信息
        char title[31];      // 包括null终止符
        char artist[31];
        char album[31];
        char year[5];
        char comment[31];
        uint8_t genre;
        uint8_t track;       // 音轨号 (ID3v1.1)
        uint8_t has_id3v1;   // 是否有ID3v1标签

        // ID3v2信息
        uint8_t has_id3v2;   // 是否有ID3v2标签
        uint8_t id3v2_version_major;
        uint8_t id3v2_version_minor;
        uint32_t id3v2_size; // ID3v2标签大小 (不包括头)
        char id3v2_title[256];
        char id3v2_artist[256];
        char id3v2_album[256];
        char id3v2_year[5];
        char id3v2_genre[64];
        char id3v2_comment[256];
        char id3v2_composer[256];
        char id3v2_encoder[64];
    } id3_tag;

    // Xing/VBRI头信息
    struct {
        uint8_t has_xing;    // 是否有Xing/Info头
        uint8_t has_vbri;    // 是否有VBRI头
        uint8_t has_lame;    // 是否有LAME头
        XingHeader xing;
        VBRIHeader vbri;
        LAMEHeader lame;
        uint32_t total_frames; // 从Xing/VBRI头读取的总帧数
        uint32_t total_bytes;  // 从Xing/VBRI头读取的总字节数
        uint8_t vbr_method;   // VBR方法
        uint8_t quality;      // 质量指示器
    } xing_info;

    // 当前解析位置
    size_t current_frame_offset; // 当前帧在文件中的偏移
    size_t audio_data_offset;    // 音频数据开始位置 (跳过所有标签和头)
} MP3DecoderData;

// MP3常量定义
#define MP3_SYNC_WORD 0xFFF
#define MP3_SYNC_MASK 0xFFE0

// MPEG版本常量
#define MP3_VERSION_2_5 0
#define MP3_VERSION_RESERVED 1
#define MP3_VERSION_2 2
#define MP3_VERSION_1 3

// 层常量
#define MP3_LAYER_RESERVED 0
#define MP3_LAYER_III 1
#define MP3_LAYER_II 2
#define MP3_LAYER_I 3

// 声道模式常量
#define MP3_MODE_STEREO 0
#define MP3_MODE_JOINT_STEREO 1
#define MP3_MODE_DUAL_CHANNEL 2
#define MP3_MODE_MONO 3

// 位率表 (kbps) [版本][layer][index]
extern const uint16_t mp3_bitrate_table[4][4][16];

// 采样率表 (Hz) [版本][index]
extern const uint16_t mp3_sampling_rate_table[4][4];

// 每帧样本数表 [version][layer]
extern const uint16_t mp3_samples_per_frame_table[4][4];

// ID3标签常量
#define ID3_TAG_FLAG_UNSYNCHRONISATION 0x80
#define ID3_TAG_FLAG_EXTENDED_HEADER 0x40
#define ID3_TAG_FLAG_EXPERIMENTAL 0x20
#define ID3_TAG_FLAG_FOOTER 0x10

#ifdef __cplusplus
}
#endif

#endif // DECODER_MP3_H
