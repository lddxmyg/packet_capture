#ifndef DECODER_HEIC_H
#define DECODER_HEIC_H

#include "decoder.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// HEIC解码器创建函数
Decoder* heic_decoder_create(void);

// HEIC文件结构 (基于ISO Base Media File Format)
#pragma pack(push, 1)

// Box头 (8字节或16字节)
typedef struct {
    uint32_t size;            // Box大小 (大端)
    char type[4];             // Box类型
} HeicBoxHeader;

// ftyp box (文件类型)
typedef struct {
    uint32_t size;
    char type[4];             // "ftyp"
    char major_brand[4];      // 主品牌 (如"heic", "mif1")
    uint32_t minor_version;   // 次版本号
    // 兼容品牌列表跟随其后
} HeicFtypBox;

#pragma pack(pop)

// HEIC解码器状态定义
typedef enum {
    HEIC_STATE_BOX_HEADER,    // 等待box头 (8字节)
    HEIC_STATE_BOX_DATA,      // 处理box数据
    HEIC_STATE_COMPLETE,      // 解析完成
    HEIC_STATE_ERROR          // 错误状态
} HEICDecoderState;

// HEIC解码器私有数据
typedef struct {
    char protocol[16];        // 协议名称
    size_t total_bytes;       // 已处理总字节数
    uint8_t* buffer;          // 缓冲区
    size_t buffer_size;       // 缓冲区大小
    size_t buffer_capacity;   // 缓冲区容量

    // HEIC文件信息
    char major_brand[5];      // 主品牌 (null-terminated)
    uint32_t minor_version;   // 次版本号
    uint32_t width;           // 图像宽度
    uint32_t height;          // 图像高度
    uint8_t has_ftyp;         // 是否有ftyp box
    uint8_t has_meta;         // 是否有meta box
    uint8_t has_mdat;         // 是否有mdat box

    // 状态机状态
    HEICDecoderState state;   // 当前解码状态
    HeicBoxHeader current_box; // 当前box头
    size_t box_data_received; // 当前box已接收的数据字节数
    uint32_t box_count;       // 处理的box数量
} HEICDecoderData;

// 状态处理函数类型
typedef bool (*HEICStateHandler)(HEICDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 状态机条目
typedef struct {
    HEICDecoderState state;
    HEICStateHandler handler;
} HEICStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif // DECODER_HEIC_H
