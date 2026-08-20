#ifndef DECODE_SVG_H
#define DECODE_SVG_H

#include "decoder.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// SVG解码器创建函数
Decoder* svg_decoder_create(void);

// SVG标记定义
#define SVG_XML_DECLARATION "<?xml"
#define SVG_ROOT_ELEMENT "<svg"
#define SVG_CLOSING_TAG "</svg>"

// SVG解码器状态定义
typedef enum {
    SVG_STATE_INIT,              // 初始状态
    SVG_STATE_XML_DECLARATION,   // 解析XML声明
    SVG_STATE_SVG_ROOT,          // 解析SVG根元素
    SVG_STATE_ATTRIBUTES,        // 解析属性
    SVG_STATE_CONTENT,           // 解析内容
    SVG_STATE_CLOSING_TAG,       // 解析结束标签
    SVG_STATE_COMPLETE,          // 解析完成
    SVG_STATE_ERROR              // 错误状态
} SVGDecoderState;

// SVG解码器私有数据
typedef struct {
    char protocol[16];           // 协议名称
    size_t total_bytes;          // 已处理总字节数
    uint8_t* buffer;             // 缓冲区
    size_t buffer_size;          // 缓冲区大小
    size_t buffer_capacity;      // 缓冲区容量

    // 状态机状态
    SVGDecoderState state;       // 当前解码状态
    size_t parse_offset;         // 当前解析偏移量

    // SVG属性
    bool has_xml_declaration;    // 是否有XML声明
    bool has_viewbox;            // 是否有viewBox属性
    float width;                 // 宽度
    float height;                // 高度
    float viewbox_x;             // viewBox x
    float viewbox_y;             // viewBox y
    float viewbox_width;         // viewBox width
    float viewbox_height;        // viewBox height

    // 统计信息
    uint32_t element_count;      // 元素数量
    uint32_t path_count;         // path元素数量
    uint32_t shape_count;        // 形状元素数量

    // 临时缓冲区
    char temp_buffer[256];       // 临时缓冲区用于解析
} SVGDecoderData;

// 状态处理函数类型
typedef bool (*SVGStateHandler)(SVGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 状态机条目
typedef struct {
    SVGDecoderState state;
    SVGStateHandler handler;
} SVGStateMachineEntry;

#ifdef __cplusplus
}
#endif

#endif // DECODE_SVG_H
