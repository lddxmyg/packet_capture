#include "decoders/image/decoder_gif.h"
#include "memory_stats_helper.h"
#include "language_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool gif_decoder_init(Decoder* decoder);
static void gif_decoder_reset(Decoder* decoder);
static size_t gif_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* gif_decoder_get_protocol(Decoder* decoder);
static void gif_decoder_destroy(Decoder* decoder);
static bool parse_gif_header(GIFDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_gif_screen_descriptor(GIFDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_gif_image_descriptor(GIFDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_gif_graphic_control_extension(GIFDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_gif_block(GIFDecoderData* data, const uint8_t* buffer, size_t length);

// 状态处理函数声明
static bool handle_gif_header(GIFDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_gif_screen_desc(GIFDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_gif_global_color_table(GIFDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_gif_block_type(GIFDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_gif_extension(GIFDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_gif_image_desc(GIFDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_gif_image_data(GIFDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_gif_trailer(GIFDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_gif_error(GIFDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 创建GIF解码器
Decoder* gif_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_GIF_DECODER);
    if (!decoder) {
        return NULL;
    }

    GIFDecoderData* data = (GIFDecoderData*)DEC_MALLOC_CAT(sizeof(GIFDecoderData), MEM_CATEGORY_GIF_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(GIFDecoderData));
    strncpy(data->protocol, "gif", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;

    // 初始状态为等待文件头
    data->state = GIF_STATE_HEADER;
    data->bytes_needed = 6;  // GIF文件头需要6字节

    data->width = 0;
    data->height = 0;
    data->color_resolution = 0;
    data->has_global_color_table = 0;
    data->global_color_table_size = 0;
    data->has_local_color_table = 0;
    data->local_color_table_size = 0;
    data->has_transparency = 0;
    data->transparent_color_index = 0;
    data->delay_time = 0;
    data->disposal_method = 0;

    data->block_count = 0;
    data->image_count = 0;
    data->extension_count = 0;

    decoder->private_data = data;
    decoder->init = gif_decoder_init;
    decoder->reset = gif_decoder_reset;
    decoder->decode = gif_decoder_decode;
    decoder->get_protocol = gif_decoder_get_protocol;
    decoder->destroy = gif_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_GIF_DECODER;
    return decoder;
}

// 初始化解码器
static bool gif_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    GIFDecoderData* data = (GIFDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->block_count = 0;
    data->image_count = 0;
    data->extension_count = 0;

    // 重置状态机
    data->state = GIF_STATE_HEADER;
    data->bytes_needed = 6;
    data->current_block_type = 0;
    data->data_received = 0;
    data->color_table_bytes_needed = 0;
    data->image_data_bytes_needed = 0;
    data->subblock_size = 0;
    data->lzw_min_code_size = 0;

    return true;
}

// 重置解码器
static void gif_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    GIFDecoderData* data = (GIFDecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->block_count = 0;
    data->image_count = 0;
    data->extension_count = 0;

    // 重置状态机
    data->state = GIF_STATE_HEADER;
    data->bytes_needed = 6;
    data->current_block_type = 0;
    data->data_received = 0;
    data->color_table_bytes_needed = 0;
    data->image_data_bytes_needed = 0;
    data->subblock_size = 0;
    data->lzw_min_code_size = 0;
    memset(&data->header, 0, sizeof(data->header));
    memset(&data->screen_desc, 0, sizeof(data->screen_desc));
    memset(&data->image_desc, 0, sizeof(data->image_desc));
    memset(&data->gce, 0, sizeof(data->gce));
}

// 扩展缓冲区
static void expand_buffer(GIFDecoderData* data, size_t needed_size, int mem_category) {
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

// 解析GIF文件头
static bool parse_gif_header(GIFDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 6) return false;

    // 检查GIF签名
    if (memcmp(buffer, "GIF", 3) != 0) {
        LANG_PRINT_SIMPLE("[GIF decoder] Error: Invalid GIF signature\n", "[GIF解码器] 错误：无效的GIF签名\n");
        return false;
    }

    memcpy(data->header.signature, buffer, 3);
    memcpy(data->header.version, buffer + 3, 3);

    // 检查版本
    if (memcmp(data->header.version, "87a", 3) != 0 &&
        memcmp(data->header.version, "89a", 3) != 0) {
        LANG_PRINT("[GIF decoder] Warning: Unknown GIF version: %.3s\n", "[GIF解码器] 警告：未知的GIF版本: %.3s\n", data->header.version);
    }

    LANG_PRINT("[GIF decoder] GIF file detected, version: %s\n",
               "[GIF解码器] 检测到GIF文件，版本: %s\n",
               memcmp(data->header.version, "87a", 3) == 0 ? "87a" : "89a");

    return true;
}

// 解析逻辑屏幕描述符
static bool parse_gif_screen_descriptor(GIFDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 7) return false;

    memcpy(&data->screen_desc, buffer, 7);

    // 提取字段
    data->width = data->screen_desc.screen_width;
    data->height = data->screen_desc.screen_height;

    uint8_t packed = data->screen_desc.packed_fields;
    data->has_global_color_table = (packed >> 7) & 0x01;
    data->color_resolution = ((packed >> 4) & 0x07) + 1;
    data->global_color_table_size = 1 << ((packed & 0x07) + 1);

    LANG_PRINT("[GIF decoder] Logical screen: %dx%d\n", "[GIF解码器] 逻辑屏幕: %dx%d\n", data->width, data->height);
    if (is_english_mode()) {
        printf("[GIF decoder] Global color table: %s, size: %d, color resolution: %d-bit\n",
               data->has_global_color_table ? "yes" : "no",
               data->global_color_table_size,
               data->color_resolution);
    } else {
        printf("[GIF解码器] 全局颜色表: %s, 大小: %d, 颜色分辨率: %d位\n",
               data->has_global_color_table ? "有" : "无",
               data->global_color_table_size,
               data->color_resolution);
    }
    LANG_PRINT("[GIF decoder] Background color index: %d, pixel aspect ratio: %d\n",
               "[GIF解码器] 背景颜色索引: %d, 像素宽高比: %d\n",
               data->screen_desc.background_color_index,
               data->screen_desc.pixel_aspect_ratio);

    return true;
}

// 解析图像描述符
static bool parse_gif_image_descriptor(GIFDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 10) return false;

    memcpy(&data->image_desc, buffer, 10);

    if (data->image_desc.separator != GIF_BLOCK_IMAGE_DESCRIPTOR) {
        LANG_PRINT("[GIF decoder] Error: Invalid image descriptor separator: 0x%02X\n", "[GIF解码器] 错误：无效的图像描述符分隔符: 0x%02X\n", data->image_desc.separator);
        return false;
    }

    uint8_t packed = data->image_desc.packed_fields;
    data->has_local_color_table = (packed >> 7) & 0x01;
    data->local_color_table_size = 1 << ((packed & 0x07) + 1);

    LANG_PRINT("[GIF decoder] Image descriptor: position(%d,%d), size %dx%d\n",
               "[GIF解码器] 图像描述符: 位置(%d,%d), 尺寸%dx%d\n",
               data->image_desc.left, data->image_desc.top,
               data->image_desc.width, data->image_desc.height);
    if (is_english_mode()) {
        printf("[GIF decoder] Local color table: %s, size: %d\n",
               data->has_local_color_table ? "yes" : "no",
               data->local_color_table_size);
    } else {
        printf("[GIF解码器] 局部颜色表: %s, 大小: %d\n",
               data->has_local_color_table ? "有" : "无",
               data->local_color_table_size);
    }

    data->image_count++;
    return true;
}

// 解析图形控制扩展
static bool parse_gif_graphic_control_extension(GIFDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 8) return false;

    memcpy(&data->gce, buffer, 8);

    if (data->gce.extension_introducer != GIF_BLOCK_EXTENSION ||
        data->gce.graphic_control_label != GIF_EXTENSION_GRAPHIC_CONTROL) {
        LANG_PRINT_SIMPLE("[GIF decoder] Error: Invalid graphic control extension\n", "[GIF解码器] 错误：无效的图形控制扩展\n");
        return false;
    }

    uint8_t packed = data->gce.packed_fields;
    data->disposal_method = (packed >> 2) & 0x07;
    data->has_transparency = (packed >> 0) & 0x01;

    data->delay_time = data->gce.delay_time;
    data->transparent_color_index = data->gce.transparent_color_index;

    LANG_PRINT("[GIF decoder] Graphic control extension: delay %d/100 sec, disposal method: %d\n",
               "[GIF解码器] 图形控制扩展: 延迟 %d/100秒, 处置方法: %d\n",
               data->delay_time, data->disposal_method);
    if (is_english_mode()) {
        printf("[GIF decoder] Transparency: %s, transparent color index: %d\n",
               data->has_transparency ? "yes" : "no",
               data->transparent_color_index);
    } else {
        printf("[GIF解码器] 透明度: %s, 透明颜色索引: %d\n",
               data->has_transparency ? "有" : "无",
               data->transparent_color_index);
    }

    data->extension_count++;
    return true;
}

// 解析GIF块
static bool parse_gif_block(GIFDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 1) return false;

    uint8_t block_type = buffer[0];
    data->block_count++;

    switch (block_type) {
        case GIF_BLOCK_IMAGE_DESCRIPTOR:
            LANG_PRINT("[GIF decoder] Block %u: Image descriptor\n", "[GIF解码器] 块 %u: 图像描述符\n", data->block_count);
            return parse_gif_image_descriptor(data, buffer, length);

        case GIF_BLOCK_EXTENSION:
            if (length >= 2) {
                uint8_t extension_type = buffer[1];
                switch (extension_type) {
                    case GIF_EXTENSION_GRAPHIC_CONTROL:
                        LANG_PRINT("[GIF decoder] Block %u: Graphic control extension\n", "[GIF解码器] 块 %u: 图形控制扩展\n", data->block_count);
                        return parse_gif_graphic_control_extension(data, buffer, length);
                    case GIF_EXTENSION_COMMENT:
                        LANG_PRINT("[GIF decoder] Block %u: Comment extension\n", "[GIF解码器] 块 %u: 注释扩展\n", data->block_count);
                        break;
                    case GIF_EXTENSION_PLAIN_TEXT:
                        LANG_PRINT("[GIF decoder] Block %u: Plain text extension\n", "[GIF解码器] 块 %u: 纯文本扩展\n", data->block_count);
                        break;
                    case GIF_EXTENSION_APPLICATION:
                        LANG_PRINT("[GIF decoder] Block %u: Application extension\n", "[GIF解码器] 块 %u: 应用扩展\n", data->block_count);
                        break;
                    default:
                        LANG_PRINT("[GIF decoder] Block %u: Unknown extension type 0x%02X\n",
                                   "[GIF解码器] 块 %u: 未知扩展类型 0x%02X\n",
                                   data->block_count, extension_type);
                }
                data->extension_count++;
            }
            break;

        case GIF_BLOCK_TRAILER:
            LANG_PRINT("[GIF decoder] Block %u: File trailer (end)\n", "[GIF解码器] 块 %u: 文件结束符\n", data->block_count);
            // 文件结束符，状态机将处理状态转换
            return true;

        default:
            LANG_PRINT("[GIF decoder] Block %u: Unknown block type 0x%02X\n", "[GIF解码器] 块 %u: 未知块类型 0x%02X\n", data->block_count, block_type);
    }

    return true;
}

// ============================================================================
// 状态处理函数实现
// ============================================================================

// 状态机映射表
static const GIFStateMachineEntry g_state_machine[] = {
    {GIF_STATE_HEADER, handle_gif_header},
    {GIF_STATE_SCREEN_DESC, handle_gif_screen_desc},
    {GIF_STATE_GLOBAL_COLOR_TABLE, handle_gif_global_color_table},
    {GIF_STATE_BLOCK_TYPE, handle_gif_block_type},
    {GIF_STATE_EXTENSION, handle_gif_extension},
    {GIF_STATE_IMAGE_DESC, handle_gif_image_desc},
    {GIF_STATE_IMAGE_DATA, handle_gif_image_data},
    {GIF_STATE_TRAILER, handle_gif_trailer},
    {GIF_STATE_ERROR, handle_gif_error},
};

// 获取状态处理函数
static GIFStateHandler get_state_handler(GIFDecoderState state) {
    for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
        if (g_state_machine[i].state == state) {
            return g_state_machine[i].handler;
        }
    }
    return handle_gif_error;
}

// 处理GIF文件头状态
static bool handle_gif_header(GIFDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (buffer_size - *offset < 6) {
        data->bytes_needed = 6 - (buffer_size - *offset);
        return false; // 数据不足
    }

    if (!parse_gif_header(data, buffer + *offset, 6)) {
        LANG_PRINT_SIMPLE("[GIF decoder] Error: Invalid GIF file header\n", "[GIF解码器] 错误：无效的GIF文件头\n");
        data->state = GIF_STATE_ERROR;
        return false;
    }

    *offset += 6;
    data->state = GIF_STATE_SCREEN_DESC;
    data->bytes_needed = 7;
    return true;
}

// 处理逻辑屏幕描述符状态
static bool handle_gif_screen_desc(GIFDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (buffer_size - *offset < 7) {
        data->bytes_needed = 7 - (buffer_size - *offset);
        return false; // 数据不足
    }

    if (!parse_gif_screen_descriptor(data, buffer + *offset, 7)) {
        LANG_PRINT_SIMPLE("[GIF decoder] Error: Invalid logical screen descriptor\n", "[GIF解码器] 错误：无效的逻辑屏幕描述符\n");
        data->state = GIF_STATE_ERROR;
        return false;
    }

    *offset += 7;

    // 检查是否需要全局颜色表
    if (data->has_global_color_table) {
        size_t color_table_size = data->global_color_table_size * 3;
        data->state = GIF_STATE_GLOBAL_COLOR_TABLE;
        data->bytes_needed = color_table_size;
        data->color_table_bytes_needed = color_table_size;
        data->data_received = 0;
    } else {
        // 不需要全局颜色表，直接进入块类型读取
        data->state = GIF_STATE_BLOCK_TYPE;
        data->bytes_needed = 1;
    }
    return true;
}

// 处理全局颜色表状态
static bool handle_gif_global_color_table(GIFDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    // 读取全局颜色表数据
    if (data->data_received < data->color_table_bytes_needed) {
        size_t bytes_to_copy = data->color_table_bytes_needed - data->data_received;
        if (bytes_to_copy > buffer_size - *offset) {
            bytes_to_copy = buffer_size - *offset;
        }

        memcpy(data->global_color_table + data->data_received,
               buffer + *offset, bytes_to_copy);
        *offset += bytes_to_copy;
        data->data_received += bytes_to_copy;

        if (data->data_received < data->color_table_bytes_needed) {
            // 颜色表数据还未完全接收
            data->bytes_needed = data->color_table_bytes_needed - data->data_received;
            return false;
        }
    }

    // 颜色表读取完成
    LANG_PRINT("[GIF decoder] Read global color table, size: %zu bytes\n",
              "[GIF解码器] 读取全局颜色表，大小: %zu 字节\n",
              data->color_table_bytes_needed);

    // 转换到块类型读取
    data->state = GIF_STATE_BLOCK_TYPE;
    data->bytes_needed = 1;
    data->data_received = 0;
    return true;
}

// 处理块类型读取状态
static bool handle_gif_block_type(GIFDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (buffer_size - *offset < 1) {
        data->bytes_needed = 1;
        return false; // 数据不足
    }

    data->current_block_type = buffer[*offset];
    *offset += 1;

    // 根据块类型转换到相应状态
    switch (data->current_block_type) {
        case GIF_BLOCK_IMAGE_DESCRIPTOR:
            data->state = GIF_STATE_IMAGE_DESC;
            data->bytes_needed = 10;
            break;

        case GIF_BLOCK_EXTENSION:
            data->state = GIF_STATE_EXTENSION;
            data->bytes_needed = 2;  // 至少需要扩展引入符和扩展类型
            data->data_received = 0;
            break;

        case GIF_BLOCK_TRAILER:
            data->state = GIF_STATE_TRAILER;
            data->bytes_needed = 1;
            break;

        default:
            LANG_PRINT("[GIF decoder] Unknown block type 0x%02X\n",
                      "[GIF解码器] 未知块类型 0x%02X\n",
                      data->current_block_type);
            // 跳过未知块类型，保持当前状态，继续读取下一个块类型
            data->bytes_needed = 1;
            break;
    }
    return true;
}

// 处理扩展块状态
static bool handle_gif_extension(GIFDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    // 处理扩展块
    if (data->data_received == 0) {
        // 首先读取扩展类型
        if (*offset + 2 > buffer_size) {
            data->bytes_needed = 2;
            return false;
        }

        uint8_t extension_type = buffer[*offset + 1];
        data->data_received = 2;  // 已经读取了2字节

        if (extension_type == GIF_EXTENSION_GRAPHIC_CONTROL) {
            // 图形控制扩展需要8字节
            data->bytes_needed = 8;
        } else {
            // 其他扩展，需要计算扩展块长度（扫描子块）
            size_t ext_offset = *offset + 2;
            while (ext_offset < buffer_size) {
                uint8_t subblock_size = buffer[ext_offset];
                ext_offset += 1;

                if (subblock_size == 0) break;

                if (ext_offset + subblock_size > buffer_size) {
                    // 子块数据不完整，回退到subblock_size位置
                    ext_offset -= 1;
                    break;
                }

                ext_offset += subblock_size;
            }

            if (ext_offset > buffer_size) {
                // 扩展块不完整，等待更多数据
                data->bytes_needed = ext_offset - *offset;
                return false;
            }

            data->bytes_needed = ext_offset - *offset;
        }
    }

    // 检查是否有足够数据解析扩展块
    if (data->bytes_needed > 0 && *offset + data->bytes_needed > buffer_size) {
        // 数据不足
        return false;
    }

    // 解析扩展块
    bool parse_success = false;
    if (data->bytes_needed >= 2 && buffer[*offset + 1] == GIF_EXTENSION_GRAPHIC_CONTROL) {
        // 图形控制扩展
        parse_success = parse_gif_graphic_control_extension(data, buffer + *offset, data->bytes_needed);
    } else {
        // 其他扩展，使用parse_gif_block
        parse_success = parse_gif_block(data, buffer + *offset, data->bytes_needed);
    }

    if (!parse_success) {
        LANG_PRINT_SIMPLE("[GIF decoder] Error: Failed to parse extension block\n",
                         "[GIF解码器] 错误：解析扩展块失败\n");
        data->state = GIF_STATE_ERROR;
        return false;
    }

    *offset += data->bytes_needed;
    data->extension_count++;

    // 扩展块处理完成，回到块类型读取
    data->state = GIF_STATE_BLOCK_TYPE;
    data->bytes_needed = 1;
    data->data_received = 0;
    return true;
}

// 处理图像描述符状态
static bool handle_gif_image_desc(GIFDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (buffer_size - *offset < 10) {
        data->bytes_needed = 10 - (buffer_size - *offset);
        return false; // 数据不足
    }

    if (!parse_gif_image_descriptor(data, buffer + *offset, 10)) {
        LANG_PRINT_SIMPLE("[GIF decoder] Error: Invalid image descriptor\n",
                         "[GIF解码器] 错误：无效的图像描述符\n");
        data->state = GIF_STATE_ERROR;
        return false;
    }

    *offset += 10;

    // 检查是否有局部颜色表
    if (data->has_local_color_table) {
        size_t local_color_table_size = data->local_color_table_size * 3;
        data->state = GIF_STATE_GLOBAL_COLOR_TABLE;  // 重用全局颜色表状态
        data->bytes_needed = local_color_table_size;
        data->color_table_bytes_needed = local_color_table_size;
        data->data_received = 0;
    } else {
        // 没有局部颜色表，进入图像数据处理
        data->state = GIF_STATE_IMAGE_DATA;
        data->bytes_needed = 1;  // LZW最小代码大小
        data->data_received = 0;
        data->subblock_size = 0;
    }
    return true;
}

// 处理图像数据状态
static bool handle_gif_image_data(GIFDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    // 处理图像数据 (LZW压缩数据)
    if (data->data_received == 0) {
        // 读取LZW最小代码大小
        if (*offset + 1 > buffer_size) {
            data->bytes_needed = 1;
            return false;
        }

        data->lzw_min_code_size = buffer[*offset];
        *offset += 1;
        data->data_received = 1;
        data->bytes_needed = 0;  // 子块结构是可变长度的
    }

    // 处理图像数据子块
    while (*offset < buffer_size) {
        if (data->subblock_size == 0) {
            // 需要读取子块大小
            if (*offset + 1 > buffer_size) {
                data->bytes_needed = 1;
                return false;
            }

            data->subblock_size = buffer[*offset];
            *offset += 1;

            if (data->subblock_size == 0) {
                // 子块大小为0表示图像数据结束
                LANG_PRINT_SIMPLE("[GIF decoder] Image data block processing complete\n",
                                 "[GIF解码器] 图像数据块处理完成\n");
                data->state = GIF_STATE_BLOCK_TYPE;
                data->bytes_needed = 1;
                data->data_received = 0;
                data->subblock_size = 0;
                return true;
            }
        }

        // 读取子块数据
        if (*offset + data->subblock_size > buffer_size) {
            // 子块数据不完整
            data->bytes_needed = data->subblock_size;
            return false;
        }

        // 跳过子块数据 (实际实现需要解析LZW压缩数据)
        *offset += data->subblock_size;
        data->subblock_size = 0;
    }

    return true;
}

// 处理文件结束符状态
static bool handle_gif_trailer(GIFDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (buffer_size - *offset < 1) {
        data->bytes_needed = 1;
        return false; // 数据不足
    }

    if (!parse_gif_block(data, buffer + *offset, 1)) {
        LANG_PRINT_SIMPLE("[GIF decoder] Error: Invalid file trailer\n",
                         "[GIF解码器] 错误：无效的文件结束符\n");
        data->state = GIF_STATE_ERROR;
        return false;
    }

    *offset += 1;
    LANG_PRINT_SIMPLE("[GIF decoder] GIF file trailer detected\n",
                     "[GIF解码器] 检测到GIF文件结束符\n");
    // 文件结束，设置offset为buffer_size以跳出主循环
    *offset = buffer_size;
    return true;
}

// 处理错误状态
static bool handle_gif_error(GIFDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("[GIF decoder] Error state encountered\n",
                     "[GIF解码器] 遇到错误状态\n");
    return false;
}

// ============================================================================
// 主解码函数
// ============================================================================

// GIF解码函数
static size_t gif_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    GIFDecoderData* gif_data = (GIFDecoderData*)decoder->private_data;

    // 更新统计
    gif_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(gif_data, gif_data->buffer_size + length, decoder->mem_category);
    if (gif_data->buffer_capacity < gif_data->buffer_size + length) {
        return 0;
    }

    memcpy(gif_data->buffer + gif_data->buffer_size, data, length);
    gif_data->buffer_size += length;

    // 解析GIF数据
    size_t offset = 0;
    size_t processed = 0;

    // 状态机解析
    while (offset < gif_data->buffer_size) {
        // 检查当前状态需要的数据是否足够
        if (gif_data->bytes_needed > 0 && offset + gif_data->bytes_needed > gif_data->buffer_size) {
            // 数据不足，等待更多数据
            break;
        }

        // 获取当前状态的处理函数
        GIFStateHandler handler = get_state_handler(gif_data->state);
        if (!handler) {
            LANG_PRINT("[GIF decoder] Error: No handler for state %d\n",
                      "[GIF解码器] 错误：状态 %d 没有处理函数\n",
                      gif_data->state);
            gif_data->state = GIF_STATE_ERROR;
            return 0;
        }

        // 调用状态处理函数
        bool success = handler(gif_data, gif_data->buffer, gif_data->buffer_size, &offset);

        if (!success) {
            if (gif_data->state == GIF_STATE_ERROR) {
                // 处理函数已将状态设置为错误
                return 0;
            }
            // 处理函数返回false但状态不是错误（通常是数据不足）
            break;
        }

        // 更新已处理的偏移量
        processed = offset;
    }

    // 移除已处理的数据
    if (processed > 0) {
        size_t remaining = gif_data->buffer_size - processed;
        if (remaining > 0) {
            memmove(gif_data->buffer, gif_data->buffer + processed, remaining);
        }
        gif_data->buffer_size = remaining;
    }

    LANG_PRINT("[GIF decoder] Processed %zu bytes, total %zu bytes, blocks: %u, images: %u, extensions: %u, is_final: %d\n",
               "[GIF解码器] 处理 %zu 字节，累计 %zu 字节，块数: %u，图像数: %u，扩展数: %u，是否结束: %d\n",
               length, gif_data->total_bytes, gif_data->block_count,
               gif_data->image_count, gif_data->extension_count, is_final);

    // 如果看到文件结束符或is_final为true，返回解码数据
    if (is_final && gif_data->state == GIF_STATE_TRAILER && gif_data->width > 0 && gif_data->height > 0) {
        // 模拟解码：生成简单的GIF图像
        size_t image_size = gif_data->width * gif_data->height;
        if (gif_data->has_transparency) {
            image_size *= 4;  // RGBA
        } else {
            image_size *= 3;  // RGB
        }

        if (output_capacity >= image_size) {
            for (size_t i = 0; i < image_size && i < output_capacity; i++) {
                output_buffer[i] = (uint8_t)(i % 256);  // 简单的测试模式
            }
            LANG_PRINT("[GIF decoder] Decoding completed, image dimensions: %dx%d, output size: %zu\n",
                       "[GIF解码器] 完成解码，图像尺寸: %dx%d，输出大小: %zu\n",
                       gif_data->width, gif_data->height, image_size);
            return image_size;
        }
    }

    return 0;  // 流式处理中，等待更多数据
}

// 获取协议名称
static const char* gif_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    GIFDecoderData* data = (GIFDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void gif_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        GIFDecoderData* data = (GIFDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}
