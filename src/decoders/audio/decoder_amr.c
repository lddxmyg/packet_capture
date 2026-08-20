#include "memory_stats_helper.h"
#include "language_mode.h"
#include "decoders/audio/decoder_amr.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool amr_decoder_init(Decoder* decoder);
static void amr_decoder_reset(Decoder* decoder);
static size_t amr_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                  bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* amr_decoder_get_protocol(Decoder* decoder);
static void amr_decoder_destroy(Decoder* decoder);

// 状态处理函数声明
static bool handle_amr_magic(AMRDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_amr_frame_header(AMRDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_amr_frame_data(AMRDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_amr_complete(AMRDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_amr_error(AMRDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 辅助函数
static void expand_buffer(AMRDecoderData* data, size_t needed_size, int mem_category);
static AMRStateHandler get_state_handler(AMRDecoderState state);

// 状态机映射表
static const AMRStateMachineEntry g_state_machine[] = {
    {AMR_STATE_MAGIC, handle_amr_magic},
    {AMR_STATE_FRAME_HEADER, handle_amr_frame_header},
    {AMR_STATE_FRAME_DATA, handle_amr_frame_data},
    {AMR_STATE_COMPLETE, handle_amr_complete},
    {AMR_STATE_ERROR, handle_amr_error},
};

// 创建AMR解码器
Decoder* amr_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_AMR_DECODER);
    if (!decoder) {
        return NULL;
    }

    AMRDecoderData* data = (AMRDecoderData*)DEC_MALLOC_CAT(sizeof(AMRDecoderData), MEM_CATEGORY_AMR_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(AMRDecoderData));
    strncpy(data->protocol, "amr", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;
    data->state = AMR_STATE_MAGIC;

    decoder->private_data = data;
    decoder->init = amr_decoder_init;
    decoder->reset = amr_decoder_reset;
    decoder->decode = amr_decoder_decode;
    decoder->get_protocol = amr_decoder_get_protocol;
    decoder->destroy = amr_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_AMR_DECODER;
    return decoder;
}

// 初始化解码器
static bool amr_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    AMRDecoderData* data = (AMRDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->state = AMR_STATE_MAGIC;
    data->frame_data_received = 0;
    data->frame_count = 0;
    data->has_magic = 0;
    data->is_wideband = 0;
    return true;
}

// 重置解码器
static void amr_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    AMRDecoderData* data = (AMRDecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = AMR_STATE_MAGIC;
    data->frame_data_received = 0;
    data->frame_count = 0;
    data->has_magic = 0;
    data->is_wideband = 0;
}

// 扩展缓冲区
static void expand_buffer(AMRDecoderData* data, size_t needed_size, int mem_category) {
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
static AMRStateHandler get_state_handler(AMRDecoderState state) {
    for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
        if (g_state_machine[i].state == state) {
            return g_state_machine[i].handler;
        }
    }
    return handle_amr_error;
}

// 处理魔数状态
static bool handle_amr_magic(AMRDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    // 尝试匹配 AMR-WB 魔数 (9字节)
    if (*offset + AMR_WB_MAGIC_SIZE <= buffer_size) {
        if (memcmp(buffer + *offset, AMR_WB_MAGIC, AMR_WB_MAGIC_SIZE) == 0) {
            data->is_wideband = 1;
            data->has_magic = 1;
            *offset += AMR_WB_MAGIC_SIZE;
            LANG_PRINT_SIMPLE("[AMR decoder] AMR-WB magic detected\\n", "[AMR解码器] 检测到AMR-WB魔数\\n");
            data->state = AMR_STATE_FRAME_HEADER;
            return true;
        }
    }

    // 尝试匹配 AMR-NB 魔数 (6字节)
    if (*offset + AMR_NB_MAGIC_SIZE <= buffer_size) {
        if (memcmp(buffer + *offset, AMR_NB_MAGIC, AMR_NB_MAGIC_SIZE) == 0) {
            data->is_wideband = 0;
            data->has_magic = 1;
            *offset += AMR_NB_MAGIC_SIZE;
            LANG_PRINT_SIMPLE("[AMR decoder] AMR-NB magic detected\\n", "[AMR解码器] 检测到AMR-NB魔数\\n");
            data->state = AMR_STATE_FRAME_HEADER;
            return true;
        }
    }

    // 如果有足够数据但不匹配，报错
    if (*offset + AMR_WB_MAGIC_SIZE <= buffer_size) {
        LANG_PRINT_SIMPLE("[AMR decoder] Error: Invalid AMR magic\\n", "[AMR解码器] 错误：无效的AMR魔数\\n");
        data->state = AMR_STATE_ERROR;
        return false;
    }

    return false; // 需要更多数据
}

// 处理帧头状态
static bool handle_amr_frame_header(AMRDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset >= buffer_size) {
        return false; // 需要更多数据
    }

    uint8_t frame_header = buffer[*offset];
    *offset += 1;

    // 提取帧类型 (高4位) 和质量指示 (第3位)
    data->current_mode = (frame_header >> 3) & 0x0F;
    data->current_quality = (frame_header >> 2) & 0x01;

    // 获取帧大小
    const uint8_t* frame_sizes = data->is_wideband ? amr_wb_frame_sizes : amr_nb_frame_sizes;
    data->current_frame_size = frame_sizes[data->current_mode];

    if (data->current_frame_size == 0) {
        LANG_PRINT("[AMR decoder] Warning: Invalid frame mode %u\\n",
                   "[AMR解码器] 警告：无效的帧模式 %u\\n",
                   data->current_mode);
        data->state = AMR_STATE_ERROR;
        return false;
    }

    data->frame_count++;
    LANG_PRINT("[AMR decoder] Frame #%u: mode=%u, quality=%u, size=%zu bytes\\n",
               "[AMR解码器] 帧 #%u: 模式=%u, 质量=%u, 大小=%zu 字节\\n",
               data->frame_count, data->current_mode, data->current_quality, data->current_frame_size);

    data->state = AMR_STATE_FRAME_DATA;
    data->frame_data_received = 0;
    return true;
}

// 处理帧数据状态
static bool handle_amr_frame_data(AMRDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    size_t available = buffer_size - *offset;
    size_t remaining = data->current_frame_size - data->frame_data_received;
    size_t to_process = available < remaining ? available : remaining;

    data->frame_data_received += to_process;
    *offset += to_process;

    if (data->frame_data_received >= data->current_frame_size) {
        // 帧数据完成，继续下一帧
        if (*offset < buffer_size) {
            data->state = AMR_STATE_FRAME_HEADER;
            data->frame_data_received = 0;
        } else {
            // 没有更多数据，等待
            data->state = AMR_STATE_FRAME_HEADER;
            data->frame_data_received = 0;
            return false;
        }
        return true;
    }

    return false; // 需要更多数据
}

// 处理完成状态
static bool handle_amr_complete(AMRDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("[AMR decoder] AMR file processing complete - %u frames\\n",
               "[AMR解码器] AMR文件处理完成 - %u 帧\\n",
               data->frame_count);
    *offset = buffer_size; // 跳到末尾
    return true;
}

// 处理错误状态
static bool handle_amr_error(AMRDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("[AMR decoder] Error state encountered\\n", "[AMR解码器] 遇到错误状态\\n");
    return false;
}

// AMR解码函数
static size_t amr_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                  bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    AMRDecoderData* amr_data = (AMRDecoderData*)decoder->private_data;

    // 更新统计
    amr_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(amr_data, amr_data->buffer_size + length, decoder->mem_category);
    if (amr_data->buffer_capacity < amr_data->buffer_size + length) {
        return 0;
    }

    memcpy(amr_data->buffer + amr_data->buffer_size, data, length);
    amr_data->buffer_size += length;

    // 解析AMR数据
    size_t offset = 0;
    size_t processed = 0;

    // 状态机解析
    while (offset < amr_data->buffer_size) {
        AMRStateHandler handler = get_state_handler(amr_data->state);
        if (!handler) {
            LANG_PRINT("[AMR decoder] Error: No handler for state %d\\n",
                      "[AMR解码器] 错误：状态 %d 没有处理函数\\n",
                      amr_data->state);
            amr_data->state = AMR_STATE_ERROR;
            return 0;
        }

        bool success = handler(amr_data, amr_data->buffer, amr_data->buffer_size, &offset);

        if (!success) {
            if (amr_data->state == AMR_STATE_ERROR) {
                return 0;
            }
            break;
        }

        if (amr_data->state == AMR_STATE_COMPLETE) {
            processed = offset;
            break;
        }

        processed = offset;
    }

    // 移除已处理的数据
    if (processed > 0) {
        size_t remaining = amr_data->buffer_size - processed;
        if (remaining > 0) {
            memmove(amr_data->buffer, amr_data->buffer + processed, remaining);
        }
        amr_data->buffer_size = remaining;
    }

    LANG_PRINT("[AMR decoder] Processed %zu bytes, total %zu bytes, is_final: %d\\n",
               "[AMR解码器] 处理 %zu 字节，累计 %zu 字节，是否结束: %d\\n",
               length, amr_data->total_bytes, is_final);

    // 如果解析完成或is_final为true，返回解码数据
    if ((is_final || amr_data->state == AMR_STATE_COMPLETE) && amr_data->has_magic && amr_data->frame_count > 0) {
        // 模拟解码：假设每帧解码为160样本 (AMR-NB) 或 320样本 (AMR-WB)
        size_t samples_per_frame = amr_data->is_wideband ? 320 : 160;
        size_t total_samples = amr_data->frame_count * samples_per_frame;
        size_t pcm_size = total_samples * 2; // 16-bit PCM

        if (output_capacity >= pcm_size) {
            for (size_t i = 0; i < pcm_size && i < output_capacity; i++) {
                output_buffer[i] = (uint8_t)(i % 256);
            }
            LANG_PRINT("[AMR decoder] Decoding completed, %u frames, PCM size: %zu\\n",
                       "[AMR解码器] 完成解码，%u 帧，PCM大小: %zu\\n",
                       amr_data->frame_count, pcm_size);
            return pcm_size;
        }
    }

    return 0;  // 流式处理中，等待更多数据
}

// 获取协议名称
static const char* amr_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    AMRDecoderData* data = (AMRDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void amr_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        AMRDecoderData* data = (AMRDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}
