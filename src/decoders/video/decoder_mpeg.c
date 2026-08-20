#include "decoders/video/decoder_mpeg.h"
#include "memory_stats_helper.h"
#include "language_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool mpeg_decoder_init(Decoder* decoder);
static void mpeg_decoder_reset(Decoder* decoder);
static size_t mpeg_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                  bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* mpeg_decoder_get_protocol(Decoder* decoder);
static void mpeg_decoder_destroy(Decoder* decoder);

// 状态处理函数声明
static bool handle_mpeg_start_code(MPEGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_mpeg_unit_data(MPEGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_mpeg_complete(MPEGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_mpeg_error(MPEGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 辅助函数
static void expand_buffer(MPEGDecoderData* data, size_t needed_size, int mem_category);
static MPEGStateHandler get_state_handler(MPEGDecoderState state);
static uint32_t read_be32(const uint8_t* data);

// 状态机映射表
static const MPEGStateMachineEntry g_state_machine[] = {
    {MPEG_STATE_START_CODE, handle_mpeg_start_code},
    {MPEG_STATE_UNIT_DATA, handle_mpeg_unit_data},
    {MPEG_STATE_COMPLETE, handle_mpeg_complete},
    {MPEG_STATE_ERROR, handle_mpeg_error},
};

// 读取大端32位整数
static uint32_t read_be32(const uint8_t* data) {
    return ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
           ((uint32_t)data[2] << 8) | (uint32_t)data[3];
}

// 创建MPEG解码器
Decoder* mpeg_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_MPEG_DECODER);
    if (!decoder) {
        return NULL;
    }

    MPEGDecoderData* data = (MPEGDecoderData*)DEC_MALLOC_CAT(sizeof(MPEGDecoderData), MEM_CATEGORY_MPEG_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(MPEGDecoderData));
    strncpy(data->protocol, "mpeg", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;
    data->state = MPEG_STATE_START_CODE;

    decoder->private_data = data;
    decoder->init = mpeg_decoder_init;
    decoder->reset = mpeg_decoder_reset;
    decoder->decode = mpeg_decoder_decode;
    decoder->get_protocol = mpeg_decoder_get_protocol;
    decoder->destroy = mpeg_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_MPEG_DECODER;
    return decoder;
}

// 初始化解码器
static bool mpeg_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    MPEGDecoderData* data = (MPEGDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->state = MPEG_STATE_START_CODE;
    data->start_code_bytes_received = 0;
    data->unit_count = 0;
    data->has_sequence = 0;
    data->has_gop = 0;
    data->has_picture = 0;
    return true;
}

// 重置解码器
static void mpeg_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    MPEGDecoderData* data = (MPEGDecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = MPEG_STATE_START_CODE;
    data->start_code_bytes_received = 0;
    data->unit_count = 0;
    data->has_sequence = 0;
    data->has_gop = 0;
    data->has_picture = 0;
}

// 扩展缓冲区
static void expand_buffer(MPEGDecoderData* data, size_t needed_size, int mem_category) {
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
static MPEGStateHandler get_state_handler(MPEGDecoderState state) {
    for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
        if (g_state_machine[i].state == state) {
            return g_state_machine[i].handler;
        }
    }
    return handle_mpeg_error;
}

// 处理起始码状态
static bool handle_mpeg_start_code(MPEGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    // 收集4字节起始码
    while (data->start_code_bytes_received < 4 && *offset < buffer_size) {
        data->start_code_buffer[data->start_code_bytes_received] = buffer[*offset];
        (*offset)++;
        data->start_code_bytes_received++;
    }

    if (data->start_code_bytes_received < 4) {
        return false; // 需要更多数据
    }

    data->current_start_code = read_be32(data->start_code_buffer);
    data->unit_count++;

    // 验证起始码前缀
    if ((data->current_start_code & 0xFFFFFF00) != (MPEG_START_CODE_PREFIX << 8)) {
        LANG_PRINT("[MPEG decoder] Warning: Invalid start code prefix 0x%08X\\n",
                   "[MPEG解码器] 警告：无效的起始码前缀 0x%08X\\n",
                   data->current_start_code);
    }

    const char* unit_name = "Unknown";
    if (data->current_start_code == MPEG_SEQUENCE_HEADER) {
        unit_name = "Sequence Header";
        data->has_sequence = 1;

        // 验证第一个单元必须是序列头
        if (data->unit_count == 1) {
            LANG_PRINT_SIMPLE("[MPEG decoder] Sequence header detected\\n",
                              "[MPEG解码器] 检测到序列头\\n");
        }
    } else if (data->current_start_code == MPEG_GOP_HEADER) {
        unit_name = "GOP Header";
        data->has_gop = 1;
    } else if (data->current_start_code == MPEG_PICTURE_HEADER) {
        unit_name = "Picture Header";
        data->has_picture = 1;
    } else if (data->current_start_code >= MPEG_SLICE_START_MIN &&
               data->current_start_code <= MPEG_SLICE_START_MAX) {
        unit_name = "Slice";
    }

    LANG_PRINT("[MPEG decoder] Unit #%u: Start code=0x%08X (%s)\\n",
               "[MPEG解码器] 单元 #%u: 起始码=0x%08X (%s)\\n",
               data->unit_count, data->current_start_code, unit_name);

    data->start_code_bytes_received = 0;
    data->state = MPEG_STATE_UNIT_DATA;
    return true;
}

// 处理单元数据状态
static bool handle_mpeg_unit_data(MPEGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    // 查找下一个起始码 (0x000001)
    while (*offset < buffer_size) {
        // 简化处理：查找连续的 0x00 0x00 0x01
        if (*offset + 2 < buffer_size &&
            buffer[*offset] == 0x00 &&
            buffer[*offset + 1] == 0x00 &&
            buffer[*offset + 2] == 0x01) {
            // 找到下一个起始码
            data->state = MPEG_STATE_START_CODE;
            return true;
        }
        (*offset)++;
    }

    // 没有找到下一个起始码，继续等待数据
    return false;
}

// 处理完成状态
static bool handle_mpeg_complete(MPEGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("[MPEG decoder] MPEG file processing complete - %u units\\n",
               "[MPEG解码器] MPEG文件处理完成 - %u 个单元\\n",
               data->unit_count);
    *offset = buffer_size;
    return true;
}

// 处理错误状态
static bool handle_mpeg_error(MPEGDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("[MPEG decoder] Error state encountered\\n", "[MPEG解码器] 遇到错误状态\\n");
    return false;
}

// MPEG解码函数
static size_t mpeg_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                  bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    MPEGDecoderData* mpeg_data = (MPEGDecoderData*)decoder->private_data;

    // 更新统计
    mpeg_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(mpeg_data, mpeg_data->buffer_size + length, decoder->mem_category);
    if (mpeg_data->buffer_capacity < mpeg_data->buffer_size + length) {
        return 0;
    }

    memcpy(mpeg_data->buffer + mpeg_data->buffer_size, data, length);
    mpeg_data->buffer_size += length;

    // 解析MPEG数据
    size_t offset = 0;
    size_t processed = 0;

    // 状态机解析
    while (offset < mpeg_data->buffer_size) {
        MPEGStateHandler handler = get_state_handler(mpeg_data->state);
        if (!handler) {
            LANG_PRINT("[MPEG decoder] Error: No handler for state %d\\n",
                      "[MPEG解码器] 错误：状态 %d 没有处理函数\\n",
                      mpeg_data->state);
            mpeg_data->state = MPEG_STATE_ERROR;
            return 0;
        }

        bool success = handler(mpeg_data, mpeg_data->buffer, mpeg_data->buffer_size, &offset);

        if (!success) {
            if (mpeg_data->state == MPEG_STATE_ERROR) {
                return 0;
            }
            break;
        }

        if (mpeg_data->state == MPEG_STATE_COMPLETE) {
            processed = offset;
            break;
        }

        processed = offset;
    }

    // 移除已处理的数据
    if (processed > 0) {
        size_t remaining = mpeg_data->buffer_size - processed;
        if (remaining > 0) {
            memmove(mpeg_data->buffer, mpeg_data->buffer + processed, remaining);
        }
        mpeg_data->buffer_size = remaining;
    }

    LANG_PRINT("[MPEG decoder] Processed %zu bytes, total %zu bytes, is_final: %d\\n",
               "[MPEG解码器] 处理 %zu 字节，累计 %zu 字节，是否结束: %d\\n",
               length, mpeg_data->total_bytes, is_final);

    // 如果解析完成或is_final为true，返回解码数据
    if ((is_final || mpeg_data->state == MPEG_STATE_COMPLETE) && mpeg_data->has_sequence) {
        // 模拟解码：假设720x480, 30fps, 10秒视频
        size_t frame_size = 720 * 480 * 3; // RGB
        size_t total_frames = 30 * 10;
        size_t video_size = frame_size * total_frames;

        if (output_capacity >= video_size) {
            for (size_t i = 0; i < video_size && i < output_capacity; i++) {
                output_buffer[i] = (uint8_t)(i % 256);
            }
            LANG_PRINT("[MPEG decoder] Decoding completed, video size: %zu\\n",
                       "[MPEG解码器] 完成解码，视频大小: %zu\\n",
                       video_size);
            return video_size;
        }
    }

    return 0;
}

// 获取协议名称
static const char* mpeg_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    MPEGDecoderData* data = (MPEGDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void mpeg_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        MPEGDecoderData* data = (MPEGDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}
