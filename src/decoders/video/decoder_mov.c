#include "decoders/video/decoder_mov.h"
#include "memory_stats_helper.h"
#include "language_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool mov_decoder_init(Decoder* decoder);
static void mov_decoder_reset(Decoder* decoder);
static size_t mov_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* mov_decoder_get_protocol(Decoder* decoder);
static void mov_decoder_destroy(Decoder* decoder);

// 状态处理函数声明
static bool handle_mov_box_header(MOVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_mov_box_data(MOVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_mov_complete(MOVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_mov_error(MOVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 辅助函数
static void expand_buffer(MOVDecoderData* data, size_t needed_size, int mem_category);
static MOVStateHandler get_state_handler(MOVDecoderState state);
static uint32_t read_be32(const uint8_t* data);

// 状态机映射表
static const MOVStateMachineEntry g_state_machine[] = {
    {MOV_STATE_BOX_HEADER, handle_mov_box_header},
    {MOV_STATE_BOX_DATA, handle_mov_box_data},
    {MOV_STATE_COMPLETE, handle_mov_complete},
    {MOV_STATE_ERROR, handle_mov_error},
};

// 读取大端32位整数
static uint32_t read_be32(const uint8_t* data) {
    return ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
           ((uint32_t)data[2] << 8) | (uint32_t)data[3];
}

// 读取大端64位整数
static uint64_t read_be64(const uint8_t* data) {
    return ((uint64_t)data[0] << 56) | ((uint64_t)data[1] << 48) |
           ((uint64_t)data[2] << 40) | ((uint64_t)data[3] << 32) |
           ((uint64_t)data[4] << 24) | ((uint64_t)data[5] << 16) |
           ((uint64_t)data[6] << 8) | (uint64_t)data[7];
}

// 创建MOV解码器
Decoder* mov_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_MOV_DECODER);
    if (!decoder) {
        return NULL;
    }

    MOVDecoderData* data = (MOVDecoderData*)DEC_MALLOC_CAT(sizeof(MOVDecoderData), MEM_CATEGORY_MOV_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(MOVDecoderData));
    strncpy(data->protocol, "mov", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;
    data->state = MOV_STATE_BOX_HEADER;

    decoder->private_data = data;
    decoder->init = mov_decoder_init;
    decoder->reset = mov_decoder_reset;
    decoder->decode = mov_decoder_decode;
    decoder->get_protocol = mov_decoder_get_protocol;
    decoder->destroy = mov_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_MOV_DECODER;
    return decoder;
}

// 初始化解码器
static bool mov_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    MOVDecoderData* data = (MOVDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->state = MOV_STATE_BOX_HEADER;
    data->box_data_received = 0;
    data->box_count = 0;
    data->has_ftyp = 0;
    data->has_moov = 0;
    data->has_mdat = 0;
    return true;
}

// 重置解码器
static void mov_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    MOVDecoderData* data = (MOVDecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = MOV_STATE_BOX_HEADER;
    data->box_data_received = 0;
    data->box_count = 0;
    data->has_ftyp = 0;
    data->has_moov = 0;
    data->has_mdat = 0;
    memset(&data->current_box, 0, sizeof(data->current_box));
}

// 扩展缓冲区
static void expand_buffer(MOVDecoderData* data, size_t needed_size, int mem_category) {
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
static MOVStateHandler get_state_handler(MOVDecoderState state) {
    for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
        if (g_state_machine[i].state == state) {
            return g_state_machine[i].handler;
        }
    }
    return handle_mov_error;
}

// 处理Box头状态
static bool handle_mov_box_header(MOVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset + sizeof(MovBoxHeader) > buffer_size) {
        return false; // 需要更多数据
    }

    data->current_box.size = read_be32(buffer + *offset);
    data->current_box.type = read_be32(buffer + *offset + 4);
    *offset += sizeof(MovBoxHeader);
    data->box_count++;

    // 转换FourCC为字符串
    char type_str[5] = {0};
    type_str[0] = (data->current_box.type >> 24) & 0xFF;
    type_str[1] = (data->current_box.type >> 16) & 0xFF;
    type_str[2] = (data->current_box.type >> 8) & 0xFF;
    type_str[3] = data->current_box.type & 0xFF;

    // 处理largesize (size==1表示使用64位大小)
    if (data->current_box.size == 1) {
        if (*offset + 8 > buffer_size) {
            return false; // 需要更多数据读取largesize
        }
        data->current_box_size = read_be64(buffer + *offset);
        *offset += 8;
        LANG_PRINT("  [MOV decoder] Box #%u: type=%.4s, largesize=%llu\\n",
                   "[MOV解码器] Box #%u: 类型=%.4s, 大小=%llu\\n",
                   data->box_count, type_str, (unsigned long long)data->current_box_size);
    } else if (data->current_box.size == 0) {
        // size==0表示box延伸到文件末尾
        data->current_box_size = 0;
        LANG_PRINT("  [MOV decoder] Box #%u: type=%.4s, size=to EOF\\n",
                   "[MOV解码器] Box #%u: 类型=%.4s, 大小=到文件末尾\\n",
                   data->box_count, type_str);
    } else {
        data->current_box_size = data->current_box.size;
        LANG_PRINT("  [MOV decoder] Box #%u: type=%.4s, size=%u\\n",
                   "[MOV解码器] Box #%u: 类型=%.4s, 大小=%u\\n",
                   data->box_count, type_str, data->current_box.size);
    }

    // 验证第一个Box必须是ftyp
    if (data->box_count == 1) {
        if (data->current_box.type != MOV_BOX_FTYP) {
            LANG_PRINT_SIMPLE("[MOV decoder] Error: First box must be ftyp\\n",
                              "[MOV解码器] 错误：第一个Box必须是ftyp\\n");
            data->state = MOV_STATE_ERROR;
            return false;
        }
        data->has_ftyp = 1;
        LANG_PRINT_SIMPLE("[MOV decoder] File Type Box detected\\n",
                          "[MOV解码器] 检测到文件类型Box\\n");
    }

    // 识别Box类型
    if (data->current_box.type == MOV_BOX_MOOV) {
        data->has_moov = 1;
        LANG_PRINT_SIMPLE("[MOV decoder] Movie Box detected\\n",
                          "[MOV解码器] 检测到电影Box\\n");
    } else if (data->current_box.type == MOV_BOX_MDAT) {
        data->has_mdat = 1;
        LANG_PRINT_SIMPLE("[MOV decoder] Media Data Box detected\\n",
                          "[MOV解码器] 检测到媒体数据Box\\n");
    } else if (data->current_box.type == MOV_BOX_TRAK) {
        LANG_PRINT_SIMPLE("[MOV decoder] Track Box detected\\n",
                          "[MOV解码器] 检测到轨道Box\\n");
    } else if (data->current_box.type == MOV_BOX_MDIA) {
        LANG_PRINT_SIMPLE("[MOV decoder] Media Box detected\\n",
                          "[MOV解码器] 检测到媒体Box\\n");
    } else if (data->current_box.type == MOV_BOX_MINF) {
        LANG_PRINT_SIMPLE("[MOV decoder] Media Information Box detected\\n",
                          "[MOV解码器] 检测到媒体信息Box\\n");
    } else if (data->current_box.type == MOV_BOX_STBL) {
        LANG_PRINT_SIMPLE("[MOV decoder] Sample Table Box detected\\n",
                          "[MOV解码器] 检测到样本表Box\\n");
    }

    data->state = MOV_STATE_BOX_DATA;
    data->box_data_received = 0;
    return true;
}

// 处理Box数据状态
static bool handle_mov_box_data(MOVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    uint64_t box_data_size = (data->current_box_size > 0) ?
                             (data->current_box_size - sizeof(MovBoxHeader)) : 0;

    // 如果size==0，跳过所有剩余数据
    if (data->current_box_size == 0) {
        *offset = buffer_size;
        data->state = MOV_STATE_COMPLETE;
        return true;
    }

    size_t available = buffer_size - *offset;
    size_t remaining = box_data_size - data->box_data_received;
    size_t to_process = available < remaining ? available : remaining;

    data->box_data_received += to_process;
    *offset += to_process;

    if (data->box_data_received >= box_data_size) {
        // Box数据完成，检查是否还有更多Box
        if (*offset < buffer_size) {
            data->state = MOV_STATE_BOX_HEADER;
            data->box_data_received = 0;
        } else {
            data->state = MOV_STATE_COMPLETE;
        }
        return true;
    }

    return false; // 需要更多数据
}

// 处理完成状态
static bool handle_mov_complete(MOVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("  [MOV decoder] MOV file processing complete - %u boxes\\n",
               "[MOV解码器] MOV文件处理完成 - %u 个Box\\n",
               data->box_count);
    *offset = buffer_size;
    return true;
}

// 处理错误状态
static bool handle_mov_error(MOVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("[MOV decoder] Error state encountered\\n", "[MOV解码器] 遇到错误状态\\n");
    return false;
}

// MOV解码函数
static size_t mov_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    MOVDecoderData* mov_data = (MOVDecoderData*)decoder->private_data;

    // 更新统计
    mov_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(mov_data, mov_data->buffer_size + length, decoder->mem_category);
    if (mov_data->buffer_capacity < mov_data->buffer_size + length) {
        return 0;
    }

    memcpy(mov_data->buffer + mov_data->buffer_size, data, length);
    mov_data->buffer_size += length;

    // 解析MOV数据
    size_t offset = 0;
    size_t processed = 0;

    // 状态机解析
    while (offset < mov_data->buffer_size) {
        MOVStateHandler handler = get_state_handler(mov_data->state);
        if (!handler) {
            LANG_PRINT("  [MOV decoder] Error: No handler for state %d\\n",
                      "[MOV解码器] 错误：状态 %d 没有处理函数\\n",
                      mov_data->state);
            mov_data->state = MOV_STATE_ERROR;
            return 0;
        }

        bool success = handler(mov_data, mov_data->buffer, mov_data->buffer_size, &offset);

        if (!success) {
            if (mov_data->state == MOV_STATE_ERROR) {
                return 0;
            }
            break;
        }

        if (mov_data->state == MOV_STATE_COMPLETE) {
            processed = offset;
            break;
        }

        processed = offset;
    }

    // 移除已处理的数据
    if (processed > 0) {
        size_t remaining = mov_data->buffer_size - processed;
        if (remaining > 0) {
            memmove(mov_data->buffer, mov_data->buffer + processed, remaining);
        }
        mov_data->buffer_size = remaining;
    }

    LANG_PRINT("  [MOV decoder] Processed %zu bytes, total %zu bytes, is_final: %d\\n",
               "[MOV解码器] 处理 %zu 字节，累计 %zu 字节，是否结束: %d\\n",
               length, mov_data->total_bytes, is_final);

    // 如果解析完成或is_final为true，返回解码数据
    if ((is_final || mov_data->state == MOV_STATE_COMPLETE) && mov_data->has_ftyp && mov_data->has_moov) {
        // 模拟解码：假设1920x1080, 30fps, 10秒视频
        size_t frame_size = 1920 * 1080 * 3; // RGB
        size_t total_frames = 30 * 10;
        size_t video_size = frame_size * total_frames;

        if (output_capacity >= video_size) {
            for (size_t i = 0; i < video_size && i < output_capacity; i++) {
                output_buffer[i] = (uint8_t)(i % 256);
            }
            LANG_PRINT("  [MOV decoder] Decoding completed, video size: %zu\\n",
                       "[MOV解码器] 完成解码，视频大小: %zu\\n",
                       video_size);
            return video_size;
        }
    }

    return 0;
}

// 获取协议名称
static const char* mov_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    MOVDecoderData* data = (MOVDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void mov_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        MOVDecoderData* data = (MOVDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}
