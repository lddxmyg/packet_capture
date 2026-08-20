#ifndef DECODER_BMP_H
#define DECODER_BMP_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// BMP解码器创建函数
Decoder* bmp_decoder_create(void);

// BMP标记定义
#define BMP_SIGNATURE_SIZE 2
#define BMP_SIGNATURE 0x4D42  // "BM" (小端)

// 压缩类型
#define BMP_COMPRESSION_RGB       0
#define BMP_COMPRESSION_RLE8      1
#define BMP_COMPRESSION_RLE4      2
#define BMP_COMPRESSION_BITFIELDS 3

// BMP文件结构
#pragma pack(push, 1)

// BMP文件头 (14字节)
typedef struct {
    uint16_t signature;      // 文件类型，"BM" (0x4D42)
    uint32_t file_size;      // 文件大小 (字节)
    uint16_t reserved1;      // 保留，必须为0
    uint16_t reserved2;      // 保留，必须为0
    uint32_t pixel_offset;   // 像素数据偏移量
} BmpFileHeader;

// BMP信息头 (40字节) - BITMAPINFOHEADER
typedef struct {
    uint32_t header_size;    // 信息头大小 (40)
    int32_t  width;          // 图像宽度 (像素，有符号)
    int32_t  height;         // 图像高度 (像素，有符号，正数表示底向上)
    uint16_t planes;         // 颜色平面数 (必须为1)
    uint16_t bit_count;      // 每像素位数 (1,4,8,16,24,32)
    uint32_t compression;    // 压缩类型
    uint32_t image_size;     // 图像大小 (字节)，压缩图像必须非零
    int32_t  x_pixels_per_meter; // 水平分辨率
    int32_t  y_pixels_per_meter; // 垂直分辨率
    uint32_t colors_used;    // 实际使用的颜色数
    uint32_t colors_important; // 重要颜色数
} BmpInfoHeader;

// BMP V4头 (108字节)
typedef struct {
    uint32_t header_size;    // 头大小 (108)
    int32_t  width;
    int32_t  height;
    uint16_t planes;
    uint16_t bit_count;
    uint32_t compression;
    uint32_t image_size;
    int32_t  x_pixels_per_meter;
    int32_t  y_pixels_per_meter;
    uint32_t colors_used;
    uint32_t colors_important;

    // V4扩展字段
    uint32_t red_mask;       // 红色通道掩码
    uint32_t green_mask;     // 绿色通道掩码
    uint32_t blue_mask;      // 蓝色通道掩码
    uint32_t alpha_mask;     // Alpha通道掩码
    uint32_t color_space_type; // 色彩空间类型
    uint32_t color_space_endpoints[9]; // 色彩空间端点
    uint32_t gamma_red;      // 红色Gamma
    uint32_t gamma_green;    // 绿色Gamma
    uint32_t gamma_blue;     // 蓝色Gamma
} BmpV4Header;

// 颜色表条目 (用于1,4,8位图像)
typedef struct {
    uint8_t blue;
    uint8_t green;
    uint8_t red;
    uint8_t reserved;  // 通常为0
} BmpColorTableEntry;

#pragma pack(pop)

// BMP解码器状态定义
typedef enum {
    BMP_STATE_FILE_HEADER,      // 等待文件头 (14字节)
    BMP_STATE_INFO_HEADER,      // 等待信息头 (40字节)
    BMP_STATE_COLOR_TABLE,      // 等待颜色表
    BMP_STATE_PIXEL_DATA,       // 处理像素数据
    BMP_STATE_COMPLETE,         // 解析完成
    BMP_STATE_ERROR             // 错误状态
} BMPDecoderState;

// BMP解码器私有数据
typedef struct {
    char protocol[16];        // 协议名称

    // BMP文件头信息
    BmpFileHeader file_header;        // 文件头
    BmpInfoHeader info_header;        // 信息头
    BmpColorTableEntry color_table[256]; // 颜色表 (最多256个)

    // 图像参数
    uint32_t width;                   // 图像宽度
    uint32_t height;                  // 图像高度 (绝对值)
    uint16_t bit_count;               // 每像素位数
    uint32_t compression;             // 压缩类型
    uint8_t has_alpha;                // 是否有Alpha通道
    uint8_t is_top_down;              // 是否从上到下 (高度为负)
    uint8_t color_table_size;         // 颜色表大小

    // 计算值
    uint32_t row_size;                // 每行字节数 (含填充)
    uint32_t pixel_array_size;        // 像素数组大小

    // 流式处理状态
    size_t total_bytes;               // 已处理总字节数
    uint8_t* buffer;                  // 缓冲区
    size_t buffer_size;               // 缓冲区大小
    size_t buffer_capacity;           // 缓冲区容量
    uint32_t header_count;            // 处理的头数量

    // 状态机状态
    BMPDecoderState state;            // 当前解码状态
    size_t bytes_needed;              // 当前状态需要的字节数
    size_t pixel_data_received;       // 已接收的像素数据字节数
} BMPDecoderData;

// 状态处理函数类型
typedef bool (*BMPStateHandler)(BMPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 状态机条目
typedef struct {
    BMPDecoderState state;
    BMPStateHandler handler;
} BMPStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif // DECODER_BMP_H
