#include "decoders/video/decoder_webm.h"
#include "memory_stats_helper.h"
#include "language_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool webm_decoder_init(Decoder* decoder);
static void webm_decoder_reset(Decoder* decoder);
static size_t webm_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                  bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* webm_decoder_get_protocol(Decoder* decoder);
static void webm_decoder_destroy(Decoder* decoder);

// 状态处理函数声明
static bool handle_webm_element_id(WEBMDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_webm_element_size(WEBMDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_webm_element_data(WEBMDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_webm_complete(WEBMDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_webm_error(WEBMDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 辅助函数
static void expand_buffer(WEBMDecoderData* data, size_t needed_size, int mem_category);
static WEBMStateHandler get_state_handler(WEBMDecoderState state);
static uint8_t get_vint_length(uint8_t first_byte);
static uint64_t decode_vint(const uint8_t* data, uint8_t length);

// 状态机映射表
static const WEBMStateMachineEntry g_state_machine[] = {
    {WEBM_STATE_ELEMENT_ID, handle_webm_element_id},
    {WEBM_STATE_ELEMENT_SIZE, handle_webm_element_size},
    {WEBM_STATE_ELEMENT_DATA, handle_webm_element_data},
    {WEBM_STATE_COMPLETE, handle_webm_complete},
    {WEBM_STATE_ERROR, handle_webm_error},
};

// 获取VINT长度
static uint8_t get_vint_length(uint8_t first_byte) {
    for (uint8_t i = 0; i < 8; i++) {
        if (first_byte & (0x80 >> i)) {
            return i + 1;
        }
    }
    return 0;
}

// 解码VINT
static uint64_t decode_vint(const uint8_t* data, uint8_t length) {
    uint64_t value = data[0] & (0xFF >> length);
    for (uint8_t i = 1; i < length; i++) {
        value = (value << 8) | data[i];
    }
    return value;
}

// 创建WEBM解码器
Decoder* webm_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_WEBM_DECODER);
    if (!decoder) {
        return NULL;
    }

    WEBMDecoderData* data = (WEBMDecoderData*)DEC_MALLOC_CAT(sizeof(WEBMDecoderData), MEM_CATEGORY_WEBM_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(WEBMDecoderData));
    strncpy(data->protocol, "webm", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;
    data->state = WEBM_STATE_ELEMENT_ID;

    decoder->private_data = data;
    decoder->init = webm_decoder_init;
    decoder->reset = webm_decoder_reset;
    decoder->decode = webm_decoder_decode;
    decoder->get_protocol = webm_decoder_get_protocol;
    decoder->destroy = webm_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_WEBM_DECODER;
    return decoder;
}

// 初始化解码器
static bool webm_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    WEBMDecoderData* data = (WEBMDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->state = WEBM_STATE_ELEMENT_ID;
    data->element_data_received = 0;
    data->element_count = 0;
    data->has_header = 0;
    data->has_segment = 0;
    data->has_tracks = 0;
    data->id_bytes_received = 0;
    data->size_bytes_received = 0;
    return true;
}

// 重置解码器
static void webm_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    WEBMDecoderData* data = (WEBMDecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = WEBM_STATE_ELEMENT_ID;
    data->element_data_received = 0;
    data->element_count = 0;
    data->has_header = 0;
    data->has_segment = 0;
    data->has_tracks = 0;
    data->id_bytes_received = 0;
    data->size_bytes_received = 0;
}

// 扩展缓冲区
static void expand_buffer(WEBMDecoderData* data, size_t needed_size, int mem_category) {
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
static WEBMStateHandler get_state_handler(WEBMDecoderState state) {
    for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
        if (g_state_machine[i].state == state) {
            return g_state_machine[i].handler;
        }
    }
    return handle_webm_error;
}

// 处理元素ID状态
static bool handle_webm_element_id(WEBMDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset >= buffer_size) {
        return false;
    }

    // 读取第一个字节确定ID长度
    if (data->id_bytes_received == 0) {
        data->id_buffer[0] = buffer[*offset];
        (*offset)++;
        data->id_bytes_received = 1;

        uint8_t id_length = get_vint_length(data->id_buffer[0]);
        if (id_length == 0 || id_length > 4) {
            LANG_PRINT_SIMPLE("[WEBM decoder] Error: Invalid element ID\\n",
                              "[WEBM解码器] 错误：无效的元素ID\\n");
            data->state = WEBM_STATE_ERROR;
            return false;
        }

        if (id_length == 1) {
            data->current_element_id = data->id_buffer[0];
            data->element_count++;
            data->id_bytes_received = 0;
            data->state = WEBM_STATE_ELEMENT_SIZE;
            return true;
        }
    }

    // 继续读取剩余ID字节
    uint8_t id_length = get_vint_length(data->id_buffer[0]);
    while (data->id_bytes_received < id_length && *offset < buffer_size) {
        data->id_buffer[data->id_bytes_received] = buffer[*offset];
        (*offset)++;
        data->id_bytes_received++;
    }

    if (data->id_bytes_received >= id_length) {
        // 组装ID
        data->current_element_id = 0;
        for (uint8_t i = 0; i < id_length; i++) {
            data->current_element_id = (data->current_element_id << 8) | data->id_buffer[i];
        }
        data->element_count++;

        const char* element_name = "Unknown";
        if (data->current_element_id == EBML_ID_HEADER) {
            element_name = "EBML Header";
            data->has_header = 1;
        } else if (data->current_element_id == EBML_ID_SEGMENT) {
            element_name = "Segment";
            data->has_segment = 1;
        } else if (data->current_element_id == EBML_ID_TRACKS) {
            element_name = "Tracks";
            data->has_tracks = 1;
        } else if (data->current_element_id == EBML_ID_CLUSTER) {
            element_name = "Cluster";
        } else if (data->current_element_id == EBML_ID_CUES) {
            element_name = "Cues";
        }

        LANG_PRINT("[WEBM decoder] Element #%u: ID=0x%08X (%s)\\n",
                   "[WEBM解码器] 元素 #%u: ID=0x%08X (%s)\\n",
                   data->element_count, data->current_element_id, element_name);

        data->id_bytes_received = 0;
        data->state = WEBM_STATE_ELEMENT_SIZE;
        return true;
    }

    return false;
}

// 处理元素大小状态
static bool handle_webm_element_size(WEBMDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset >= buffer_size) {
        return false;
    }

    // 读取第一个字节确定大小长度
    if (data->size_bytes_received == 0) {
        data->size_buffer[0] = buffer[*offset];
        (*offset)++;
        data->size_bytes_received = 1;

        uint8_t size_length = get_vint_length(data->size_buffer[0]);
        if (size_length == 0 || size_length > 8) {
            LANG_PRINT_SIMPLE("[WEBM decoder] Error: Invalid element size\\n",
                              "[WEBM解码器] 错误：无效的元素大小\\n");
            data->state = WEBM_STATE_ERROR;
            return false;
        }

        if (size_length == 1) {
            data->current_element_size = decode_vint(data->size_buffer, 1);
            LANG_PRINT("[WEBM decoder] Element size: %llu\\n",
                       "[WEBM解码器] 元素大小: %llu\\n",
                       (unsigned long long)data->current_element_size);
            data->size_bytes_received = 0;
            data->state = WEBM_STATE_ELEMENT_DATA;
            data->element_data_received = 0;
            return true;
        }
    }

    // 继续读取剩余大小字节
    uint8_t size_length = get_vint_length(data->size_buffer[0]);
    while (data->size_bytes_received < size_length && *offset < buffer_size) {
        data->size_buffer[data->size_bytes_received] = buffer[*offset];
        (*offset)++;
        data->size_bytes_received++;
    }

    if (data->size_bytes_received >= size_length) {
        data->current_element_size = decode_vint(data->size_buffer, size_length);
        LANG_PRINT("[WEBM decoder] Element size: %llu\\n",
                   "[WEBM解码器] 元素大小: %llu\\n",
                   (unsigned long long)data->current_element_size);
        data->size_bytes_received = 0;
        data->state = WEBM_STATE_ELEMENT_DATA;
        data->element_data_received = 0;
        return true;
    }

    return false;
}

// 处理元素数据状态
static bool handle_webm_element_data(WEBMDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    size_t available = buffer_size - *offset;
    size_t remaining = (size_t)(data->current_element_size - data->element_data_received);
    size_t to_process = available < remaining ? available : remaining;

    data->element_data_received += to_process;
    *offset += to_process;

    if (data->element_data_received >= data->current_element_size) {
        // 元素数据完成，继续下一元素
        if (*offset < buffer_size) {
            data->state = WEBM_STATE_ELEMENT_ID;
            data->element_data_received = 0;
        } else {
            data->state = WEBM_STATE_COMPLETE;
        }
        return true;
    }

    return false;
}

// 处理完成状态
static bool handle_webm_complete(WEBMDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("[WEBM decoder] WEBM file processing complete - %u elements\\n",
               "[WEBM解码器] WEBM文件处理完成 - %u 个元素\\n",
               data->element_count);
    *offset = buffer_size;
    return true;
}

// 处理错误状态
static bool handle_webm_error(WEBMDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("[WEBM decoder] Error state encountered\\n", "[WEBM解码器] 遇到错误状态\\n");
    return false;
}

// WEBM解码函数
static size_t webm_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                  bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    WEBMDecoderData* webm_data = (WEBMDecoderData*)decoder->private_data;

    // 更新统计
    webm_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(webm_data, webm_data->buffer_size + length, decoder->mem_category);
    if (webm_data->buffer_capacity < webm_data->buffer_size + length) {
        return 0;
    }

    memcpy(webm_data->buffer + webm_data->buffer_size, data, length);
    webm_data->buffer_size += length;

    // 解析WEBM数据
    size_t offset = 0;
    size_t processed = 0;

    // 状态机解析
    while (offset < webm_data->buffer_size) {
        WEBMStateHandler handler = get_state_handler(webm_data->state);
        if (!handler) {
            LANG_PRINT("[WEBM decoder] Error: No handler for state %d\\n",
                      "[WEBM解码器] 错误：状态 %d 没有处理函数\\n",
                      webm_data->state);
            webm_data->state = WEBM_STATE_ERROR;
            return 0;
        }

        bool success = handler(webm_data, webm_data->buffer, webm_data->buffer_size, &offset);

        if (!success) {
            if (webm_data->state == WEBM_STATE_ERROR) {
                return 0;
            }
            break;
        }

        if (webm_data->state == WEBM_STATE_COMPLETE) {
            processed = offset;
            break;
        }

        processed = offset;
    }

    // 移除已处理的数据
    if (processed > 0) {
        size_t remaining = webm_data->buffer_size - processed;
        if (remaining > 0) {
            memmove(webm_data->buffer, webm_data->buffer + processed, remaining);
        }
        webm_data->buffer_size = remaining;
    }

    LANG_PRINT("[WEBM decoder] Processed %zu bytes, total %zu bytes, is_final: %d\\n",
               "[WEBM解码器] 处理 %zu 字节，累计 %zu 字节，是否结束: %d\\n",
               length, webm_data->total_bytes, is_final);

    // 如果解析完成或is_final为true，返回解码数据
    if ((is_final || webm_data->state == WEBM_STATE_COMPLETE) && webm_data->has_header && webm_data->has_segment) {
        // 模拟解码：假设1920x1080, 30fps, 10秒视频
        size_t frame_size = 1920 * 1080 * 3; // RGB
        size_t total_frames = 30 * 10;
        size_t video_size = frame_size * total_frames;

        if (output_capacity >= video_size) {
            for (size_t i = 0; i < video_size && i < output_capacity; i++) {
                output_buffer[i] = (uint8_t)(i % 256);
            }
            LANG_PRINT("[WEBM decoder] Decoding completed, video size: %zu\\n",
                       "[WEBM解码器] 完成解码，视频大小: %zu\\n",
                       video_size);
            return video_size;
        }
    }

    return 0;
}

// 获取协议名称
static const char* webm_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    WEBMDecoderData* data = (WEBMDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void webm_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        WEBMDecoderData* data = (WEBMDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}
