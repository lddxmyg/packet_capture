#ifndef DECODER_PNG_H
#define DECODER_PNG_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// PNG解码器创建函数
Decoder* png_decoder_create(void);

// PNG签名
#define PNG_SIGNATURE_SIZE 8
static const uint8_t PNG_SIGNATURE[PNG_SIGNATURE_SIZE] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A
};

// PNG块类型定义
#define PNG_CHUNK_IHDR "IHDR"  // 图像头
#define PNG_CHUNK_PLTE "PLTE"  // 调色板
#define PNG_CHUNK_IDAT "IDAT"  // 图像数据
#define PNG_CHUNK_IEND "IEND"  // 图像结束
#define PNG_CHUNK_tRNS "tRNS"  // 透明度
#define PNG_CHUNK_pHYs "pHYs"  // 物理尺寸
#define PNG_CHUNK_tEXt "tEXt"  // 文本数据
#define PNG_CHUNK_iTXt "iTXt"  // 国际文本
#define PNG_CHUNK_zTXt "zTXt"  // 压缩文本
#define PNG_CHUNK_bKGD "bKGD"  // 背景色
#define PNG_CHUNK_cHRM "cHRM"  // 主色度
#define PNG_CHUNK_gAMA "gAMA"  // 伽马值
#define PNG_CHUNK_sRGB "sRGB"  // sRGB色彩空间
#define PNG_CHUNK_iCCP "iCCP"  // ICC色彩配置文件

// PNG颜色类型定义
#define PNG_COLOR_TYPE_GRAY       0
#define PNG_COLOR_TYPE_RGB        2
#define PNG_COLOR_TYPE_PALETTE    3
#define PNG_COLOR_TYPE_GRAY_ALPHA 4
#define PNG_COLOR_TYPE_RGB_ALPHA  6

// PNG块结构
#pragma pack(push, 1)

// PNG块头
typedef struct {
    uint32_t length;          // 数据长度 (大端字节序)
    uint8_t type[4];          // 块类型 (4个ASCII字符)
} PngChunkHeader;

// IHDR块 (图像头)
typedef struct {
    uint32_t width;           // 图像宽度 (大端)
    uint32_t height;          // 图像高度 (大端)
    uint8_t bit_depth;        // 位深度 (1,2,4,8,16)
    uint8_t color_type;       // 颜色类型
    uint8_t compression;      // 压缩方法 (0=deflate)
    uint8_t filter;           // 滤波方法 (0=自适应)
    uint8_t interlace;        // 隔行扫描方法 (0=无, 1=Adam7)
} PngIhdrChunk;

// PLTE块条目 (调色板)
typedef struct {
    uint8_t red;
    uint8_t green;
    uint8_t blue;
} PngPaletteEntry;

// tRNS块 (透明度)
typedef struct {
    // 对于灰度图像
    uint16_t gray;
    // 对于RGB图像
    uint16_t red;
    uint16_t green;
    uint16_t blue;
    // 对于调色板图像，后面跟着alpha值数组
} PngTrnsChunk;

// pHYs块 (物理像素尺寸)
typedef struct {
    uint32_t x_pixels_per_unit;  // X方向像素/单位 (大端)
    uint32_t y_pixels_per_unit;  // Y方向像素/单位 (大端)
    uint8_t unit;                // 单位 (0=未知, 1=米)
} PngPhysChunk;

// gAMA块 (伽马值)
typedef struct {
    uint32_t gamma;             // 伽马值 * 100000 (大端)
} PngGamaChunk;

// cHRM块 (主色度)
typedef struct {
    uint32_t white_point_x;     // 白点X * 100000 (大端)
    uint32_t white_point_y;     // 白点Y * 100000 (大端)
    uint32_t red_x;             // 红色X * 100000 (大端)
    uint32_t red_y;             // 红色Y * 100000 (大端)
    uint32_t green_x;           // 绿色X * 100000 (大端)
    uint32_t green_y;           // 绿色Y * 100000 (大端)
    uint32_t blue_x;            // 蓝色X * 100000 (大端)
    uint32_t blue_y;            // 蓝色Y * 100000 (大端)
} PngChrmChunk;

// sRGB块 (标准RGB色彩空间)
typedef struct {
    uint8_t rendering_intent;   // 渲染意图 (0=感知, 1=相对比色, 2=饱和度, 3=绝对比色)
} PngSrgbChunk;

// tEXt块 (文本数据)
typedef struct {
    // 关键字 (1-79字节) + 空字符 + 文本数据
    uint8_t dummy;  // 占位成员，C语言不允许空结构体
} PngTextChunk;

// iCCP块 (ICC配置文件)
typedef struct {
    // 配置文件名称 + 空字符 + 压缩方法 + 压缩数据
    uint8_t dummy;  // 占位成员，C语言不允许空结构体
} PngIccpChunk;

#pragma pack(pop)

// PNG解码器私有数据
typedef struct {
    char protocol[16];        // 协议名称

    // PNG签名
    uint8_t signature[PNG_SIGNATURE_SIZE];

    // 块信息
    PngIhdrChunk ihdr;        // IHDR块数据
    PngPhysChunk phys;        // pHYs块数据
    PngGamaChunk gama;        // gAMA块数据
    PngChrmChunk chrm;        // cHRM块数据
    PngSrgbChunk srgb;        // sRGB块数据

    // 图像参数
    uint32_t width;           // 图像宽度
    uint32_t height;          // 图像高度
    uint8_t bit_depth;        // 位深度
    uint8_t color_type;       // 颜色类型
    uint8_t compression;      // 压缩方法
    uint8_t filter;           // 滤波方法
    uint8_t interlace;        // 隔行扫描
    uint8_t has_alpha;        // 是否有alpha通道
    uint8_t is_indexed;       // 是否是索引颜色

    // 调色板
    PngPaletteEntry palette[256]; // 调色板
    uint8_t palette_size;     // 调色板大小

    // 流式处理状态
    size_t total_bytes;       // 已处理总字节数
    uint8_t* buffer;          // 缓冲区
    size_t buffer_size;       // 缓冲区大小
    size_t buffer_capacity;   // 缓冲区容量
    uint32_t chunk_count;     // 处理的块数量
    uint32_t idat_count;      // IDAT块数量
    uint32_t total_idat_size; // IDAT数据总大小

    // 解码状态
    uint8_t seen_ihdr;        // 是否看到IHDR
    uint8_t seen_iend;        // 是否看到IEND
    uint8_t in_idat;          // 是否在IDAT数据中

    // 统计信息
    uint32_t crc_errors;      // CRC错误数
} PngDecoderData;

#ifdef __cplusplus
}
#endif

#endif // DECODER_PNG_H
