#ifndef DECODER_GIF_H
#define DECODER_GIF_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// GIF解码器创建函数
Decoder* gif_decoder_create(void);

// GIF标记定义
#define GIF_SIGNATURE_SIZE 6
#define GIF_SIGNATURE_87A "GIF87a"
#define GIF_SIGNATURE_89A "GIF89a"

// 块类型定义
#define GIF_BLOCK_IMAGE_DESCRIPTOR 0x2C
#define GIF_BLOCK_EXTENSION 0x21
#define GIF_BLOCK_TRAILER 0x3B

// 扩展类型
#define GIF_EXTENSION_GRAPHIC_CONTROL 0xF9
#define GIF_EXTENSION_COMMENT 0xFE
#define GIF_EXTENSION_PLAIN_TEXT 0x01
#define GIF_EXTENSION_APPLICATION 0xFF

// GIF文件结构
#pragma pack(push, 1)

// GIF文件头 (13字节)
typedef struct {
    char signature[3];      // "GIF"
    char version[3];        // "87a" 或 "89a"
} GifHeader;

// 逻辑屏幕描述符 (7字节)
typedef struct {
    uint16_t screen_width;          // 逻辑屏幕宽度 (小端)
    uint16_t screen_height;         // 逻辑屏幕高度 (小端)
    uint8_t packed_fields;          // 包装字段
    uint8_t background_color_index; // 背景颜色索引
    uint8_t pixel_aspect_ratio;     // 像素宽高比
} GifLogicalScreenDescriptor;

// 图像描述符 (10字节)
typedef struct {
    uint8_t separator;              // 图像分隔符 (0x2C)
    uint16_t left;                  // 图像左位置 (小端)
    uint16_t top;                   // 图像顶位置 (小端)
    uint16_t width;                 // 图像宽度 (小端)
    uint16_t height;                // 图像高度 (小端)
    uint8_t packed_fields;          // 包装字段
} GifImageDescriptor;

// 图形控制扩展 (8字节)
typedef struct {
    uint8_t extension_introducer;   // 扩展引入符 (0x21)
    uint8_t graphic_control_label;  // 图形控制标签 (0xF9)
    uint8_t block_size;             // 块大小 (固定为4)
    uint8_t packed_fields;          // 包装字段
    uint16_t delay_time;            // 延迟时间 (小端，单位1/100秒)
    uint8_t transparent_color_index;// 透明颜色索引
    uint8_t block_terminator;       // 块终止符 (0x00)
} GifGraphicControlExtension;

// 应用扩展头
typedef struct {
    uint8_t extension_introducer;   // 扩展引入符 (0x21)
    uint8_t application_label;      // 应用标签 (0xFF)
    uint8_t block_size;             // 块大小 (固定为11)
    char application_identifier[8]; // 应用标识符
    char authentication_code[3];    // 认证码
} GifApplicationExtensionHeader;

// 注释扩展
typedef struct {
    uint8_t extension_introducer;   // 扩展引入符 (0x21)
    uint8_t comment_label;          // 注释标签 (0xFE)
} GifCommentExtension;

#pragma pack(pop)

// GIF解码器状态定义
typedef enum {
    GIF_STATE_HEADER,                 // 等待文件头 (6字节)
    GIF_STATE_SCREEN_DESC,            // 等待屏幕描述符 (7字节)
    GIF_STATE_GLOBAL_COLOR_TABLE,     // 等待全局颜色表
    GIF_STATE_BLOCK_TYPE,             // 等待块类型标识符
    GIF_STATE_EXTENSION,              // 处理扩展块
    GIF_STATE_IMAGE_DESC,             // 处理图像描述符
    GIF_STATE_IMAGE_DATA,             // 处理图像数据 (LZW压缩数据)
    GIF_STATE_TRAILER,                // 看到文件结束符
    GIF_STATE_ERROR                   // 错误状态
} GIFDecoderState;

// GIF解码器私有数据
typedef struct {
    char protocol[16];        // 协议名称

    // GIF文件头信息
    GifHeader header;                        // 文件头
    GifLogicalScreenDescriptor screen_desc;  // 逻辑屏幕描述符
    GifImageDescriptor image_desc;           // 图像描述符
    GifGraphicControlExtension gce;          // 图形控制扩展

    // 图像参数
    uint16_t width;                          // 图像宽度
    uint16_t height;                         // 图像高度
    uint8_t color_resolution;                // 颜色分辨率
    uint8_t has_global_color_table;          // 是否有全局颜色表
    uint8_t global_color_table_size;         // 全局颜色表大小
    uint8_t has_local_color_table;           // 是否有局部颜色表
    uint8_t local_color_table_size;          // 局部颜色表大小
    uint8_t has_transparency;                // 是否有透明度
    uint8_t transparent_color_index;         // 透明颜色索引
    uint16_t delay_time;                     // 延迟时间 (1/100秒)
    uint8_t disposal_method;                 // 处置方法

    // 流式处理状态
    size_t total_bytes;                      // 已处理总字节数
    uint8_t* buffer;                         // 缓冲区
    size_t buffer_size;                      // 缓冲区大小
    size_t buffer_capacity;                  // 缓冲区容量
    uint32_t block_count;                    // 处理的块数量
    uint32_t image_count;                    // 图像数量
    uint32_t extension_count;                // 扩展块数量

    // 状态机状态
    GIFDecoderState state;                   // 当前解码状态
    size_t bytes_needed;                     // 当前状态需要的字节数
    uint8_t current_block_type;              // 当前处理的块类型
    size_t data_received;                    // 当前块已接收的数据字节数
    size_t color_table_bytes_needed;         // 颜色表需要的字节数
    size_t image_data_bytes_needed;          // 图像数据需要的字节数
    uint8_t subblock_size;                   // 当前子块大小
    uint8_t lzw_min_code_size;               // LZW最小代码大小

    // 颜色表
    uint8_t global_color_table[768];         // 全局颜色表 (256 * 3)
    uint8_t local_color_table[768];          // 局部颜色表 (256 * 3)
} GIFDecoderData;

// 状态处理函数类型
typedef bool (*GIFStateHandler)(GIFDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 状态机条目
typedef struct {
    GIFDecoderState state;
    GIFStateHandler handler;
} GIFStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif // DECODER_GIF_H
