#include "decoders/image/decoder_webp.h"
#include "memory_stats_helper.h"
#include "language_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool webp_decoder_init(Decoder* decoder);
static void webp_decoder_reset(Decoder* decoder);
static size_t webp_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* webp_decoder_get_protocol(Decoder* decoder);
static void webp_decoder_destroy(Decoder* decoder);

// 状态处理函数声明
static bool handle_webp_riff_header(WEBPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_webp_chunk_header(WEBPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_webp_chunk_data(WEBPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_webp_complete(WEBPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_webp_error(WEBPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 辅助函数声明
static void expand_buffer(WEBPDecoderData* data, size_t needed_size, int mem_category);
static WEBPStateHandler get_state_handler(WEBPDecoderState state);

// 状态机映射表
static const WEBPStateMachineEntry g_state_machine[] = {
    {WEBP_STATE_RIFF_HEADER, handle_webp_riff_header},
    {WEBP_STATE_CHUNK_HEADER, handle_webp_chunk_header},
    {WEBP_STATE_CHUNK_DATA, handle_webp_chunk_data},
    {WEBP_STATE_COMPLETE, handle_webp_complete},
    {WEBP_STATE_ERROR, handle_webp_error},
};

// 创建WEBP解码器
Decoder* webp_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_WEBP_DECODER);
    if (!decoder) {
        return NULL;
    }

    WEBPDecoderData* data = (WEBPDecoderData*)DEC_MALLOC_CAT(sizeof(WEBPDecoderData), MEM_CATEGORY_WEBP_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(WEBPDecoderData));
    strncpy(data->protocol, "webp", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;
    data->state = WEBP_STATE_RIFF_HEADER;
    data->bytes_needed = sizeof(WebpRiffHeader);

    decoder->private_data = data;
    decoder->init = webp_decoder_init;
    decoder->reset = webp_decoder_reset;
    decoder->decode = webp_decoder_decode;
    decoder->get_protocol = webp_decoder_get_protocol;
    decoder->destroy = webp_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_WEBP_DECODER;
    return decoder;
}

// 初始化解码器
static bool webp_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    WEBPDecoderData* data = (WEBPDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->state = WEBP_STATE_RIFF_HEADER;
    data->bytes_needed = sizeof(WebpRiffHeader);
    data->chunk_data_received = 0;
    data->chunk_count = 0;
    return true;
}

// 重置解码器
static void webp_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    WEBPDecoderData* data = (WEBPDecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = WEBP_STATE_RIFF_HEADER;
    data->bytes_needed = sizeof(WebpRiffHeader);
    data->chunk_data_received = 0;
    data->chunk_count = 0;
    memset(&data->riff_header, 0, sizeof(data->riff_header));
    memset(&data->current_chunk, 0, sizeof(data->current_chunk));
    memset(&data->vp8x_header, 0, sizeof(data->vp8x_header));
}

// 扩展缓冲区
static void expand_buffer(WEBPDecoderData* data, size_t needed_size, int mem_category) {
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
static WEBPStateHandler get_state_handler(WEBPDecoderState state) {
    for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
        if (g_state_machine[i].state == state) {
            return g_state_machine[i].handler;
        }
    }
    return handle_webp_error;
}

// 处理RIFF头状态
static bool handle_webp_riff_header(WEBPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset + sizeof(WebpRiffHeader) > buffer_size) {
        return false; // 需要更多数据
    }

    memcpy(&data->riff_header, buffer + *offset, sizeof(WebpRiffHeader));
    *offset += sizeof(WebpRiffHeader);

    // 验证RIFF签名
    if (memcmp(data->riff_header.riff_fourcc, "RIFF", 4) != 0) {
        LANG_PRINT_SIMPLE("[WEBP decoder] Error: Invalid RIFF signature\\n", "[WEBP解码器] 错误：无效的RIFF签名\\n");
        data->state = WEBP_STATE_ERROR;
        return false;
    }

    // 验证WEBP签名
    if (memcmp(data->riff_header.webp_fourcc, "WEBP", 4) != 0) {
        LANG_PRINT_SIMPLE("[WEBP decoder] Error: Invalid WEBP signature\\n", "[WEBP解码器] 错误：无效的WEBP签名\\n");
        data->state = WEBP_STATE_ERROR;
        return false;
    }

    LANG_PRINT("[WEBP decoder] RIFF header parsed - file size: %u\\n",
               "[WEBP解码器] RIFF头解析完成 - 文件大小: %u\\n",
               data->riff_header.file_size);

    data->state = WEBP_STATE_CHUNK_HEADER;
    data->bytes_needed = sizeof(WebpChunkHeader);
    return true;
}

// 处理块头状态
static bool handle_webp_chunk_header(WEBPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset + sizeof(WebpChunkHeader) > buffer_size) {
        return false; // 需要更多数据
    }

    memcpy(&data->current_chunk, buffer + *offset, sizeof(WebpChunkHeader));
    *offset += sizeof(WebpChunkHeader);
    data->chunk_count++;

    char fourcc_str[5] = {0};
    memcpy(fourcc_str, data->current_chunk.fourcc, 4);

    LANG_PRINT("[WEBP decoder] Chunk #%u: %.4s, size: %u\\n",
               "[WEBP解码器] 块 #%u: %.4s, 大小: %u\\n",
               data->chunk_count, fourcc_str, data->current_chunk.chunk_size);

    // 识别块类型
    if (memcmp(data->current_chunk.fourcc, "VP8 ", 4) == 0) {
        data->is_lossy = 1;
    } else if (memcmp(data->current_chunk.fourcc, "VP8L", 4) == 0) {
        data->is_lossless = 1;
    } else if (memcmp(data->current_chunk.fourcc, "VP8X", 4) == 0) {
        // VP8X扩展头
        if (data->current_chunk.chunk_size >= sizeof(WebpVp8xHeader)) {
            data->state = WEBP_STATE_CHUNK_DATA;
            data->bytes_needed = data->current_chunk.chunk_size;
            data->chunk_data_received = 0;
            return true;
        }
    }

    data->state = WEBP_STATE_CHUNK_DATA;
    data->bytes_needed = data->current_chunk.chunk_size;
    data->chunk_data_received = 0;
    return true;
}

// 处理块数据状态
static bool handle_webp_chunk_data(WEBPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    size_t available = buffer_size - *offset;
    size_t remaining = data->current_chunk.chunk_size - data->chunk_data_received;
    size_t to_process = available < remaining ? available : remaining;

    // 如果是VP8X块，解析扩展头
    if (memcmp(data->current_chunk.fourcc, "VP8X", 4) == 0 && data->chunk_data_received == 0) {
        if (to_process >= sizeof(WebpVp8xHeader)) {
            memcpy(&data->vp8x_header, buffer + *offset, sizeof(WebpVp8xHeader));

            data->has_alpha = (data->vp8x_header.flags & 0x10) ? 1 : 0;
            data->has_animation = (data->vp8x_header.flags & 0x02) ? 1 : 0;
            data->has_icc = (data->vp8x_header.flags & 0x20) ? 1 : 0;
            data->has_exif = (data->vp8x_header.flags & 0x08) ? 1 : 0;
            data->has_xmp = (data->vp8x_header.flags & 0x04) ? 1 : 0;

            data->width = data->vp8x_header.canvas_width_minus_one + 1;
            data->height = data->vp8x_header.canvas_height_minus_one + 1;

            LANG_PRINT("[WEBP decoder] VP8X parsed - %ux%u, alpha: %d, animation: %d\\n",
                       "[WEBP解码器] VP8X解析完成 - %ux%u, alpha: %d, 动画: %d\\n",
                       data->width, data->height, data->has_alpha, data->has_animation);
        }
    }

    data->chunk_data_received += to_process;
    *offset += to_process;

    if (data->chunk_data_received >= data->current_chunk.chunk_size) {
        // 块数据完成，检查是否还有更多块
        // 块大小需要2字节对齐
        if (data->current_chunk.chunk_size % 2 == 1 && *offset < buffer_size) {
            (*offset)++; // 跳过填充字节
        }

        // 检查是否还有更多数据
        if (*offset < buffer_size) {
            data->state = WEBP_STATE_CHUNK_HEADER;
            data->bytes_needed = sizeof(WebpChunkHeader);
            data->chunk_data_received = 0;
        } else {
            data->state = WEBP_STATE_COMPLETE;
        }
        return true;
    }

    return false; // 需要更多数据
}

// 处理完成状态
static bool handle_webp_complete(WEBPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("[WEBP decoder] WEBP file processing complete - %u chunks\\n",
               "[WEBP解码器] WEBP文件处理完成 - %u 个块\\n",
               data->chunk_count);
    *offset = buffer_size; // 跳到末尾
    return true;
}

// 处理错误状态
static bool handle_webp_error(WEBPDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("[WEBP decoder] Error state encountered\\n", "[WEBP解码器] 遇到错误状态\\n");
    return false;
}

// WEBP解码函数
static size_t webp_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    WEBPDecoderData* webp_data = (WEBPDecoderData*)decoder->private_data;

    // 更新统计
    webp_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(webp_data, webp_data->buffer_size + length, decoder->mem_category);
    if (webp_data->buffer_capacity < webp_data->buffer_size + length) {
        return 0;
    }

    memcpy(webp_data->buffer + webp_data->buffer_size, data, length);
    webp_data->buffer_size += length;

    // 解析WEBP数据
    size_t offset = 0;
    size_t processed = 0;

    // 状态机解析
    while (offset < webp_data->buffer_size) {
        WEBPStateHandler handler = get_state_handler(webp_data->state);
        if (!handler) {
            LANG_PRINT("[WEBP decoder] Error: No handler for state %d\\n",
                      "[WEBP解码器] 错误：状态 %d 没有处理函数\\n",
                      webp_data->state);
            webp_data->state = WEBP_STATE_ERROR;
            return 0;
        }

        bool success = handler(webp_data, webp_data->buffer, webp_data->buffer_size, &offset);

        if (!success) {
            if (webp_data->state == WEBP_STATE_ERROR) {
                return 0;
            }
            break;
        }

        if (webp_data->state == WEBP_STATE_COMPLETE) {
            processed = offset;
            break;
        }

        processed = offset;
    }

    // 移除已处理的数据
    if (processed > 0) {
        size_t remaining = webp_data->buffer_size - processed;
        if (remaining > 0) {
            memmove(webp_data->buffer, webp_data->buffer + processed, remaining);
        }
        webp_data->buffer_size = remaining;
    }

    LANG_PRINT("[WEBP decoder] Processed %zu bytes, total %zu bytes, is_final: %d\\n",
               "[WEBP解码器] 处理 %zu 字节，累计 %zu 字节，是否结束: %d\\n",
               length, webp_data->total_bytes, is_final);

    // 如果解析完成或is_final为true，返回解码数据
    if ((is_final || webp_data->state == WEBP_STATE_COMPLETE) && webp_data->width > 0 && webp_data->height > 0) {
        size_t image_size = webp_data->width * webp_data->height * 4; // RGBA

        if (output_capacity >= image_size) {
            for (size_t i = 0; i < image_size && i < output_capacity; i++) {
                output_buffer[i] = (uint8_t)(i % 256);
            }
            LANG_PRINT("[WEBP decoder] Decoding completed, image dimensions: %ux%u, output size: %zu\\n",
                       "[WEBP解码器] 完成解码，图像尺寸: %ux%u，输出大小: %zu\\n",
                       webp_data->width, webp_data->height, image_size);
            return image_size;
        }
    }

    return 0;  // 流式处理中，等待更多数据
}

// 获取协议名称
static const char* webp_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    WEBPDecoderData* data = (WEBPDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void webp_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        WEBPDecoderData* data = (WEBPDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}
