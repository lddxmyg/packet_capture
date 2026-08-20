#ifndef DECODER_JPEG_H
#define DECODER_JPEG_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// JPEG解码器创建函数
Decoder* jpeg_decoder_create(void);

// JPEG标记定义
#define JPEG_MARKER_SOI   0xD8    // 图像开始
#define JPEG_MARKER_EOI   0xD9    // 图像结束
#define JPEG_MARKER_SOF0  0xC0    // 基线DCT
#define JPEG_MARKER_SOF1  0xC1    // 扩展顺序DCT
#define JPEG_MARKER_SOF2  0xC2    // 渐进DCT
#define JPEG_MARKER_SOF3  0xC3    // 无损
#define JPEG_MARKER_DHT   0xC4    // 霍夫曼表定义
#define JPEG_MARKER_SOS   0xDA    // 扫描开始
#define JPEG_MARKER_DQT   0xDB    // 量化表定义
#define JPEG_MARKER_DRI   0xDD    // 差分复位间隔
#define JPEG_MARKER_COM   0xFE    // 注释
#define JPEG_MARKER_APP0  0xE0    // APP0标记
#define JPEG_MARKER_APP15 0xEF    // APP15标记
#define JPEG_MARKER_RST0  0xD0    // 重启标记0
#define JPEG_MARKER_RST1  0xD1    // 重启标记1
#define JPEG_MARKER_RST2  0xD2    // 重启标记2
#define JPEG_MARKER_RST3  0xD3    // 重启标记3
#define JPEG_MARKER_RST4  0xD4    // 重启标记4
#define JPEG_MARKER_RST5  0xD5    // 重启标记5
#define JPEG_MARKER_RST6  0xD6    // 重启标记6
#define JPEG_MARKER_RST7  0xD7    // 重启标记7

// JPEG文件头结构
#pragma pack(push, 1)

// SOI标记
typedef struct {
    uint8_t marker_ff;     // 0xFF
    uint8_t marker_soi;    // 0xD8
} JpegSoiMarker;

// APP0段 (JFIF)
typedef struct {
    uint8_t marker_ff;        // 0xFF
    uint8_t marker_app0;      // 0xE0
    uint16_t length;          // 段长度
    uint8_t identifier[5];    // "JFIF\0"
    uint8_t version_major;    // 主版本号
    uint8_t version_minor;    // 次版本号
    uint8_t density_units;    // 密度单位 (0=无, 1=点/英寸, 2=点/厘米)
    uint16_t x_density;       // X方向密度
    uint16_t y_density;       // Y方向密度
    uint8_t thumbnail_width;  // 缩略图宽度
    uint8_t thumbnail_height; // 缩略图高度
} JpegApp0Segment;

// 帧头 (SOF)
typedef struct {
    uint8_t marker_ff;        // 0xFF
    uint8_t marker_sof;       // SOF标记 (0xC0-0xC3)
    uint16_t length;          // 帧头长度
    uint8_t precision;        // 样本精度 (比特/样本)
    uint16_t height;          // 图像高度
    uint16_t width;           // 图像宽度
    uint8_t num_components;   // 颜色分量数
} JpegFrameHeader;

// 分量描述
typedef struct {
    uint8_t component_id;     // 分量ID
    uint8_t sampling_factors; // 采样因子 (高4位:垂直, 低4位:水平)
    uint8_t quantization_id;  // 量化表ID
} JpegComponentSpec;

// 霍夫曼表定义 (DHT)
typedef struct {
    uint8_t marker_ff;        // 0xFF
    uint8_t marker_dht;       // 0xC4
    uint16_t length;          // 段长度
    uint8_t table_info;       // 表信息 (高4位:0=DC,1=AC; 低4位:表ID)
} JpegDhtHeader;

// 量化表定义 (DQT)
typedef struct {
    uint8_t marker_ff;        // 0xFF
    uint8_t marker_dqt;       // 0xDB
    uint16_t length;          // 段长度
    uint8_t table_info;       // 表信息 (高4位:精度 0=8位,1=16位; 低4位:表ID)
} JpegDqtHeader;

// 扫描头 (SOS)
typedef struct {
    uint8_t marker_ff;        // 0xFF
    uint8_t marker_sos;       // 0xDA
    uint16_t length;          // 段长度
    uint8_t num_components;   // 扫描中的分量数
} JpegScanHeader;

// 扫描分量描述
typedef struct {
    uint8_t component_id;     // 分量ID
    uint8_t huffman_tables;   // 霍夫曼表选择 (高4位:AC表ID, 低4位:DC表ID)
} JpegScanComponentSpec;

// 差分复位间隔 (DRI)
typedef struct {
    uint8_t marker_ff;        // 0xFF
    uint8_t marker_dri;       // 0xDD
    uint16_t length;          // 长度 (固定为4)
    uint16_t restart_interval;// 复位间隔
} JpegDriSegment;

// 注释段 (COM)
typedef struct {
    uint8_t marker_ff;        // 0xFF
    uint8_t marker_com;       // 0xFE
    uint16_t length;          // 注释长度
} JpegCommentSegment;

#pragma pack(pop)

// JPEG解码器私有数据
typedef struct {
    char protocol[16];        // 协议名称

    // 文件头信息
    JpegSoiMarker soi_marker;
    JpegApp0Segment app0_segment;
    JpegFrameHeader frame_header;
    JpegDqtHeader dqt_header[4];     // 最多4个量化表
    JpegDhtHeader dht_header[8];     // 最多8个霍夫曼表
    JpegScanHeader scan_header;
    JpegDriSegment dri_segment;

    // 解码状态
    uint8_t num_quant_tables;        // 量化表数量
    uint8_t num_huffman_tables;      // 霍夫曼表数量
    uint8_t num_components;          // 颜色分量数
    JpegComponentSpec components[4]; // 分量描述

    // 图像参数
    uint16_t width;                  // 图像宽度
    uint16_t height;                 // 图像高度
    uint8_t precision;               // 样本精度
    uint8_t color_space;             // 颜色空间 (1=灰度, 3=YCbCr, 4=CMYK)
    uint8_t has_thumbnail;           // 是否有缩略图
    uint8_t is_progressive;          // 是否渐进式

    // 流式处理状态
    size_t total_bytes;              // 已处理总字节数
    uint8_t* buffer;                 // 缓冲区
    size_t buffer_size;              // 缓冲区大小
    size_t buffer_capacity;          // 缓冲区容量
    uint32_t current_marker;         // 当前处理的标记
    uint8_t in_scan_data;            // 是否在扫描数据中
    uint32_t restart_count;          // 复位计数器

    // 统计信息
    uint32_t segment_count;          // 处理的段数量
    uint32_t scan_data_bytes;        // 扫描数据字节数
} JpegDecoderData;

#ifdef __cplusplus
}
#endif

#endif // DECODER_JPEG_H
