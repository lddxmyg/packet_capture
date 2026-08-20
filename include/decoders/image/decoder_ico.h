#ifndef DECODER_ICO_H
#define DECODER_ICO_H

#include "decoder.h"
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// ICO解码器创建函数
Decoder* ico_decoder_create(void);

// ICO解码器状态定义
typedef enum {
    ICO_STATE_HEADER,                 // 等待文件头 (6字节)
    ICO_STATE_DIRECTORY_ENTRIES,      // 等待图标目录条目
    ICO_STATE_IMAGE_DATA,             // 等待图像数据
    ICO_STATE_ERROR                   // 错误状态
} ICODecoderState;

// 目录条目结构
#pragma pack(push, 1)
typedef struct {
    uint8_t width;        // 图像宽度 (0 = 256像素)
    uint8_t height;       // 图像高度 (0 = 256像素)
    uint8_t color_count;  // 颜色数量 (0 = 256色)
    uint8_t reserved;     // 保留 (必须为0)
    uint16_t planes;      // 颜色平面 (通常为1)
    uint16_t bit_count;   // 每像素位数
    uint32_t size;        // 图像数据大小 (字节)
    uint32_t offset;      // 图像数据偏移
} ICODirectoryEntry;
#pragma pack(pop)

// ICO解码器私有数据
typedef struct {
    char protocol[16];        // 协议名称

    // 缓冲区管理
    size_t total_bytes;       // 已处理总字节数
    uint8_t* buffer;          // 缓冲区
    size_t buffer_size;       // 缓冲区大小
    size_t buffer_capacity;   // 缓冲区容量

    // ICO文件头字段
    uint32_t reserved;        // 保留字 (必须为0)
    uint32_t type;            // 资源类型 (1 = ICO, 2 = CUR)
    uint32_t count;           // 图像数量

    // 状态机状态
    ICODecoderState state;    // 当前解码状态
    size_t bytes_needed;      // 当前状态需要的字节数
    uint32_t current_image_index; // 当前处理的图像索引
    size_t image_data_needed;     // 当前图像需要的数据字节数
    size_t data_received;         // 当前状态已接收的数据字节数

    // 目录条目信息
    ICODirectoryEntry directory_entries[256]; // 最多支持256个图像
} ICODecoderData;

// 状态处理函数类型
typedef bool (*ICOStateHandler)(ICODecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 状态机条目
typedef struct {
    ICODecoderState state;
    ICOStateHandler handler;
} ICOStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif // DECODER_ICO_H
