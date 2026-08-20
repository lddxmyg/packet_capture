#include "decoders/video/decoder_rmvb.h"
#include "memory_stats_helper.h"
#include "language_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool rmvb_decoder_init(Decoder* decoder);
static void rmvb_decoder_reset(Decoder* decoder);
static size_t rmvb_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                  bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* rmvb_decoder_get_protocol(Decoder* decoder);
static void rmvb_decoder_destroy(Decoder* decoder);

// 状态处理函数声明
static bool handle_rmvb_chunk_header(RMVBDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_rmvb_chunk_data(RMVBDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_rmvb_complete(RMVBDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_rmvb_error(RMVBDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 辅助函数
static void expand_buffer(RMVBDecoderData* data, size_t needed_size, int mem_category);
static RMVBStateHandler get_state_handler(RMVBDecoderState state);
static uint32_t read_be32(const uint8_t* data);
static uint16_t read_be16(const uint8_t* data);

// 状态机映射表
static const RMVBStateMachineEntry g_state_machine[] = {
    {RMVB_STATE_CHUNK_HEADER, handle_rmvb_chunk_header},
    {RMVB_STATE_CHUNK_DATA, handle_rmvb_chunk_data},
    {RMVB_STATE_COMPLETE, handle_rmvb_complete},
    {RMVB_STATE_ERROR, handle_rmvb_error},
};

// 读取大端32位整数
static uint32_t read_be32(const uint8_t* data) {
    return ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
           ((uint32_t)data[2] << 8) | (uint32_t)data[3];
}

// 读取大端16位整数
static uint16_t read_be16(const uint8_t* data) {
    return ((uint16_t)data[0] << 8) | (uint16_t)data[1];
}

// 创建RMVB解码器
Decoder* rmvb_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_RMVB_DECODER);
    if (!decoder) {
        return NULL;
    }

    RMVBDecoderData* data = (RMVBDecoderData*)DEC_MALLOC_CAT(sizeof(RMVBDecoderData), MEM_CATEGORY_RMVB_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(RMVBDecoderData));
    strncpy(data->protocol, "rmvb", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;
    data->state = RMVB_STATE_CHUNK_HEADER;

    decoder->private_data = data;
    decoder->init = rmvb_decoder_init;
    decoder->reset = rmvb_decoder_reset;
    decoder->decode = rmvb_decoder_decode;
    decoder->get_protocol = rmvb_decoder_get_protocol;
    decoder->destroy = rmvb_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_RMVB_DECODER;
    return decoder;
}

// 初始化解码器
static bool rmvb_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    RMVBDecoderData* data = (RMVBDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->state = RMVB_STATE_CHUNK_HEADER;
    data->chunk_data_received = 0;
    data->chunk_count = 0;
    data->has_rmf = 0;
    data->has_prop = 0;
    data->has_data = 0;
    return true;
}

// 重置解码器
static void rmvb_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    RMVBDecoderData* data = (RMVBDecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = RMVB_STATE_CHUNK_HEADER;
    data->chunk_data_received = 0;
    data->chunk_count = 0;
    data->has_rmf = 0;
    data->has_prop = 0;
    data->has_data = 0;
    memset(&data->current_chunk, 0, sizeof(data->current_chunk));
}

// 扩展缓冲区
static void expand_buffer(RMVBDecoderData* data, size_t needed_size, int mem_category) {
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
static RMVBStateHandler get_state_handler(RMVBDecoderState state) {
    for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
        if (g_state_machine[i].state == state) {
            return g_state_machine[i].handler;
        }
    }
    return handle_rmvb_error;
}

// 处理块头状态
static bool handle_rmvb_chunk_header(RMVBDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset + sizeof(RmChunkHeader) > buffer_size) {
        return false; // 需要更多数据
    }

    data->current_chunk.type = read_be32(buffer + *offset);
    data->current_chunk.size = read_be32(buffer + *offset + 4);
    data->current_chunk.version = read_be16(buffer + *offset + 8);
    *offset += sizeof(RmChunkHeader);
    data->chunk_count++;

    // 转换FourCC为字符串
    char type_str[5] = {0};
    type_str[0] = (data->current_chunk.type >> 24) & 0xFF;
    type_str[1] = (data->current_chunk.type >> 16) & 0xFF;
    type_str[2] = (data->current_chunk.type >> 8) & 0xFF;
    type_str[3] = data->current_chunk.type & 0xFF;

    LANG_PRINT("[RMVB decoder] Chunk #%u: type=%.4s, size=%u, version=%u\\n",
               "[RMVB解码器] 块 #%u: 类型=%.4s, 大小=%u, 版本=%u\\n",
               data->chunk_count, type_str, data->current_chunk.size, data->current_chunk.version);

    // 验证第一个块必须是RMF
    if (data->chunk_count == 1) {
        if (data->current_chunk.type != RM_CHUNK_RMF) {
            LANG_PRINT_SIMPLE("[RMVB decoder] Error: First chunk must be .RMF\\n",
                              "[RMVB解码器] 错误：第一个块必须是.RMF\\n");
            data->state = RMVB_STATE_ERROR;
            return false;
        }
        data->has_rmf = 1;
        LANG_PRINT_SIMPLE("[RMVB decoder] RealMedia file header detected\\n",
                          "[RMVB解码器] 检测到RealMedia文件头\\n");
    }

    // 识别块类型
    if (data->current_chunk.type == RM_CHUNK_PROP) {
        data->has_prop = 1;
        LANG_PRINT_SIMPLE("[RMVB decoder] Properties chunk detected\\n",
                          "[RMVB解码器] 检测到属性块\\n");
    } else if (data->current_chunk.type == RM_CHUNK_DATA) {
        data->has_data = 1;
        LANG_PRINT_SIMPLE("[RMVB decoder] Data chunk detected\\n",
                          "[RMVB解码器] 检测到数据块\\n");
    } else if (data->current_chunk.type == RM_CHUNK_MDPR) {
        LANG_PRINT_SIMPLE("[RMVB decoder] Media properties chunk detected\\n",
                          "[RMVB解码器] 检测到媒体属性块\\n");
    } else if (data->current_chunk.type == RM_CHUNK_INDX) {
        LANG_PRINT_SIMPLE("[RMVB decoder] Index chunk detected\\n",
                          "[RMVB解码器] 检测到索引块\\n");
    }

    data->state = RMVB_STATE_CHUNK_DATA;
    data->chunk_data_received = 0;
    return true;
}

// 处理块数据状态
static bool handle_rmvb_chunk_data(RMVBDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    uint32_t chunk_data_size = data->current_chunk.size - sizeof(RmChunkHeader);
    size_t available = buffer_size - *offset;
    size_t remaining = chunk_data_size - data->chunk_data_received;
    size_t to_process = available < remaining ? available : remaining;

    data->chunk_data_received += to_process;
    *offset += to_process;

    if (data->chunk_data_received >= chunk_data_size) {
        // 块数据完成，检查是否还有更多块
        if (*offset < buffer_size) {
            data->state = RMVB_STATE_CHUNK_HEADER;
            data->chunk_data_received = 0;
        } else {
            data->state = RMVB_STATE_COMPLETE;
        }
        return true;
    }

    return false; // 需要更多数据
}

// 处理完成状态
static bool handle_rmvb_complete(RMVBDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("[RMVB decoder] RMVB file processing complete - %u chunks\\n",
               "[RMVB解码器] RMVB文件处理完成 - %u 个块\\n",
               data->chunk_count);
    *offset = buffer_size;
    return true;
}

// 处理错误状态
static bool handle_rmvb_error(RMVBDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("[RMVB decoder] Error state encountered\\n", "[RMVB解码器] 遇到错误状态\\n");
    return false;
}

// RMVB解码函数
static size_t rmvb_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                  bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    RMVBDecoderData* rmvb_data = (RMVBDecoderData*)decoder->private_data;

    // 更新统计
    rmvb_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(rmvb_data, rmvb_data->buffer_size + length, decoder->mem_category);
    if (rmvb_data->buffer_capacity < rmvb_data->buffer_size + length) {
        return 0;
    }

    memcpy(rmvb_data->buffer + rmvb_data->buffer_size, data, length);
    rmvb_data->buffer_size += length;

    // 解析RMVB数据
    size_t offset = 0;
    size_t processed = 0;

    // 状态机解析
    while (offset < rmvb_data->buffer_size) {
        RMVBStateHandler handler = get_state_handler(rmvb_data->state);
        if (!handler) {
            LANG_PRINT("[RMVB decoder] Error: No handler for state %d\\n",
                      "[RMVB解码器] 错误：状态 %d 没有处理函数\\n",
                      rmvb_data->state);
            rmvb_data->state = RMVB_STATE_ERROR;
            return 0;
        }

        bool success = handler(rmvb_data, rmvb_data->buffer, rmvb_data->buffer_size, &offset);

        if (!success) {
            if (rmvb_data->state == RMVB_STATE_ERROR) {
                return 0;
            }
            break;
        }

        if (rmvb_data->state == RMVB_STATE_COMPLETE) {
            processed = offset;
            break;
        }

        processed = offset;
    }

    // 移除已处理的数据
    if (processed > 0) {
        size_t remaining = rmvb_data->buffer_size - processed;
        if (remaining > 0) {
            memmove(rmvb_data->buffer, rmvb_data->buffer + processed, remaining);
        }
        rmvb_data->buffer_size = remaining;
    }

    LANG_PRINT("[RMVB decoder] Processed %zu bytes, total %zu bytes, is_final: %d\\n",
               "[RMVB解码器] 处理 %zu 字节，累计 %zu 字节，是否结束: %d\\n",
               length, rmvb_data->total_bytes, is_final);

    // 如果解析完成或is_final为true，返回解码数据
    if ((is_final || rmvb_data->state == RMVB_STATE_COMPLETE) && rmvb_data->has_rmf && rmvb_data->has_data) {
        // 模拟解码：假设640x480, 25fps, 10秒视频
        size_t frame_size = 640 * 480 * 3; // RGB
        size_t total_frames = 25 * 10;
        size_t video_size = frame_size * total_frames;

        if (output_capacity >= video_size) {
            for (size_t i = 0; i < video_size && i < output_capacity; i++) {
                output_buffer[i] = (uint8_t)(i % 256);
            }
            LANG_PRINT("[RMVB decoder] Decoding completed, video size: %zu\\n",
                       "[RMVB解码器] 完成解码，视频大小: %zu\\n",
                       video_size);
            return video_size;
        }
    }

    return 0;
}

// 获取协议名称
static const char* rmvb_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    RMVBDecoderData* data = (RMVBDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void rmvb_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        RMVBDecoderData* data = (RMVBDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}
