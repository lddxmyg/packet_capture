#ifndef DECODE_M4A_H
#define DECODE_M4A_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// M4A解码器创建函数
Decoder* m4a_decoder_create(void);

// MP4原子（Atom）通用头结构 (8或16字节)
#pragma pack(push, 1)
typedef struct {
    uint32_t size;            // 原子大小（包括头，大端序）
    uint32_t type;            // 原子类型（4字符，如'ftyp', 'moov'）
} MP4AtomHeader;

// 扩展大小格式（当size==1时，使用64位大小）
typedef struct {
    uint32_t size;            // 必须为1
    uint32_t type;
    uint64_t large_size;      // 64位原子大小
} MP4AtomHeaderLarge;

// ftyp原子（文件类型）
typedef struct {
    MP4AtomHeader header;     // size, 'ftyp'
    uint32_t major_brand;     // 主要品牌（如'M4A '）
    uint32_t minor_version;   // 次要版本
    uint32_t compatible_brands[4]; // 兼容品牌列表（可变长度，这里定义4个）
} MP4FtypAtom;

// mvhd原子（电影头）
typedef struct {
    MP4AtomHeader header;     // size, 'mvhd'
    uint8_t version;          // 版本 (0或1)
    uint8_t flags[3];         // 标志
    uint32_t creation_time;   // 创建时间（秒 since 1904）
    uint32_t modification_time;
    uint32_t timescale;       // 时间刻度（每秒刻度数）
    uint32_t duration;        // 时长（刻度数）
    uint32_t rate;            // 播放速率（固定点16.16）
    uint16_t volume;          // 音量（固定点8.8）
    uint8_t reserved[10];
    uint32_t matrix[9];       // 变换矩阵
    uint32_t preview_time;
    uint32_t preview_duration;
    uint32_t poster_time;
    uint32_t selection_time;
    uint32_t selection_duration;
    uint32_t current_time;
    uint32_t next_track_id;
} MP4MvhdAtom;

// tkhd原子（轨道头）
typedef struct {
    MP4AtomHeader header;     // size, 'tkhd'
    uint8_t version;
    uint8_t flags[3];
    uint32_t creation_time;
    uint32_t modification_time;
    uint32_t track_id;
    uint32_t reserved1;
    uint32_t duration;
    uint32_t reserved2[2];
    uint16_t layer;
    uint16_t alternate_group;
    uint16_t volume;
    uint16_t reserved3;
    uint32_t matrix[9];
    uint32_t width;           // 宽度（固定点16.16）
    uint32_t height;          // 高度（固定点16.16）
} MP4TkhdAtom;

// mdhd原子（媒体头）
typedef struct {
    MP4AtomHeader header;     // size, 'mdhd'
    uint8_t version;
    uint8_t flags[3];
    uint32_t creation_time;
    uint32_t modification_time;
    uint32_t timescale;       // 媒体时间刻度
    uint32_t duration;        // 媒体时长
    uint16_t language;        // ISO-639-2/T语言代码
    uint16_t quality;         // 回放质量
} MP4MdhdAtom;

// hdlr原子（处理程序）
typedef struct {
    MP4AtomHeader header;     // size, 'hdlr'
    uint8_t version;
    uint8_t flags[3];
    uint32_t component_type;  // 组件类型（通常为'mhlr'）
    uint32_t component_subtype; // 组件子类型（'soun'表示音频，'vide'表示视频）
    uint32_t component_manufacturer;
    uint32_t component_flags;
    uint32_t component_flags_mask;
    char component_name[32];  // 以null结尾的名称
} MP4HdlrAtom;

// stsd原子（样本描述）
typedef struct {
    MP4AtomHeader header;     // size, 'stsd'
    uint8_t version;
    uint8_t flags[3];
    uint32_t entry_count;     // 样本描述条目数
} MP4StsdAtom;

// MP4音频样本描述 (音频格式)
typedef struct {
    uint32_t size;            // 此结构大小
    uint32_t data_format;     // 数据格式（如'mp4a'）
    uint8_t reserved[6];
    uint16_t data_reference_index;
    uint16_t version;         // 版本
    uint16_t revision;
    uint32_t vendor;
    uint16_t channel_count;   // 声道数
    uint16_t sample_size;     // 样本大小（位）
    uint32_t compression_id;
    uint32_t packet_size;
    uint32_t sample_rate;     // 采样率（固定点16.16）
} MP4AudioSampleEntry;

// ES描述符（Elementary Stream Descriptor）结构
typedef struct {
    uint8_t tag;              // 标签（如0x03表示ES_DescrTag）
    uint8_t length;           // 长度（可变长度编码）
    uint16_t es_id;           // ES_ID
    uint8_t stream_priority;  // 流优先级
    // 解码配置描述符等可变字段
} MP4ESDescriptor;

// M4A文件信息
typedef struct {
    uint32_t duration_ms;     // 时长（毫秒）
    uint32_t timescale;       // 时间刻度
    uint32_t sample_rate;     // 采样率（Hz）
    uint16_t channel_count;   // 声道数
    uint16_t sample_size;     // 样本大小（位）
    uint32_t bitrate;         // 位率（bps）
    uint32_t sample_count;    // 总样本数
    char codec[16];           // 编解码器（如'AAC'）
    char brand[8];            // 主要品牌（如'M4A '）
} M4AFileInfo;

#pragma pack(pop)

// M4A解码器私有数据
typedef struct {
    char protocol[16];        // 协议名称
    size_t total_bytes;       // 已处理总字节数
    uint8_t* buffer;          // 缓冲区
    size_t buffer_size;       // 缓冲区大小
    size_t buffer_capacity;   // 缓冲区容量

    // 解析状态
    enum {
        M4A_STATE_ATOM_SEARCH,    // 搜索原子
        M4A_STATE_FTYP_ATOM,      // 解析ftyp原子
        M4A_STATE_MOOV_ATOM,      // 解析moov原子
        M4A_STATE_MVHD_ATOM,      // 解析mvhd原子
        M4A_STATE_TRAK_ATOM,      // 解析trak原子
        M4A_STATE_MDIA_ATOM,      // 解析mdia原子
        M4A_STATE_MINF_ATOM,      // 解析minf原子
        M4A_STATE_STBL_ATOM,      // 解析stbl原子
        M4A_STATE_AUDIO_DATA      // 解析音频数据
    } state;

    size_t bytes_needed;      // 当前状态需要的字节数
    size_t data_received;     // 当前原子已接收的数据字节数
    uint32_t current_atom_size; // 当前正在解析的原子大小
    uint32_t current_atom_type; // 当前正在解析的原子类型

    // 原子数据存储
    MP4FtypAtom ftyp_atom;
    MP4MvhdAtom mvhd_atom;
    MP4TkhdAtom tkhd_atom;
    MP4MdhdAtom mdhd_atom;
    MP4HdlrAtom hdlr_atom;
    MP4StsdAtom stsd_atom;
    MP4AudioSampleEntry audio_sample_entry;

    // 文件信息
    M4AFileInfo file_info;

    // 统计信息
    uint32_t atom_count;      // 已解析原子数
    uint32_t valid_atoms;     // 有效原子数
    uint32_t parse_errors;    // 解析错误数

    // 音频参数
    uint32_t timescale;       // 媒体时间刻度
    uint32_t duration_ticks;  // 时长（刻度数）
    uint32_t sample_rate;     // 采样率（Hz）
    uint16_t channels;        // 声道数
    uint16_t sample_size;     // 样本大小（位）
    uint32_t bitrate;         // 位率（bps）

    // 音频数据位置
    size_t mdat_offset;       // mdat原子偏移（音频数据开始）
    size_t mdat_size;         // mdat原子大小
    size_t audio_data_offset; // 音频数据在mdat中的偏移
} M4ADecoderData;

// MP4原子类型常量
#define MP4_ATOM_FTYP 0x66747970  // 'ftyp'
#define MP4_ATOM_MOOV 0x6D6F6F76  // 'moov'
#define MP4_ATOM_MVHD 0x6D766864  // 'mvhd'
#define MP4_ATOM_TRAK 0x7472616B  // 'trak'
#define MP4_ATOM_TKHD 0x746B6864  // 'tkhd'
#define MP4_ATOM_MDIA 0x6D646961  // 'mdia'
#define MP4_ATOM_MDHD 0x6D646864  // 'mdhd'
#define MP4_ATOM_HDLR 0x68646C72  // 'hdlr'
#define MP4_ATOM_MINF 0x6D696E66  // 'minf'
#define MP4_ATOM_STBL 0x7374626C  // 'stbl'
#define MP4_ATOM_STSD 0x73747364  // 'stsd'
#define MP4_ATOM_MP4A 0x6D703461  // 'mp4a' (AAC音频)
#define MP4_ATOM_MDAT 0x6D646174  // 'mdat' (媒体数据)

// 处理程序子类型常量
#define MP4_HANDLER_SOUND 0x736F756E  // 'soun' (音频)
#define MP4_HANDLER_VIDEO 0x76696465  // 'vide' (视频)

#ifdef __cplusplus
}
#endif

#endif // DECODER_M4A_H
