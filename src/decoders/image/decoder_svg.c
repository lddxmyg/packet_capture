#include "decoders/image/decoder_svg.h"
#include "memory_stats_helper.h"
#include "language_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

// 内部函数声明
static bool svg_decoder_init(Decoder* decoder);
static void svg_decoder_reset(Decoder* decoder);
static size_t svg_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* svg_decoder_get_protocol(Decoder* decoder);
static void* svg_decoder_get_metadata(Decoder* decoder);
static void svg_decoder_free_metadata(void* metadata);
static void svg_decoder_destroy(Decoder* decoder);

// 状态处理函数声明
static bool handle_svg_init(SVGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_svg_xml_declaration(SVGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_svg_root(SVGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_svg_attributes(SVGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_svg_content(SVGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_svg_closing_tag(SVGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_svg_complete(SVGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_svg_error(SVGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 状态机函数声明
static SVGStateHandler get_state_handler(SVGDecoderState state);

// 辅助函数声明
static void expand_buffer(SVGDecoderData* data, size_t needed_size, int mem_category);
static void skip_whitespace(const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool find_string(const uint8_t* buffer, size_t buffer_size, size_t* offset, const char* str);
static bool parse_svg_attributes(SVGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 创建SVG解码器
Decoder* svg_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_SVG_DECODER);
    if (!decoder) {
        return NULL;
    }

    SVGDecoderData* data = (SVGDecoderData*)DEC_MALLOC_CAT(sizeof(SVGDecoderData), MEM_CATEGORY_SVG_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(SVGDecoderData));
    strncpy(data->protocol, "svg", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;

    // 初始状态
    data->state = SVG_STATE_INIT;
    data->parse_offset = 0;
    data->has_xml_declaration = false;
    data->has_viewbox = false;
    data->width = 0.0f;
    data->height = 0.0f;
    data->element_count = 0;
    data->path_count = 0;
    data->shape_count = 0;

    decoder->private_data = data;
    decoder->init = svg_decoder_init;
    decoder->reset = svg_decoder_reset;
    decoder->decode = svg_decoder_decode;
    decoder->get_protocol = svg_decoder_get_protocol;
    decoder->get_metadata = svg_decoder_get_metadata;
    decoder->free_metadata = svg_decoder_free_metadata;
    decoder->destroy = svg_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_SVG_DECODER;
    return decoder;
}

// 初始化解码器
static bool svg_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    SVGDecoderData* data = (SVGDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->state = SVG_STATE_INIT;
    data->parse_offset = 0;
    data->element_count = 0;
    data->path_count = 0;
    data->shape_count = 0;
    return true;
}

// 重置解码器
static void svg_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    SVGDecoderData* data = (SVGDecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = SVG_STATE_INIT;
    data->parse_offset = 0;
    data->has_xml_declaration = false;
    data->has_viewbox = false;
    data->width = 0.0f;
    data->height = 0.0f;
    data->element_count = 0;
    data->path_count = 0;
    data->shape_count = 0;
    memset(data->temp_buffer, 0, sizeof(data->temp_buffer));
}

// ============================================================================
// 辅助函数实现
// ============================================================================

// 扩展缓冲区
static void expand_buffer(SVGDecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;

    size_t new_capacity = data->buffer_capacity * 2;
    if (new_capacity < needed_size) {
        new_capacity = needed_size + 1024;
    }

    uint8_t* new_buffer = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_capacity, mem_category);
    if (new_buffer) {
        data->buffer = new_buffer;
        data->buffer_capacity = new_capacity;
    }
}

// 跳过空白字符
static void skip_whitespace(const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    while (*offset < buffer_size && isspace(buffer[*offset])) {
        (*offset)++;
    }
}

// 查找字符串
static bool find_string(const uint8_t* buffer, size_t buffer_size, size_t* offset, const char* str) {
    size_t str_len = strlen(str);
    if (*offset + str_len > buffer_size) {
        return false;
    }

    if (memcmp(buffer + *offset, str, str_len) == 0) {
        *offset += str_len;
        return true;
    }
    return false;
}

// 解析SVG属性
static bool parse_svg_attributes(SVGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    while (*offset < buffer_size) {
        skip_whitespace(buffer, buffer_size, offset);

        if (*offset >= buffer_size) break;

        // 检查是否到达标签结束
        if (buffer[*offset] == '>' || buffer[*offset] == '/') {
            break;
        }

        // 查找属性名
        size_t attr_start = *offset;
        while (*offset < buffer_size && buffer[*offset] != '=' && !isspace(buffer[*offset])) {
            (*offset)++;
        }

        if (*offset >= buffer_size) return false;

        size_t attr_len = *offset - attr_start;
        if (attr_len == 0) break;

        // 跳过空白和等号
        skip_whitespace(buffer, buffer_size, offset);
        if (*offset >= buffer_size || buffer[*offset] != '=') {
            (*offset)++;
            continue;
        }
        (*offset)++;
        skip_whitespace(buffer, buffer_size, offset);

        // 查找属性值
        if (*offset >= buffer_size) return false;

        char quote = buffer[*offset];
        if (quote != '"' && quote != '\'') continue;
        (*offset)++;

        size_t value_start = *offset;
        while (*offset < buffer_size && buffer[*offset] != quote) {
            (*offset)++;
        }

        if (*offset >= buffer_size) return false;

        size_t value_len = *offset - value_start;
        (*offset)++;

        // 解析特定属性
        if (attr_len == 5 && memcmp(buffer + attr_start, "width", 5) == 0) {
            char temp[32] = {0};
            size_t copy_len = value_len < 31 ? value_len : 31;
            memcpy(temp, buffer + value_start, copy_len);
            data->width = (float)atof(temp);
        } else if (attr_len == 6 && memcmp(buffer + attr_start, "height", 6) == 0) {
            char temp[32] = {0};
            size_t copy_len = value_len < 31 ? value_len : 31;
            memcpy(temp, buffer + value_start, copy_len);
            data->height = (float)atof(temp);
        } else if (attr_len == 7 && memcmp(buffer + attr_start, "viewBox", 7) == 0) {
            data->has_viewbox = true;
            // 简化处理：解析viewBox的四个值
            char temp[128] = {0};
            size_t copy_len = value_len < 127 ? value_len : 127;
            memcpy(temp, buffer + value_start, copy_len);
            sscanf(temp, "%f %f %f %f", &data->viewbox_x, &data->viewbox_y,
                   &data->viewbox_width, &data->viewbox_height);
        }
    }

    return true;
}

// SVG解码函数
static size_t svg_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    SVGDecoderData* svg_data = (SVGDecoderData*)decoder->private_data;

    // 更新统计
    svg_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(svg_data, svg_data->buffer_size + length, decoder->mem_category);
    if (svg_data->buffer_capacity < svg_data->buffer_size + length) {
        return 0;
    }

    memcpy(svg_data->buffer + svg_data->buffer_size, data, length);
    svg_data->buffer_size += length;

    // 解析SVG数据
    size_t offset = 0;
    size_t processed = 0;

    // 状态机解析
    while (offset < svg_data->buffer_size) {
        // 获取当前状态的处理函数
        SVGStateHandler handler = get_state_handler(svg_data->state);
        if (!handler) {
            LANG_PRINT("[SVG decoder] Error: No handler for state %d\n",
                      "[SVG解码器] 错误：状态 %d 没有处理函数\n",
                      svg_data->state);
            svg_data->state = SVG_STATE_ERROR;
            return 0;
        }

        // 调用状态处理函数
        bool success = handler(svg_data, svg_data->buffer, svg_data->buffer_size, &offset);

        if (!success) {
            if (svg_data->state == SVG_STATE_ERROR) {
                // 处理函数已将状态设置为错误
                return 0;
            }
            // 处理函数返回false但状态不是错误（通常是数据不足）
            break;
        }

        // 如果已完成，跳出循环
        if (svg_data->state == SVG_STATE_COMPLETE) {
            processed = offset;
            break;
        }

        // 更新已处理的偏移量
        processed = offset;
    }

    // 移除已处理的数据
    if (processed > 0) {
        size_t remaining = svg_data->buffer_size - processed;
        if (remaining > 0) {
            memmove(svg_data->buffer, svg_data->buffer + processed, remaining);
        }
        svg_data->buffer_size = remaining;
    }

    LANG_PRINT("[SVG decoder] Processed %zu bytes, total %zu bytes, is_final: %d\n",
               "[SVG解码器] 处理 %zu 字节，累计 %zu 字节，是否结束: %d\n",
               length, svg_data->total_bytes, is_final);

    // 如果解析完成或is_final为true，返回解码数据
    if ((is_final || svg_data->state == SVG_STATE_COMPLETE) && svg_data->width > 0 && svg_data->height > 0) {
        // 模拟解码：生成简单的SVG渲染输出
        size_t image_size = (size_t)(svg_data->width * svg_data->height * 4); // RGBA

        if (output_capacity >= image_size) {
            for (size_t i = 0; i < image_size && i < output_capacity; i++) {
                output_buffer[i] = (uint8_t)(i % 256);  // 简单的测试模式
            }
            LANG_PRINT("[SVG decoder] Decoding completed, image dimensions: %.1fx%.1f, output size: %zu\n",
                       "[SVG解码器] 完成解码，图像尺寸: %.1fx%.1f，输出大小: %zu\n",
                       svg_data->width, svg_data->height, image_size);
            return image_size;
        }
    }

    return 0;  // 流式处理中，等待更多数据
}

// ============================================================================
// 状态处理函数实现
// ============================================================================

// 状态机映射表
static const SVGStateMachineEntry g_state_machine[] = {
    {SVG_STATE_INIT, handle_svg_init},
    {SVG_STATE_XML_DECLARATION, handle_svg_xml_declaration},
    {SVG_STATE_SVG_ROOT, handle_svg_root},
    {SVG_STATE_ATTRIBUTES, handle_svg_attributes},
    {SVG_STATE_CONTENT, handle_svg_content},
    {SVG_STATE_CLOSING_TAG, handle_svg_closing_tag},
    {SVG_STATE_COMPLETE, handle_svg_complete},
    {SVG_STATE_ERROR, handle_svg_error},
};

// 获取状态处理函数
static SVGStateHandler get_state_handler(SVGDecoderState state) {
    for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
        if (g_state_machine[i].state == state) {
            return g_state_machine[i].handler;
        }
    }
    return handle_svg_error;
}

// 处理初始状态
static bool handle_svg_init(SVGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    skip_whitespace(buffer, buffer_size, offset);

    if (*offset >= buffer_size) {
        return false; // 需要更多数据
    }

    // 检查是否有XML声明
    if (find_string(buffer, buffer_size, offset, "<?xml")) {
        data->has_xml_declaration = true;
        data->state = SVG_STATE_XML_DECLARATION;
        LANG_PRINT_SIMPLE("[SVG decoder] Found XML declaration\n", "[SVG解码器] 发现XML声明\n");
        return true;
    }

    // 直接查找SVG根元素
    if (find_string(buffer, buffer_size, offset, "<svg")) {
        data->state = SVG_STATE_SVG_ROOT;
        LANG_PRINT_SIMPLE("[SVG decoder] Found SVG root element\n", "[SVG解码器] 发现SVG根元素\n");
        return true;
    }

    LANG_PRINT_SIMPLE("[SVG decoder] Error: Invalid SVG file format\n", "[SVG解码器] 错误：无效的SVG文件格式\n");
    data->state = SVG_STATE_ERROR;
    return false;
}

// 处理XML声明状态
static bool handle_svg_xml_declaration(SVGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    // 查找XML声明结束标记
    while (*offset < buffer_size) {
        if (buffer[*offset] == '?' && *offset + 1 < buffer_size && buffer[*offset + 1] == '>') {
            *offset += 2;
            data->state = SVG_STATE_INIT;
            LANG_PRINT_SIMPLE("[SVG decoder] XML declaration parsed\n", "[SVG解码器] XML声明解析完成\n");
            return true;
        }
        (*offset)++;
    }

    return false; // 需要更多数据
}

// 处理SVG根元素状态
static bool handle_svg_root(SVGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    skip_whitespace(buffer, buffer_size, offset);

    if (*offset >= buffer_size) {
        return false; // 需要更多数据
    }

    // 检查是否是自闭合标签或有属性
    if (buffer[*offset] == '>') {
        (*offset)++;
        data->state = SVG_STATE_CONTENT;
        data->element_count++;
        LANG_PRINT_SIMPLE("[SVG decoder] SVG root element opened\n", "[SVG解码器] SVG根元素已打开\n");
        return true;
    } else if (buffer[*offset] == '/' && *offset + 1 < buffer_size && buffer[*offset + 1] == '>') {
        *offset += 2;
        data->state = SVG_STATE_COMPLETE;
        data->element_count++;
        LANG_PRINT_SIMPLE("[SVG decoder] Empty SVG element (self-closing)\n", "[SVG解码器] 空SVG元素（自闭合）\n");
        return true;
    } else {
        // 解析属性
        data->state = SVG_STATE_ATTRIBUTES;
        return true;
    }
}

// 处理属性状态
static bool handle_svg_attributes(SVGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (!parse_svg_attributes(data, buffer, buffer_size, offset)) {
        return false; // 需要更多数据
    }

    skip_whitespace(buffer, buffer_size, offset);

    if (*offset >= buffer_size) {
        return false; // 需要更多数据
    }

    // 检查标签结束
    if (buffer[*offset] == '>') {
        (*offset)++;
        data->state = SVG_STATE_CONTENT;
        data->element_count++;

        LANG_PRINT("[SVG decoder] SVG attributes parsed - width: %.1f, height: %.1f\n",
                   "[SVG解码器] SVG属性解析完成 - 宽度: %.1f, 高度: %.1f\n",
                   data->width, data->height);

        if (data->has_viewbox) {
            LANG_PRINT("[SVG decoder] ViewBox: %.1f %.1f %.1f %.1f\n",
                       "[SVG解码器] ViewBox: %.1f %.1f %.1f %.1f\n",
                       data->viewbox_x, data->viewbox_y, data->viewbox_width, data->viewbox_height);
        }

        return true;
    } else if (buffer[*offset] == '/' && *offset + 1 < buffer_size && buffer[*offset + 1] == '>') {
        *offset += 2;
        data->state = SVG_STATE_COMPLETE;
        data->element_count++;
        LANG_PRINT_SIMPLE("[SVG decoder] Empty SVG element with attributes\n", "[SVG解码器] 带属性的空SVG元素\n");
        return true;
    }

    return true;
}

// 处理内容状态
static bool handle_svg_content(SVGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    // 扫描SVG内容，统计元素
    while (*offset < buffer_size) {
        if (buffer[*offset] == '<') {
            if (*offset + 1 >= buffer_size) {
                return false; // 需要更多数据
            }

            // 检查是否是结束标签
            if (buffer[*offset + 1] == '/') {
                if (find_string(buffer, buffer_size, offset, "</svg")) {
                    data->state = SVG_STATE_CLOSING_TAG;
                    LANG_PRINT_SIMPLE("[SVG decoder] Found closing tag\n", "[SVG解码器] 发现结束标签\n");
                    return true;
                }
                // 非</svg>的结束标签 (如</g>), 跳过整个标签
                while (*offset < buffer_size && buffer[*offset] != '>') {
                    (*offset)++;
                }
                if (*offset < buffer_size) (*offset)++;
                continue;
            } else {
                // 统计元素类型
                if (find_string(buffer, buffer_size, offset, "<path")) {
                    data->path_count++;
                    data->element_count++;
                } else if (find_string(buffer, buffer_size, offset, "<rect") ||
                           find_string(buffer, buffer_size, offset, "<circle") ||
                           find_string(buffer, buffer_size, offset, "<ellipse") ||
                           find_string(buffer, buffer_size, offset, "<line") ||
                           find_string(buffer, buffer_size, offset, "<polygon") ||
                           find_string(buffer, buffer_size, offset, "<polyline")) {
                    data->shape_count++;
                    data->element_count++;
                } else {
                    // 未知开始标签 (如<g>, <text>等), 跳过'<'避免死循环
                    data->element_count++;
                    (*offset)++;
                }

                // 跳过到标签结束
                while (*offset < buffer_size && buffer[*offset] != '>') {
                    (*offset)++;
                }
                if (*offset < buffer_size) (*offset)++;
            }
        } else {
            (*offset)++;
        }
    }

    return false; // 需要更多数据
}

// 处理结束标签状态
static bool handle_svg_closing_tag(SVGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    // 查找结束标签的 '>'
    while (*offset < buffer_size) {
        if (buffer[*offset] == '>') {
            (*offset)++;
            data->state = SVG_STATE_COMPLETE;
            LANG_PRINT("[SVG decoder] SVG parsing complete - elements: %u, paths: %u, shapes: %u\n",
                       "[SVG解码器] SVG解析完成 - 元素数: %u, 路径数: %u, 形状数: %u\n",
                       data->element_count, data->path_count, data->shape_count);
            return true;
        }
        (*offset)++;
    }

    return false; // 需要更多数据
}

// 处理完成状态
static bool handle_svg_complete(SVGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("[SVG decoder] SVG file processing complete\n", "[SVG解码器] SVG文件处理完成\n");
    *offset = buffer_size; // 跳到末尾
    return true;
}

// 处理错误状态
static bool handle_svg_error(SVGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("[SVG decoder] Error state encountered\n", "[SVG解码器] 遇到错误状态\n");
    return false;
}

// 获取协议名称
static const char* svg_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    SVGDecoderData* data = (SVGDecoderData*)decoder->private_data;
    return data->protocol;
}

// 获取元数据
static void* svg_decoder_get_metadata(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;

    SVGDecoderData* data = (SVGDecoderData*)decoder->private_data;

    DecoderMetadata* metadata = (DecoderMetadata*)DEC_MALLOC(decoder, sizeof(DecoderMetadata));
    if (!metadata) {
        return NULL;
    }

    memset(metadata, 0, sizeof(DecoderMetadata));

    metadata->format_name = "SVG";
    metadata->mime_type = "image/svg+xml";
    metadata->has_video = (data->width > 0.0f && data->height > 0.0f);
    metadata->is_complete = (data->state == SVG_STATE_COMPLETE);
    metadata->parse_errors = 0;
    metadata->stream_count = data->element_count;

    if (metadata->has_video) {
        metadata->video_width = (uint32_t)data->width;
        metadata->video_height = (uint32_t)data->height;
    }

    return metadata;
}

// 释放元数据
static void svg_decoder_free_metadata(void* metadata) {
    if (!metadata) return;

    DecoderMetadata* svg_metadata = (DecoderMetadata*)metadata;

    if (svg_metadata->format_specific_data) {
        DEC_FREE_CAT(svg_metadata->format_specific_data);
    }

    DEC_FREE_CAT(svg_metadata);
}

// 销毁解码器
static void svg_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        SVGDecoderData* data = (SVGDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}
