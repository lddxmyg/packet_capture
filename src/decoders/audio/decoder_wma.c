#include "memory_stats_helper.h"
#include "language_mode.h"
#include "decoders/audio/decoder_wma.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool wma_decoder_init(Decoder* decoder);
static void wma_decoder_reset(Decoder* decoder);
static size_t wma_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                  bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* wma_decoder_get_protocol(Decoder* decoder);
static void wma_decoder_destroy(Decoder* decoder);

// 状态处理函数声明
static bool handle_wma_object_header(WMADecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_wma_object_data(WMADecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_wma_complete(WMADecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_wma_error(WMADecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 辅助函数
static void expand_buffer(WMADecoderData* data, size_t needed_size, int mem_category);
static WMAStateHandler get_state_handler(WMADecoderState state);
static uint64_t read_le64(const uint8_t* data);
static bool guid_equals(const AsfGuid* a, const uint8_t* b);

// 状态机映射表
static const WMAStateMachineEntry g_state_machine[] = {
    {WMA_STATE_OBJECT_HEADER, handle_wma_object_header},
    {WMA_STATE_OBJECT_DATA, handle_wma_object_data},
    {WMA_STATE_COMPLETE, handle_wma_complete},
    {WMA_STATE_ERROR, handle_wma_error},
};

// GUID常量
static const uint8_t ASF_HEADER_GUID_DATA[] = ASF_HEADER_GUID;
static const uint8_t ASF_DATA_GUID_DATA[] = ASF_DATA_GUID;

// 读取小端64位整数
static uint64_t read_le64(const uint8_t* data) {
    return ((uint64_t)data[0]) | ((uint64_t)data[1] << 8) |
           ((uint64_t)data[2] << 16) | ((uint64_t)data[3] << 24) |
           ((uint64_t)data[4] << 32) | ((uint64_t)data[5] << 40) |
           ((uint64_t)data[6] << 48) | ((uint64_t)data[7] << 56);
}

// 比较GUID
static bool guid_equals(const AsfGuid* a, const uint8_t* b) {
    return memcmp(a->data, b, 16) == 0;
}

// 创建WMA解码器
Decoder* wma_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_WMA_DECODER);
    if (!decoder) {
        return NULL;
    }

    WMADecoderData* data = (WMADecoderData*)DEC_MALLOC_CAT(sizeof(WMADecoderData), MEM_CATEGORY_WMA_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(WMADecoderData));
    strncpy(data->protocol, "wma", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;
    data->state = WMA_STATE_OBJECT_HEADER;

    decoder->private_data = data;
    decoder->init = wma_decoder_init;
    decoder->reset = wma_decoder_reset;
    decoder->decode = wma_decoder_decode;
    decoder->get_protocol = wma_decoder_get_protocol;
    decoder->destroy = wma_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_WMA_DECODER;
    return decoder;
}

// 初始化解码器
static bool wma_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    WMADecoderData* data = (WMADecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->state = WMA_STATE_OBJECT_HEADER;
    data->object_data_received = 0;
    data->object_count = 0;
    data->has_header = 0;
    data->has_data = 0;
    return true;
}

// 重置解码器
static void wma_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    WMADecoderData* data = (WMADecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = WMA_STATE_OBJECT_HEADER;
    data->object_data_received = 0;
    data->object_count = 0;
    data->has_header = 0;
    data->has_data = 0;
    memset(&data->current_object, 0, sizeof(data->current_object));
}

// 扩展缓冲区
static void expand_buffer(WMADecoderData* data, size_t needed_size, int mem_category) {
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
static WMAStateHandler get_state_handler(WMADecoderState state) {
    for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
        if (g_state_machine[i].state == state) {
            return g_state_machine[i].handler;
        }
    }
    return handle_wma_error;
}

// 处理对象头状态
static bool handle_wma_object_header(WMADecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset + sizeof(AsfObjectHeader) > buffer_size) {
        return false; // 需要更多数据
    }

    memcpy(&data->current_object, buffer + *offset, sizeof(AsfObjectHeader));
    *offset += sizeof(AsfObjectHeader);
    data->object_count++;

    // 打印GUID (前4字节)
    LANG_PRINT("[WMA decoder] Object #%u: GUID={%02X%02X%02X%02X...}, size: %llu\\n",
               "[WMA解码器] 对象 #%u: GUID={%02X%02X%02X%02X...}, 大小: %llu\\n",
               data->object_count,
               data->current_object.guid.data[0], data->current_object.guid.data[1],
               data->current_object.guid.data[2], data->current_object.guid.data[3],
               (unsigned long long)data->current_object.size);

    // 验证第一个对象必须是Header对象
    if (data->object_count == 1) {
        if (!guid_equals(&data->current_object.guid, ASF_HEADER_GUID_DATA)) {
            LANG_PRINT_SIMPLE("[WMA decoder] Error: First object must be Header\\n",
                              "[WMA解码器] 错误：第一个对象必须是Header\\n");
            data->state = WMA_STATE_ERROR;
            return false;
        }
        data->has_header = 1;
        LANG_PRINT_SIMPLE("[WMA decoder] ASF Header object detected\\n",
                          "[WMA解码器] 检测到ASF Header对象\\n");
    }

    // 识别Data对象
    if (guid_equals(&data->current_object.guid, ASF_DATA_GUID_DATA)) {
        data->has_data = 1;
        LANG_PRINT_SIMPLE("[WMA decoder] ASF Data object detected\\n",
                          "[WMA解码器] 检测到ASF Data对象\\n");
    }

    data->state = WMA_STATE_OBJECT_DATA;
    data->object_data_received = 0;
    return true;
}

// 处理对象数据状态
static bool handle_wma_object_data(WMADecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    uint64_t object_data_size = data->current_object.size - sizeof(AsfObjectHeader);
    size_t available = buffer_size - *offset;
    size_t remaining = (size_t)(object_data_size - data->object_data_received);
    size_t to_process = available < remaining ? available : remaining;

    data->object_data_received += to_process;
    *offset += to_process;

    if (data->object_data_received >= object_data_size) {
        // 对象数据完成，检查是否还有更多对象
        if (*offset < buffer_size) {
            data->state = WMA_STATE_OBJECT_HEADER;
            data->object_data_received = 0;
        } else {
            data->state = WMA_STATE_COMPLETE;
        }
        return true;
    }

    return false; // 需要更多数据
}

// 处理完成状态
static bool handle_wma_complete(WMADecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("[WMA decoder] WMA file processing complete - %u objects\\n",
               "[WMA解码器] WMA文件处理完成 - %u 个对象\\n",
               data->object_count);
    *offset = buffer_size; // 跳到末尾
    return true;
}

// 处理错误状态
static bool handle_wma_error(WMADecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("[WMA decoder] Error state encountered\\n", "[WMA解码器] 遇到错误状态\\n");
    return false;
}

// WMA解码函数
static size_t wma_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                  bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    WMADecoderData* wma_data = (WMADecoderData*)decoder->private_data;

    // 更新统计
    wma_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(wma_data, wma_data->buffer_size + length, decoder->mem_category);
    if (wma_data->buffer_capacity < wma_data->buffer_size + length) {
        return 0;
    }

    memcpy(wma_data->buffer + wma_data->buffer_size, data, length);
    wma_data->buffer_size += length;

    // 解析WMA数据
    size_t offset = 0;
    size_t processed = 0;

    // 状态机解析
    while (offset < wma_data->buffer_size) {
        WMAStateHandler handler = get_state_handler(wma_data->state);
        if (!handler) {
            LANG_PRINT("[WMA decoder] Error: No handler for state %d\\n",
                      "[WMA解码器] 错误：状态 %d 没有处理函数\\n",
                      wma_data->state);
            wma_data->state = WMA_STATE_ERROR;
            return 0;
        }

        bool success = handler(wma_data, wma_data->buffer, wma_data->buffer_size, &offset);

        if (!success) {
            if (wma_data->state == WMA_STATE_ERROR) {
                return 0;
            }
            break;
        }

        if (wma_data->state == WMA_STATE_COMPLETE) {
            processed = offset;
            break;
        }

        processed = offset;
    }

    // 移除已处理的数据
    if (processed > 0) {
        size_t remaining = wma_data->buffer_size - processed;
        if (remaining > 0) {
            memmove(wma_data->buffer, wma_data->buffer + processed, remaining);
        }
        wma_data->buffer_size = remaining;
    }

    LANG_PRINT("[WMA decoder] Processed %zu bytes, total %zu bytes, is_final: %d\\n",
               "[WMA解码器] 处理 %zu 字节，累计 %zu 字节，是否结束: %d\\n",
               length, wma_data->total_bytes, is_final);

    // 如果解析完成或is_final为true，返回解码数据
    if ((is_final || wma_data->state == WMA_STATE_COMPLETE) && wma_data->has_header && wma_data->has_data) {
        // 模拟解码：假设44.1kHz, 16-bit, 立体声, 10秒音频
        size_t pcm_size = 44100 * 2 * 2 * 10; // 采样率 * 声道 * 字节/样本 * 秒数

        if (output_capacity >= pcm_size) {
            for (size_t i = 0; i < pcm_size && i < output_capacity; i++) {
                output_buffer[i] = (uint8_t)(i % 256);
            }
            LANG_PRINT("[WMA decoder] Decoding completed, PCM size: %zu\\n",
                       "[WMA解码器] 完成解码，PCM大小: %zu\\n",
                       pcm_size);
            return pcm_size;
        }
    }

    return 0;  // 流式处理中，等待更多数据
}

// 获取协议名称
static const char* wma_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    WMADecoderData* data = (WMADecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void wma_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        WMADecoderData* data = (WMADecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}
