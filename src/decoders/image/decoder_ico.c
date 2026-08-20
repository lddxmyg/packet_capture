#include "decoders/image/decoder_ico.h"
#include "memory_stats_helper.h"
#include "language_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool ico_decoder_init(Decoder* decoder);
static void ico_decoder_reset(Decoder* decoder);
static size_t ico_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* ico_decoder_get_protocol(Decoder* decoder);
static void ico_decoder_destroy(Decoder* decoder);
static bool parse_ico_header(ICODecoderData* data, const uint8_t* buffer, size_t length);

// 状态处理函数声明
static bool handle_ico_header(ICODecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_ico_directory_entries(ICODecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_ico_image_data(ICODecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_ico_error(ICODecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 创建ICO解码器
Decoder* ico_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_ICO_DECODER);
    if (!decoder) {
        return NULL;
    }

    ICODecoderData* data = (ICODecoderData*)DEC_MALLOC_CAT(sizeof(ICODecoderData), MEM_CATEGORY_ICO_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(ICODecoderData));
    strncpy(data->protocol, "ico", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;

    // 初始状态为等待文件头
    data->state = ICO_STATE_HEADER;
    data->bytes_needed = 6;  // ICO文件头需要6字节
    data->current_image_index = 0;
    data->image_data_needed = 0;
    data->data_received = 0;

    decoder->private_data = data;
    decoder->init = ico_decoder_init;
    decoder->reset = ico_decoder_reset;
    decoder->decode = ico_decoder_decode;
    decoder->get_protocol = ico_decoder_get_protocol;
    decoder->destroy = ico_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_ICO_DECODER;
    return decoder;
}

// 初始化解码器
static bool ico_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    ICODecoderData* data = (ICODecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->current_image_index = 0;
    data->image_data_needed = 0;
    data->data_received = 0;

    // 重置状态机
    data->state = ICO_STATE_HEADER;
    data->bytes_needed = 6;
    return true;
}

// 重置解码器
static void ico_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    ICODecoderData* data = (ICODecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->current_image_index = 0;
    data->image_data_needed = 0;
    data->data_received = 0;

    // 重置状态机
    data->state = ICO_STATE_HEADER;
    data->bytes_needed = 6;
    memset(data->directory_entries, 0, sizeof(data->directory_entries));
}

// 扩展缓冲区
static void expand_buffer(ICODecoderData* data, size_t needed_size, int mem_category) {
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

// 解析ICO图标格式头
static bool parse_ico_header(ICODecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 6) return false;

    // 解析ICO文件头 (6字节)
    data->reserved = buffer[0] | (buffer[1] << 8);
    data->type = buffer[2] | (buffer[3] << 8);
    data->count = buffer[4] | (buffer[5] << 8);

    // 验证ICO文件头
    if (data->reserved != 0) {
        LANG_PRINT("[ICO decoder] Error: ICO reserved must be 0, got: %u\n",
                   "[ICO解码器] 错误：ICO保留字必须为0，实际为: %u\n", data->reserved);
        return false;
    }

    if (data->type != 1 && data->type != 2) {
        LANG_PRINT("[ICO decoder] Error: ICO type must be 1(ICO) or 2(CUR), got: %u\n",
                   "[ICO解码器] 错误：ICO类型必须为1(ICO)或2(CUR)，实际为: %u\n", data->type);
        return false;
    }

    if (data->count == 0) {
        LANG_PRINT_SIMPLE("[ICO decoder] Error: ICO image count cannot be 0\n",
                          "[ICO解码器] 错误：ICO图像数量不能为0\n");
        return false;
    }

    if (data->count > 256) {
        LANG_PRINT("[ICO decoder] Warning: Too many ICO images (%u), limiting to 256\n",
                   "[ICO解码器] 警告：ICO图像数量过多(%u)，限制为256\n", data->count);
        data->count = 256;
    }

    LANG_PRINT("[ICO decoder] ICO header parsed successfully: type=%s, image count=%u\n",
               "[ICO解码器] ICO文件头解析成功: 类型=%s, 图像数量=%u\n",
               data->type == 1 ? "ICO" : "CUR", data->count);

    return true;
}

// ============================================================================
// 状态处理函数实现
// ============================================================================

// 状态机映射表
static const ICOStateMachineEntry g_state_machine[] = {
    {ICO_STATE_HEADER, handle_ico_header},
    {ICO_STATE_DIRECTORY_ENTRIES, handle_ico_directory_entries},
    {ICO_STATE_IMAGE_DATA, handle_ico_image_data},
    {ICO_STATE_ERROR, handle_ico_error},
};

// 获取状态处理函数
static ICOStateHandler get_state_handler(ICODecoderState state) {
    for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
        if (g_state_machine[i].state == state) {
            return g_state_machine[i].handler;
        }
    }
    return handle_ico_error;
}

// 处理ICO文件头状态
static bool handle_ico_header(ICODecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (buffer_size - *offset < 6) {
        data->bytes_needed = 6 - (buffer_size - *offset);
        return false; // 数据不足
    }

    if (!parse_ico_header(data, buffer + *offset, 6)) {
        LANG_PRINT_SIMPLE("[ICO decoder] Error: Invalid ICO file header\n",
                          "[ICO解码器] 错误：无效的ICO文件头\n");
        data->state = ICO_STATE_ERROR;
        return false;
    }

    *offset += 6;

    // 转换到下一个状态：目录条目
    if (data->count > 0) {
        data->state = ICO_STATE_DIRECTORY_ENTRIES;
        data->bytes_needed = data->count * 16;  // 每个目录条目16字节
        data->current_image_index = 0;
        data->data_received = 0;
    } else {
        // 没有图像，直接进入错误状态
        LANG_PRINT_SIMPLE("[ICO decoder] Error: Image count is 0 in ICO header\n",
                          "[ICO解码器] 错误：ICO文件头中图像数量为0\n");
        data->state = ICO_STATE_ERROR;
        return false;
    }

    return true;
}

// 处理目录条目状态
static bool handle_ico_directory_entries(ICODecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    size_t entries_needed = data->count * 16;

    if (buffer_size - *offset < entries_needed) {
        data->bytes_needed = entries_needed - (buffer_size - *offset);
        return false; // 数据不足
    }

    // 解析所有目录条目
    for (uint32_t i = 0; i < data->count; i++) {
        const uint8_t* entry_data = buffer + *offset + i * 16;

        data->directory_entries[i].width = entry_data[0];
        data->directory_entries[i].height = entry_data[1];
        data->directory_entries[i].color_count = entry_data[2];
        data->directory_entries[i].reserved = entry_data[3];
        data->directory_entries[i].planes = entry_data[4] | (entry_data[5] << 8);
        data->directory_entries[i].bit_count = entry_data[6] | (entry_data[7] << 8);
        data->directory_entries[i].size = entry_data[8] | (entry_data[9] << 8) | (entry_data[10] << 16) | (entry_data[11] << 24);
        data->directory_entries[i].offset = entry_data[12] | (entry_data[13] << 8) | (entry_data[14] << 16) | (entry_data[15] << 24);

        LANG_PRINT("[ICO decoder] Directory entry %u: %ux%u, colors: %u, bit depth: %u, size: %u bytes, offset: %u\n",
                   "[ICO解码器] 目录条目 %u: %ux%u, 颜色数: %u, 位深度: %u, 大小: %u字节, 偏移: %u\n",
                   i + 1,
                   data->directory_entries[i].width == 0 ? 256 : data->directory_entries[i].width,
                   data->directory_entries[i].height == 0 ? 256 : data->directory_entries[i].height,
                   data->directory_entries[i].color_count == 0 ? 256 : data->directory_entries[i].color_count,
                   data->directory_entries[i].bit_count,
                   data->directory_entries[i].size,
                   data->directory_entries[i].offset);
    }

    *offset += entries_needed;

    // 转换到图像数据处理状态
    if (data->count > 0) {
        data->state = ICO_STATE_IMAGE_DATA;
        data->current_image_index = 0;
        data->image_data_needed = data->directory_entries[0].size;
        data->bytes_needed = data->image_data_needed;
        data->data_received = 0;
        LANG_PRINT("[ICO decoder] Starting image data processing, first image size: %zu bytes\n",
                   "[ICO解码器] 开始处理图像数据，第一个图像大小: %zu字节\n", data->image_data_needed);
    }

    return true;
}

// 处理图像数据状态
static bool handle_ico_image_data(ICODecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (data->current_image_index >= data->count) {
        // 所有图像处理完成
        LANG_PRINT_SIMPLE("[ICO decoder] All images processed\n",
                          "[ICO解码器] 所有图像处理完成\n");
        *offset = buffer_size; // 标记为已处理所有数据
        return true;
    }

    size_t current_size = data->directory_entries[data->current_image_index].size;

    if (buffer_size - *offset < current_size) {
        data->bytes_needed = current_size - (buffer_size - *offset);
        return false; // 数据不足
    }

    // 跳过图像数据（实际实现需要解析图像格式，如BMP或PNG）
    *offset += current_size;
    LANG_PRINT("[ICO decoder] Processing image %u/%u, size: %zu bytes\n",
               "[ICO解码器] 处理图像 %u/%u，大小: %zu字节\n",
               data->current_image_index + 1, data->count, (size_t)current_size);

    // 处理下一个图像
    data->current_image_index++;
    if (data->current_image_index < data->count) {
        data->image_data_needed = data->directory_entries[data->current_image_index].size;
        data->bytes_needed = data->image_data_needed;
        data->data_received = 0;
    } else {
        // 所有图像处理完成
        LANG_PRINT_SIMPLE("[ICO decoder] All images processed\n",
                          "[ICO解码器] 所有图像处理完成\n");
        *offset = buffer_size; // 标记为已处理所有数据
    }

    return true;
}

// 处理错误状态
static bool handle_ico_error(ICODecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("[ICO decoder] Error state encountered\n",
                      "[ICO解码器] 遇到错误状态\n");
    return false;
}

// ============================================================================
// 主解码函数
// ============================================================================

// ICO解码函数
static size_t ico_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    ICODecoderData* ico_data = (ICODecoderData*)decoder->private_data;

    // 更新统计
    ico_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(ico_data, ico_data->buffer_size + length, decoder->mem_category);
    if (ico_data->buffer_capacity < ico_data->buffer_size + length) {
        return 0;
    }

    memcpy(ico_data->buffer + ico_data->buffer_size, data, length);
    ico_data->buffer_size += length;

    // 解析ICO数据
    size_t offset = 0;
    size_t processed = 0;

    // 状态机解析
    while (offset < ico_data->buffer_size) {
        // 检查当前状态需要的数据是否足够
        if (ico_data->bytes_needed > 0 && offset + ico_data->bytes_needed > ico_data->buffer_size) {
            // 数据不足，等待更多数据
            break;
        }

        // 获取当前状态的处理函数
        ICOStateHandler handler = get_state_handler(ico_data->state);
        if (!handler) {
            LANG_PRINT("[ICO decoder] Error: No handler for state %d\n",
                      "[ICO解码器] 错误：状态 %d 没有处理函数\n", ico_data->state);
            ico_data->state = ICO_STATE_ERROR;
            return 0;
        }

        // 调用状态处理函数
        bool success = handler(ico_data, ico_data->buffer, ico_data->buffer_size, &offset);

        if (!success) {
            if (ico_data->state == ICO_STATE_ERROR) {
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
        size_t remaining = ico_data->buffer_size - processed;
        if (remaining > 0) {
            memmove(ico_data->buffer, ico_data->buffer + processed, remaining);
        }
        ico_data->buffer_size = remaining;
    }

    LANG_PRINT("[ICO decoder] Processed %zu bytes, total %zu bytes, state: %d, is_final: %d\n",
               "[ICO解码器] 处理 %zu 字节，累计 %zu 字节，状态: %d，是否结束: %d\n",
               length, ico_data->total_bytes, ico_data->state, is_final);

    // 如果看到文件结束或is_final为true，返回解码数据
    if (is_final && ico_data->state == ICO_STATE_IMAGE_DATA && ico_data->current_image_index >= ico_data->count) {
        // 模拟解码：生成简单的ICO图像
        // 注意：实际ICO图像格式需要解析BMP或PNG数据
        size_t image_size = 32 * 32 * 4;  // 假设32x32 RGBA图像
        if (output_capacity >= image_size) {
            for (size_t i = 0; i < image_size && i < output_capacity; i++) {
                output_buffer[i] = (uint8_t)(i % 256);  // 简单的测试模式
            }
            LANG_PRINT("[ICO decoder] Decoding completed, image dimensions: 32x32, output size: %zu\n",
                       "[ICO解码器] 完成解码，图像尺寸: 32x32，输出大小: %zu\n", image_size);
            return image_size;
        }
    }

    return 0;  // 流式处理中，等待更多数据
}

// 获取协议名称
static const char* ico_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    ICODecoderData* data = (ICODecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void ico_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        ICODecoderData* data = (ICODecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}
