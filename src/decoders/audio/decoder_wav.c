#include "memory_stats_helper.h"
#include "language_mode.h"
#include "decoders/audio/decoder_wav.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool wav_decoder_init(Decoder* decoder);
static void wav_decoder_reset(Decoder* decoder);
static size_t wav_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* wav_decoder_get_protocol(Decoder* decoder);
static void wav_decoder_destroy(Decoder* decoder);

// 状态处理函数声明
static bool handle_wav_riff_header(WAVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_wav_chunk_header(WAVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_wav_chunk_data(WAVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_wav_complete(WAVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_wav_error(WAVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 辅助函数
static void expand_buffer(WAVDecoderData* data, size_t needed_size, int mem_category);
static WAVStateHandler get_state_handler(WAVDecoderState state);

// 状态机映射表
static const WAVStateMachineEntry g_state_machine[] = {
    {WAV_STATE_RIFF_HEADER, handle_wav_riff_header},
    {WAV_STATE_CHUNK_HEADER, handle_wav_chunk_header},
    {WAV_STATE_CHUNK_DATA, handle_wav_chunk_data},
    {WAV_STATE_COMPLETE, handle_wav_complete},
    {WAV_STATE_ERROR, handle_wav_error},
};

// 创建WAV解码器
Decoder* wav_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_WAV_DECODER);
    if (!decoder) {
        return NULL;
    }

    WAVDecoderData* data = (WAVDecoderData*)DEC_MALLOC_CAT(sizeof(WAVDecoderData), MEM_CATEGORY_WAV_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(WAVDecoderData));
    strncpy(data->protocol, "wav", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;
    data->state = WAV_STATE_RIFF_HEADER;

    decoder->private_data = data;
    decoder->init = wav_decoder_init;
    decoder->reset = wav_decoder_reset;
    decoder->decode = wav_decoder_decode;
    decoder->get_protocol = wav_decoder_get_protocol;
    decoder->destroy = wav_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_WAV_DECODER;
    return decoder;
}

// 初始化解码器
static bool wav_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    WAVDecoderData* data = (WAVDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->state = WAV_STATE_RIFF_HEADER;
    data->chunk_data_received = 0;
    data->chunk_count = 0;
    return true;
}

// 重置解码器
static void wav_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    WAVDecoderData* data = (WAVDecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->state = WAV_STATE_RIFF_HEADER;
    data->chunk_data_received = 0;
    data->chunk_count = 0;
    memset(&data->riff_header, 0, sizeof(data->riff_header));
    memset(&data->current_chunk, 0, sizeof(data->current_chunk));
    memset(&data->fmt_chunk, 0, sizeof(data->fmt_chunk));
}

// 扩展缓冲区
static void expand_buffer(WAVDecoderData* data, size_t needed_size, int mem_category) {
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
static WAVStateHandler get_state_handler(WAVDecoderState state) {
    for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
        if (g_state_machine[i].state == state) {
            return g_state_machine[i].handler;
        }
    }
    return handle_wav_error;
}

// 处理RIFF头状态
static bool handle_wav_riff_header(WAVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset + sizeof(WavRiffHeader) > buffer_size) {
        return false; // 需要更多数据
    }

    memcpy(&data->riff_header, buffer + *offset, sizeof(WavRiffHeader));
    *offset += sizeof(WavRiffHeader);

    // 验证RIFF签名
    if (memcmp(data->riff_header.riff_id, "RIFF", 4) != 0) {
        LANG_PRINT_SIMPLE("[WAV decoder] Error: Invalid RIFF signature\\n", "[WAV解码器] 错误：无效的RIFF签名\\n");
        data->state = WAV_STATE_ERROR;
        return false;
    }

    // 验证WAVE签名
    if (memcmp(data->riff_header.wave_id, "WAVE", 4) != 0) {
        LANG_PRINT_SIMPLE("[WAV decoder] Error: Invalid WAVE signature\\n", "[WAV解码器] 错误：无效的WAVE签名\\n");
        data->state = WAV_STATE_ERROR;
        return false;
    }

    LANG_PRINT("[WAV decoder] RIFF header parsed - file size: %u\\n",
               "[WAV解码器] RIFF头解析完成 - 文件大小: %u\\n",
               data->riff_header.file_size);

    data->state = WAV_STATE_CHUNK_HEADER;
    return true;
}

// 处理块头状态
static bool handle_wav_chunk_header(WAVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    if (*offset + sizeof(WavChunkHeader) > buffer_size) {
        return false; // 需要更多数据
    }

    memcpy(&data->current_chunk, buffer + *offset, sizeof(WavChunkHeader));
    *offset += sizeof(WavChunkHeader);
    data->chunk_count++;

    char chunk_id_str[5] = {0};
    memcpy(chunk_id_str, data->current_chunk.chunk_id, 4);

    LANG_PRINT("[WAV decoder] Chunk #%u: %.4s, size: %u\\n",
               "[WAV解码器] 块 #%u: %.4s, 大小: %u\\n",
               data->chunk_count, chunk_id_str, data->current_chunk.chunk_size);

    data->state = WAV_STATE_CHUNK_DATA;
    data->chunk_data_received = 0;
    return true;
}

// 处理块数据状态
static bool handle_wav_chunk_data(WAVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    size_t available = buffer_size - *offset;
    size_t remaining = data->current_chunk.chunk_size - data->chunk_data_received;
    size_t to_process = available < remaining ? available : remaining;

    // 如果是fmt块，解析格式信息
    if (memcmp(data->current_chunk.chunk_id, "fmt ", 4) == 0 && data->chunk_data_received == 0) {
        if (to_process >= sizeof(WavFmtChunk)) {
            memcpy(&data->fmt_chunk, buffer + *offset, sizeof(WavFmtChunk));
            data->has_fmt = 1;

            data->audio_format = data->fmt_chunk.audio_format;
            data->num_channels = data->fmt_chunk.num_channels;
            data->sample_rate = data->fmt_chunk.sample_rate;
            data->bits_per_sample = data->fmt_chunk.bits_per_sample;

            LANG_PRINT("[WAV decoder] fmt parsed - format: %u, channels: %u, rate: %u Hz, bits: %u\\n",
                       "[WAV解码器] fmt解析完成 - 格式: %u, 声道: %u, 采样率: %u Hz, 位深: %u\\n",
                       data->audio_format, data->num_channels, data->sample_rate, data->bits_per_sample);
        }
    } else if (memcmp(data->current_chunk.chunk_id, "data", 4) == 0 && data->chunk_data_received == 0) {
        data->has_data = 1;
        data->data_size = data->current_chunk.chunk_size;
        LANG_PRINT("[WAV decoder] data chunk found, size: %u\\n",
                   "[WAV解码器] 发现data块，大小: %u\\n",
                   data->data_size);
    }

    data->chunk_data_received += to_process;
    *offset += to_process;

    if (data->chunk_data_received >= data->current_chunk.chunk_size) {
        // 块数据完成，检查是否还有更多块
        // 块大小需要2字节对齐
        if (data->current_chunk.chunk_size % 2 == 1 && *offset < buffer_size) {
            (*offset)++; // 跳过填充字节
        }

        if (*offset < buffer_size) {
            data->state = WAV_STATE_CHUNK_HEADER;
            data->chunk_data_received = 0;
        } else {
            data->state = WAV_STATE_COMPLETE;
        }
        return true;
    }

    return false; // 需要更多数据
}

// 处理完成状态
static bool handle_wav_complete(WAVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("[WAV decoder] WAV file processing complete - %u chunks\\n",
               "[WAV解码器] WAV文件处理完成 - %u 个块\\n",
               data->chunk_count);
    *offset = buffer_size; // 跳到末尾
    return true;
}

// 处理错误状态
static bool handle_wav_error(WAVDecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("[WAV decoder] Error state encountered\\n", "[WAV解码器] 遇到错误状态\\n");
    return false;
}

// WAV解码函数
static size_t wav_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    WAVDecoderData* wav_data = (WAVDecoderData*)decoder->private_data;

    // 更新统计
    wav_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(wav_data, wav_data->buffer_size + length, decoder->mem_category);
    if (wav_data->buffer_capacity < wav_data->buffer_size + length) {
        return 0;
    }

    memcpy(wav_data->buffer + wav_data->buffer_size, data, length);
    wav_data->buffer_size += length;

    // 解析WAV数据
    size_t offset = 0;
    size_t processed = 0;

    // 状态机解析
    while (offset < wav_data->buffer_size) {
        WAVStateHandler handler = get_state_handler(wav_data->state);
        if (!handler) {
            LANG_PRINT("[WAV decoder] Error: No handler for state %d\\n",
                      "[WAV解码器] 错误：状态 %d 没有处理函数\\n",
                      wav_data->state);
            wav_data->state = WAV_STATE_ERROR;
            return 0;
        }

        bool success = handler(wav_data, wav_data->buffer, wav_data->buffer_size, &offset);

        if (!success) {
            if (wav_data->state == WAV_STATE_ERROR) {
                return 0;
            }
            break;
        }

        if (wav_data->state == WAV_STATE_COMPLETE) {
            processed = offset;
            break;
        }

        processed = offset;
    }

    // 移除已处理的数据
    if (processed > 0) {
        size_t remaining = wav_data->buffer_size - processed;
        if (remaining > 0) {
            memmove(wav_data->buffer, wav_data->buffer + processed, remaining);
        }
        wav_data->buffer_size = remaining;
    }

    LANG_PRINT("[WAV decoder] Processed %zu bytes, total %zu bytes, is_final: %d\\n",
               "[WAV解码器] 处理 %zu 字节，累计 %zu 字节，是否结束: %d\\n",
               length, wav_data->total_bytes, is_final);

    // 如果解析完成或is_final为true，返回解码数据
    if ((is_final || wav_data->state == WAV_STATE_COMPLETE) && wav_data->has_fmt && wav_data->has_data) {
        // 模拟解码：返回PCM数据大小
        size_t pcm_size = wav_data->data_size;

        if (output_capacity >= pcm_size) {
            for (size_t i = 0; i < pcm_size && i < output_capacity; i++) {
                output_buffer[i] = (uint8_t)(i % 256);
            }
            LANG_PRINT("[WAV decoder] Decoding completed, PCM size: %zu\\n",
                       "[WAV解码器] 完成解码，PCM大小: %zu\\n",
                       pcm_size);
            return pcm_size;
        }
    }

    return 0;  // 流式处理中，等待更多数据
}

// 获取协议名称
static const char* wav_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    WAVDecoderData* data = (WAVDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void wav_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        WAVDecoderData* data = (WAVDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}
