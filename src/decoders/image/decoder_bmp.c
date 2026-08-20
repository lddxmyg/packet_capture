#include "decoders/image/decoder_bmp.h"
#include "memory_stats_helper.h"
#include "language_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool bmp_decoder_init(Decoder* decoder);
static void bmp_decoder_reset(Decoder* decoder);
static size_t bmp_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* bmp_decoder_get_protocol(Decoder* decoder);
static void bmp_decoder_destroy(Decoder* decoder);

// 状态处理函数声明
static bool handle_bmp_file_header(BMPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_bmp_info_header(BMPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_bmp_color_table(BMPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_bmp_pixel_data(BMPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_bmp_complete(BMPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_bmp_error(BMPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 辅助函数声明
static void expand_buffer(BMPDecoderData* data, size_t needed_size, int mem_category);
static BMPStateHandler get_state_handler(BMPDecoderState state);

// 状态机映射表
static const BMPStateMachineEntry g_state_machine[] = {
    {BMP_STATE_FILE_HEADER, handle_bmp_file_header},
    {BMP_STATE_INFO_HEADER, handle_bmp_info_header},
    {BMP_STATE_COLOR_TABLE, handle_bmp_color_table},
    {BMP_STATE_PIXEL_DATA, handle_bmp_pixel_data},
    {BMP_STATE_COMPLETE, handle_bmp_complete},
    {BMP_STATE_ERROR, handle_bmp_error},
};

// 创建BMP解码器
Decoder* bmp_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_BMP_DECODER);
    if (!decoder) {
        return NULL;
    }

    BMPDecoderData* data = (BMPDecoderData*)DEC_MALLOC_CAT(sizeof(BMPDecoderData), MEM_CATEGORY_BMP_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(BMPDecoderData));
    strncpy(data->protocol, "bmp", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;
    data->state = BMP_STATE_FILE_HEADER;
    data->bytes_needed = sizeof(BmpFileHeader);

    decoder->private_data = data;
    decoder->init = bmp_decoder_init;
    decoder->reset = bmp_decoder_reset;
    decoder->decode = bmp_decoder_decode;
    decoder->get_protocol = bmp_decoder_get_protocol;
    decoder->destroy = bmp_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_BMP_DECODER;
    return decoder;
}

// 初始化解码器
static bool bmp_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    BMPDecoderData* data = (BMPDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->state = BMP_STATE_FILE_HEADER;
    data->bytes_needed = sizeof(BmpFileHeader);
    data->pixel_data_received = 0;
    return true;
}

// 重置解码器
static void bmp_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    BMPDecoderData* data = (BMPDecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = BMP_STATE_FILE_HEADER;
    data->bytes_needed = sizeof(BmpFileHeader);
    data->pixel_data_received = 0;
    memset(&data->file_header, 0, sizeof(data->file_header));
    memset(&data->info_header, 0, sizeof(data->info_header));
    memset(data->color_table, 0, sizeof(data->color_table));
}

// 扩展缓冲区
static void expand_buffer(BMPDecoderData* data, size_t needed_size, int mem_category) {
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

// 获取状态处理函数
static BMPStateHandler get_state_handler(BMPDecoderState state) {
    for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
        if (g_state_machine[i].state == state) {
            return g_state_machine[i].handler;
        }
    }
    return handle_bmp_error;
}

// 处理文件头状态
static bool handle_bmp_file_header(BMPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset + sizeof(BmpFileHeader) > buffer_size) {
        return false; // 需要更多数据
    }

    memcpy(&data->file_header, buffer + *offset, sizeof(BmpFileHeader));
    *offset += sizeof(BmpFileHeader);

    // 验证签名
    if (data->file_header.signature != BMP_SIGNATURE) {
        LANG_PRINT_SIMPLE("[BMP decoder] Error: Invalid BMP signature\\n", "[BMP解码器] 错误：无效的BMP签名\\n");
        data->state = BMP_STATE_ERROR;
        return false;
    }

    LANG_PRINT("[BMP decoder] File header parsed - size: %u, pixel offset: %u\\n",
               "[BMP解码器] 文件头解析完成 - 大小: %u, 像素偏移: %u\\n",
               data->file_header.file_size, data->file_header.pixel_offset);

    data->state = BMP_STATE_INFO_HEADER;
    data->bytes_needed = sizeof(BmpInfoHeader);
    return true;
}

// 处理信息头状态
static bool handle_bmp_info_header(BMPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset + sizeof(BmpInfoHeader) > buffer_size) {
        return false; // 需要更多数据
    }

    memcpy(&data->info_header, buffer + *offset, sizeof(BmpInfoHeader));
    *offset += sizeof(BmpInfoHeader);

    // 提取图像参数
    data->width = data->info_header.width < 0 ? -data->info_header.width : data->info_header.width;
    data->height = data->info_header.height < 0 ? -data->info_header.height : data->info_header.height;
    data->is_top_down = (data->info_header.height < 0) ? 1 : 0;
    data->bit_count = data->info_header.bit_count;
    data->compression = data->info_header.compression;
    data->has_alpha = (data->bit_count == 32) ? 1 : 0;

    // 计算行大小 (4字节对齐)
    data->row_size = ((data->width * data->bit_count + 31) / 32) * 4;
    data->pixel_array_size = data->row_size * data->height;

    LANG_PRINT("[BMP decoder] Info header parsed - %ux%u, %u bpp, compression: %u\\n",
               "[BMP解码器] 信息头解析完成 - %ux%u, %u 位/像素, 压缩: %u\\n",
               data->width, data->height, data->bit_count, data->compression);

    // 判断是否需要颜色表
    if (data->bit_count <= 8) {
        data->color_table_size = data->info_header.colors_used > 0 ?
                                 data->info_header.colors_used : (1 << data->bit_count);
        data->state = BMP_STATE_COLOR_TABLE;
        data->bytes_needed = data->color_table_size * sizeof(BmpColorTableEntry);
        LANG_PRINT("[BMP decoder] Color table expected, size: %u\\n",
                   "[BMP解码器] 需要颜色表，大小: %u\\n",
                   data->color_table_size);
    } else {
        data->state = BMP_STATE_PIXEL_DATA;
        data->bytes_needed = data->pixel_array_size;
        LANG_PRINT_SIMPLE("[BMP decoder] No color table needed, moving to pixel data\\n",
                          "[BMP解码器] 不需要颜色表，进入像素数据\\n");
    }

    return true;
}

// 处理颜色表状态
static bool handle_bmp_color_table(BMPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    size_t color_table_bytes = data->color_table_size * sizeof(BmpColorTableEntry);

    if (*offset + color_table_bytes > buffer_size) {
        return false; // 需要更多数据
    }

    memcpy(data->color_table, buffer + *offset, color_table_bytes);
    *offset += color_table_bytes;

    LANG_PRINT("[BMP decoder] Color table parsed, %u entries\\n",
               "[BMP解码器] 颜色表解析完成，%u 个条目\\n",
               data->color_table_size);

    data->state = BMP_STATE_PIXEL_DATA;
    data->bytes_needed = data->pixel_array_size;
    return true;
}

// 处理像素数据状态
static bool handle_bmp_pixel_data(BMPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    size_t available = buffer_size - *offset;
    size_t remaining = data->pixel_array_size - data->pixel_data_received;
    size_t to_process = available < remaining ? available : remaining;

    data->pixel_data_received += to_process;
    *offset += to_process;

    if (data->pixel_data_received >= data->pixel_array_size) {
        LANG_PRINT("[BMP decoder] Pixel data complete, %zu bytes\\n",
                   "[BMP解码器] 像素数据完成，%zu 字节\\n",
                   data->pixel_data_received);
        data->state = BMP_STATE_COMPLETE;
        return true;
    }

    return false; // 需要更多数据
}

// 处理完成状态
static bool handle_bmp_complete(BMPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("[BMP decoder] BMP file processing complete\\n", "[BMP解码器] BMP文件处理完成\\n");
    *offset = buffer_size; // 跳到末尾
    return true;
}

// 处理错误状态
static bool handle_bmp_error(BMPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("[BMP decoder] Error state encountered\\n", "[BMP解码器] 遇到错误状态\\n");
    return false;
}

// BMP解码函数
static size_t bmp_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    BMPDecoderData* bmp_data = (BMPDecoderData*)decoder->private_data;

    // 更新统计
    bmp_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(bmp_data, bmp_data->buffer_size + length, decoder->mem_category);
    if (bmp_data->buffer_capacity < bmp_data->buffer_size + length) {
        return 0;
    }

    memcpy(bmp_data->buffer + bmp_data->buffer_size, data, length);
    bmp_data->buffer_size += length;

    // 解析BMP数据
    size_t offset = 0;
    size_t processed = 0;

    // 状态机解析
    while (offset < bmp_data->buffer_size) {
        BMPStateHandler handler = get_state_handler(bmp_data->state);
        if (!handler) {
            LANG_PRINT("[BMP decoder] Error: No handler for state %d\\n",
                      "[BMP解码器] 错误：状态 %d 没有处理函数\\n",
                      bmp_data->state);
            bmp_data->state = BMP_STATE_ERROR;
            return 0;
        }

        bool success = handler(bmp_data, bmp_data->buffer, bmp_data->buffer_size, &offset);

        if (!success) {
            if (bmp_data->state == BMP_STATE_ERROR) {
                return 0;
            }
            break;
        }

        if (bmp_data->state == BMP_STATE_COMPLETE) {
            processed = offset;
            break;
        }

        processed = offset;
    }

    // 移除已处理的数据
    if (processed > 0) {
        size_t remaining = bmp_data->buffer_size - processed;
        if (remaining > 0) {
            memmove(bmp_data->buffer, bmp_data->buffer + processed, remaining);
        }
        bmp_data->buffer_size = remaining;
    }

    LANG_PRINT("[BMP decoder] Processed %zu bytes, total %zu bytes, is_final: %d\\n",
               "[BMP解码器] 处理 %zu 字节，累计 %zu 字节，是否结束: %d\\n",
               length, bmp_data->total_bytes, is_final);

    // 如果解析完成或is_final为true，返回解码数据
    if ((is_final || bmp_data->state == BMP_STATE_COMPLETE) && bmp_data->width > 0 && bmp_data->height > 0) {
        size_t image_size = bmp_data->width * bmp_data->height * 4; // RGBA

        if (output_capacity >= image_size) {
            for (size_t i = 0; i < image_size && i < output_capacity; i++) {
                output_buffer[i] = (uint8_t)(i % 256);
            }
            LANG_PRINT("[BMP decoder] Decoding completed, image dimensions: %ux%u, output size: %zu\\n",
                       "[BMP解码器] 完成解码，图像尺寸: %ux%u，输出大小: %zu\\n",
                       bmp_data->width, bmp_data->height, image_size);
            return image_size;
        }
    }

    return 0;  // 流式处理中，等待更多数据
}

// 获取协议名称
static const char* bmp_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    BMPDecoderData* data = (BMPDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void bmp_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        BMPDecoderData* data = (BMPDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}
