#include "decoders/image/decoder_heic.h"
#include "memory_stats_helper.h"
#include "language_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool heic_decoder_init(Decoder* decoder);
static void heic_decoder_reset(Decoder* decoder);
static size_t heic_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* heic_decoder_get_protocol(Decoder* decoder);
static void heic_decoder_destroy(Decoder* decoder);

// 状态处理函数声明
static bool handle_heic_box_header(HEICDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_heic_box_data(HEICDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_heic_complete(HEICDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_heic_error(HEICDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 辅助函数
static void expand_buffer(HEICDecoderData* data, size_t needed_size, int mem_category);
static HEICStateHandler get_state_handler(HEICDecoderState state);
static uint32_t read_be32(const uint8_t* data);

// 状态机映射表
static const HEICStateMachineEntry g_state_machine[] = {
    {HEIC_STATE_BOX_HEADER, handle_heic_box_header},
    {HEIC_STATE_BOX_DATA, handle_heic_box_data},
    {HEIC_STATE_COMPLETE, handle_heic_complete},
    {HEIC_STATE_ERROR, handle_heic_error},
};

// 读取大端32位整数
static uint32_t read_be32(const uint8_t* data) {
    return ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
           ((uint32_t)data[2] << 8) | (uint32_t)data[3];
}

// 创建HEIC解码器
Decoder* heic_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_HEIC_DECODER);
    if (!decoder) {
        return NULL;
    }

    HEICDecoderData* data = (HEICDecoderData*)DEC_MALLOC_CAT(sizeof(HEICDecoderData), MEM_CATEGORY_HEIC_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(HEICDecoderData));
    strncpy(data->protocol, "heic", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;
    data->state = HEIC_STATE_BOX_HEADER;

    decoder->private_data = data;
    decoder->init = heic_decoder_init;
    decoder->reset = heic_decoder_reset;
    decoder->decode = heic_decoder_decode;
    decoder->get_protocol = heic_decoder_get_protocol;
    decoder->destroy = heic_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_HEIC_DECODER;
    return decoder;
}

// 初始化解码器
static bool heic_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    HEICDecoderData* data = (HEICDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->state = HEIC_STATE_BOX_HEADER;
    data->box_data_received = 0;
    data->box_count = 0;
    return true;
}

// 重置解码器
static void heic_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    HEICDecoderData* data = (HEICDecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = HEIC_STATE_BOX_HEADER;
    data->box_data_received = 0;
    data->box_count = 0;
    memset(&data->current_box, 0, sizeof(data->current_box));
}

// 扩展缓冲区
static void expand_buffer(HEICDecoderData* data, size_t needed_size, int mem_category) {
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
static HEICStateHandler get_state_handler(HEICDecoderState state) {
    for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
        if (g_state_machine[i].state == state) {
            return g_state_machine[i].handler;
        }
    }
    return handle_heic_error;
}

// 处理box头状态
static bool handle_heic_box_header(HEICDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset + 8 > buffer_size) {
        return false; // 需要更多数据
    }

    data->current_box.size = read_be32(buffer + *offset);
    memcpy(data->current_box.type, buffer + *offset + 4, 4);
    *offset += 8;
    data->box_count++;

    char type_str[5] = {0};
    memcpy(type_str, data->current_box.type, 4);

    LANG_PRINT("[HEIC decoder] Box #%u: %.4s, size: %u\\n",
               "[HEIC解码器] Box #%u: %.4s, 大小: %u\\n",
               data->box_count, type_str, data->current_box.size);

    // 验证ftyp box
    if (data->box_count == 1) {
        if (memcmp(data->current_box.type, "ftyp", 4) != 0) {
            LANG_PRINT_SIMPLE("[HEIC decoder] Error: First box must be ftyp\\n",
                              "[HEIC解码器] 错误：第一个box必须是ftyp\\n");
            data->state = HEIC_STATE_ERROR;
            return false;
        }
        data->has_ftyp = 1;
    }

    // 识别box类型
    if (memcmp(data->current_box.type, "meta", 4) == 0) {
        data->has_meta = 1;
    } else if (memcmp(data->current_box.type, "mdat", 4) == 0) {
        data->has_mdat = 1;
    }

    data->state = HEIC_STATE_BOX_DATA;
    data->box_data_received = 0;
    return true;
}

// 处理box数据状态
static bool handle_heic_box_data(HEICDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    uint32_t box_data_size = data->current_box.size - 8; // 减去头部8字节
    size_t available = buffer_size - *offset;
    size_t remaining = box_data_size - data->box_data_received;
    size_t to_process = available < remaining ? available : remaining;

    // 如果是ftyp box，解析品牌信息
    if (memcmp(data->current_box.type, "ftyp", 4) == 0 && data->box_data_received == 0) {
        if (to_process >= 8) {
            memcpy(data->major_brand, buffer + *offset, 4);
            data->major_brand[4] = '\0';
            data->minor_version = read_be32(buffer + *offset + 4);

            LANG_PRINT("[HEIC decoder] ftyp parsed - brand: %.4s, version: %u\\n",
                       "[HEIC解码器] ftyp解析完成 - 品牌: %.4s, 版本: %u\\n",
                       data->major_brand, data->minor_version);

            // 验证是否为HEIC格式
            if (memcmp(data->major_brand, "heic", 4) != 0 &&
                memcmp(data->major_brand, "heix", 4) != 0 &&
                memcmp(data->major_brand, "mif1", 4) != 0) {
                LANG_PRINT("[HEIC decoder] Warning: Unexpected brand %.4s\\n",
                           "[HEIC解码器] 警告：意外的品牌 %.4s\\n",
                           data->major_brand);
            }
        }
    }

    data->box_data_received += to_process;
    *offset += to_process;

    if (data->box_data_received >= box_data_size) {
        // Box数据完成，检查是否还有更多box
        if (*offset < buffer_size) {
            data->state = HEIC_STATE_BOX_HEADER;
        } else {
            data->state = HEIC_STATE_COMPLETE;
        }
        return true;
    }

    return false; // 需要更多数据
}

// 处理完成状态
static bool handle_heic_complete(HEICDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("[HEIC decoder] HEIC file processing complete - %u boxes\\n",
               "[HEIC解码器] HEIC文件处理完成 - %u 个box\\n",
               data->box_count);
    *offset = buffer_size; // 跳到末尾
    return true;
}

// 处理错误状态
static bool handle_heic_error(HEICDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("[HEIC decoder] Error state encountered\\n", "[HEIC解码器] 遇到错误状态\\n");
    return false;
}

// HEIC解码函数
static size_t heic_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    HEICDecoderData* heic_data = (HEICDecoderData*)decoder->private_data;

    // 更新统计
    heic_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(heic_data, heic_data->buffer_size + length, decoder->mem_category);
    if (heic_data->buffer_capacity < heic_data->buffer_size + length) {
        return 0;
    }

    memcpy(heic_data->buffer + heic_data->buffer_size, data, length);
    heic_data->buffer_size += length;

    // 解析HEIC数据
    size_t offset = 0;
    size_t processed = 0;

    // 状态机解析
    while (offset < heic_data->buffer_size) {
        HEICStateHandler handler = get_state_handler(heic_data->state);
        if (!handler) {
            LANG_PRINT("[HEIC decoder] Error: No handler for state %d\\n",
                      "[HEIC解码器] 错误：状态 %d 没有处理函数\\n",
                      heic_data->state);
            heic_data->state = HEIC_STATE_ERROR;
            return 0;
        }

        bool success = handler(heic_data, heic_data->buffer, heic_data->buffer_size, &offset);

        if (!success) {
            if (heic_data->state == HEIC_STATE_ERROR) {
                return 0;
            }
            break;
        }

        if (heic_data->state == HEIC_STATE_COMPLETE) {
            processed = offset;
            break;
        }

        processed = offset;
    }

    // 移除已处理的数据
    if (processed > 0) {
        size_t remaining = heic_data->buffer_size - processed;
        if (remaining > 0) {
            memmove(heic_data->buffer, heic_data->buffer + processed, remaining);
        }
        heic_data->buffer_size = remaining;
    }

    LANG_PRINT("[HEIC decoder] Processed %zu bytes, total %zu bytes, is_final: %d\\n",
               "[HEIC解码器] 处理 %zu 字节，累计 %zu 字节，是否结束: %d\\n",
               length, heic_data->total_bytes, is_final);

    // 如果解析完成或is_final为true，返回解码数据
    if ((is_final || heic_data->state == HEIC_STATE_COMPLETE) && heic_data->has_ftyp) {
        // 模拟解码：假设1920x1080图像
        heic_data->width = 1920;
        heic_data->height = 1080;
        size_t image_size = heic_data->width * heic_data->height * 4; // RGBA

        if (output_capacity >= image_size) {
            for (size_t i = 0; i < image_size && i < output_capacity; i++) {
                output_buffer[i] = (uint8_t)(i % 256);
            }
            LANG_PRINT("[HEIC decoder] Decoding completed, image dimensions: %ux%u, output size: %zu\\n",
                       "[HEIC解码器] 完成解码，图像尺寸: %ux%u，输出大小: %zu\\n",
                       heic_data->width, heic_data->height, image_size);
            return image_size;
        }
    }

    return 0;  // 流式处理中，等待更多数据
}

// 获取协议名称
static const char* heic_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    HEICDecoderData* data = (HEICDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void heic_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        HEICDecoderData* data = (HEICDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}
