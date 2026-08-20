#ifndef DECODE_TIFF_H
#define DECODE_TIFF_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// TIFF解码器创建函数
Decoder* tiff_decoder_create(void);

// TIFF字节顺序常量
#define TIFF_BYTE_ORDER_LITTLE_ENDIAN 0x4949  // 'II'
#define TIFF_BYTE_ORDER_BIG_ENDIAN    0x4D4D  // 'MM'
#define TIFF_MAGIC_NUMBER             42

// TIFF数据类型常量
#define TIFF_DATA_TYPE_BYTE       1   // 8位无符号整数
#define TIFF_DATA_TYPE_ASCII      2   // ASCII字符串，以NULL结尾
#define TIFF_DATA_TYPE_SHORT      3   // 16位无符号整数
#define TIFF_DATA_TYPE_LONG       4   // 32位无符号整数
#define TIFF_DATA_TYPE_RATIONAL   5   // 两个LONG：分子/分母
#define TIFF_DATA_TYPE_SBYTE      6   // 8位有符号整数
#define TIFF_DATA_TYPE_UNDEFINED  7   // 8位未定义数据
#define TIFF_DATA_TYPE_SSHORT     8   // 16位有符号整数
#define TIFF_DATA_TYPE_SLONG      9   // 32位有符号整数
#define TIFF_DATA_TYPE_SRATIONAL  10  // 两个SLONG：分子/分母
#define TIFF_DATA_TYPE_FLOAT      11  // 4字节IEEE浮点数
#define TIFF_DATA_TYPE_DOUBLE     12  // 8字节IEEE浮点数

// 常用TIFF标签ID
#define TIFF_TAG_IMAGE_WIDTH               256
#define TIFF_TAG_IMAGE_LENGTH              257
#define TIFF_TAG_BITS_PER_SAMPLE           258
#define TIFF_TAG_COMPRESSION               259
#define TIFF_TAG_PHOTOMETRIC_INTERPRETATION 262
#define TIFF_TAG_STRIP_OFFSETS             273
#define TIFF_TAG_SAMPLES_PER_PIXEL         277
#define TIFF_TAG_ROWS_PER_STRIP            278
#define TIFF_TAG_STRIP_BYTE_COUNTS         279
#define TIFF_TAG_X_RESOLUTION              282
#define TIFF_TAG_Y_RESOLUTION              283
#define TIFF_TAG_RESOLUTION_UNIT           296
#define TIFF_TAG_SOFTWARE                  305
#define TIFF_TAG_DATE_TIME                 306
#define TIFF_TAG_ARTIST                    315
#define TIFF_TAG_HOST_COMPUTER             316
#define TIFF_TAG_MAKE                      271
#define TIFF_TAG_MODEL                     272
#define TIFF_TAG_IMAGE_DESCRIPTION         270

// 压缩类型
#define TIFF_COMPRESSION_NONE              1
#define TIFF_COMPRESSION_CCITT_RLE         2
#define TIFF_COMPRESSION_CCITT_T4          3
#define TIFF_COMPRESSION_CCITT_T6          4
#define TIFF_COMPRESSION_LZW               5
#define TIFF_COMPRESSION_JPEG              6
#define TIFF_COMPRESSION_PACKBITS          32773

// 光度解释
#define TIFF_PHOTOMETRIC_WHITE_IS_ZERO     0
#define TIFF_PHOTOMETRIC_BLACK_IS_ZERO     1
#define TIFF_PHOTOMETRIC_RGB               2
#define TIFF_PHOTOMETRIC_PALETTE           3
#define TIFF_PHOTOMETRIC_MASK              4
#define TIFF_PHOTOMETRIC_SEPARATED         5
#define TIFF_PHOTOMETRIC_YCBCR             6
#define TIFF_PHOTOMETRIC_CIELAB            8

// 分辨率单位
#define TIFF_RESUNIT_NONE                  1
#define TIFF_RESUNIT_INCH                  2
#define TIFF_RESUNIT_CENTIMETER            3

#pragma pack(push, 1)

// TIFF文件头 (8字节)
typedef struct {
    uint16_t byte_order;     // 字节顺序: 'II' (小端) 或 'MM' (大端)
    uint16_t magic;          // 魔数: 42
    uint32_t ifd_offset;     // 第一个IFD的偏移量
} TiffHeader;

// IFD条目 (12字节)
typedef struct {
    uint16_t tag;           // 标签ID
    uint16_t type;          // 数据类型
    uint32_t count;         // 数据数量
    uint32_t value_offset;  // 数据值或偏移量
} TiffIfdEntry;

// IFD结构
typedef struct {
    uint16_t entry_count;           // 条目数量
    TiffIfdEntry* entries;          // 条目数组
    uint32_t next_ifd_offset;       // 下一个IFD偏移量 (0表示结束)
} TiffIfd;

// 有理数类型 (用于分辨率等)
typedef struct {
    uint32_t numerator;     // 分子
    uint32_t denominator;   // 分母
} TiffRational;

#pragma pack(pop)

// TIFF解码器私有数据
typedef struct {
    char protocol[16];              // 协议名称

    // TIFF头部信息
    TiffHeader header;              // TIFF头部
    uint8_t is_little_endian;       // 是否为小端字节序

    // 图像元数据
    uint32_t width;                 // 图像宽度
    uint32_t height;                // 图像高度
    uint16_t bits_per_sample;       // 每个样本的位数 (通常为8)
    uint16_t samples_per_pixel;     // 每像素样本数 (1=灰度, 3=RGB, 4=RGBA)
    uint16_t compression;           // 压缩类型
    uint16_t photometric;           // 光度解释
    uint32_t rows_per_strip;        // 每条行数
    uint32_t* strip_offsets;        // 条带偏移数组
    uint32_t* strip_byte_counts;    // 条带字节计数数组
    uint32_t strip_count;           // 条带数量
    TiffRational x_resolution;      // X方向分辨率
    TiffRational y_resolution;      // Y方向分辨率
    uint16_t resolution_unit;       // 分辨率单位

    // 文本元数据
    char* image_description;        // 图像描述
    char* software;                 // 软件信息
    char* date_time;                // 日期时间
    char* artist;                   // 作者
    char* host_computer;            // 主机计算机
    char* make;                     // 制造商
    char* model;                    // 型号

    // 解析状态
    uint8_t header_parsed;          // 头部是否已解析
    uint8_t ifd_parsed;             // IFD是否已解析
    uint8_t metadata_updated;       // 元数据是否已更新
    uint32_t current_ifd_offset;    // 当前IFD偏移量

    // 流式处理状态
    size_t total_bytes;             // 已处理总字节数
    uint8_t* buffer;                // 缓冲区
    size_t buffer_size;             // 缓冲区大小
    size_t buffer_capacity;         // 缓冲区容量

    // 统计信息
    uint32_t ifd_count;             // 处理的IFD数量
    uint32_t tag_count;             // 处理的标签数量
    uint32_t errors;                // 错误数量
} TIFFDecoderData;

#ifdef __cplusplus
}
#endif

#endif // DECODE_TIFF_H