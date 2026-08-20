#include "decoders/video/decoder_mp4.h"
#include "memory_stats_helper.h"
#include "language_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool mp4_decoder_init(Decoder* decoder);
static void mp4_decoder_reset(Decoder* decoder);
static size_t mp4_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* mp4_decoder_get_protocol(Decoder* decoder);
static void mp4_decoder_destroy(Decoder* decoder);
static void* mp4_decoder_get_metadata(Decoder* decoder);
static void mp4_decoder_free_metadata(void* metadata);

// 状态处理函数声明
static bool handle_mp4_box_header(MP4DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_mp4_box_extended(MP4DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_mp4_box_data(MP4DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_mp4_complete(MP4DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);
static bool handle_mp4_error(MP4DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset);

// 辅助函数
static void expand_buffer(MP4DecoderData* data, size_t needed_size, int mem_category);
static MP4StateHandler get_state_handler(MP4DecoderState state);
static uint32_t read_be32(const uint8_t* data);
static uint64_t read_be64(const uint8_t* data);
static void parse_ftyp_box(MP4DecoderData* data, const uint8_t* box_data, size_t box_size);
static void parse_mvhd_box(MP4DecoderData* data, const uint8_t* box_data, size_t box_size);
static void parse_tkhd_box(MP4DecoderData* data, const uint8_t* box_data, size_t box_size);

// 状态机映射表
static const MP4StateMachineEntry g_state_machine[] = {
    {MP4_STATE_BOX_HEADER, handle_mp4_box_header},
    {MP4_STATE_BOX_EXTENDED, handle_mp4_box_extended},
    {MP4_STATE_BOX_DATA, handle_mp4_box_data},
    {MP4_STATE_COMPLETE, handle_mp4_complete},
    {MP4_STATE_ERROR, handle_mp4_error},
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

// 创建MP4解码器
Decoder* mp4_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_MP4_DECODER);
    if (!decoder) {
        return NULL;
    }

    MP4DecoderData* data = (MP4DecoderData*)DEC_MALLOC_CAT(sizeof(MP4DecoderData), MEM_CATEGORY_MP4_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(MP4DecoderData));
    strncpy(data->protocol, "mp4", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;

    // 初始状态为等待Box头
    data->state = MP4_STATE_BOX_HEADER;
    data->bytes_needed = 8;  // Box头需要8字节
    data->data_received = 0;

    decoder->private_data = data;
    decoder->init = mp4_decoder_init;
    decoder->reset = mp4_decoder_reset;
    decoder->decode = mp4_decoder_decode;
    decoder->get_protocol = mp4_decoder_get_protocol;
    decoder->destroy = mp4_decoder_destroy;
    decoder->get_metadata = mp4_decoder_get_metadata;
    decoder->free_metadata = mp4_decoder_free_metadata;

    decoder->mem_category = MEM_CATEGORY_MP4_DECODER;
    return decoder;
}

// 初始化解码器
static bool mp4_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    MP4DecoderData* data = (MP4DecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->box_count = 0;

    // 重置状态机
    data->state = MP4_STATE_BOX_HEADER;
    data->bytes_needed = 8;
    data->data_received = 0;
    data->box_data_received = 0;

    return true;
}

// 重置解码器
static void mp4_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    MP4DecoderData* data = (MP4DecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->box_count = 0;

    // 重置状态机
    data->state = MP4_STATE_BOX_HEADER;
    data->bytes_needed = 8;
    data->data_received = 0;
    data->box_data_received = 0;
    data->current_box_size = 0;
    data->current_box_size_64 = 0;
    data->current_box_type = 0;
}

// 扩展缓冲区
static void expand_buffer(MP4DecoderData* data, size_t needed_size, int mem_category) {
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
static MP4StateHandler get_state_handler(MP4DecoderState state) {
    for (size_t i = 0; i < sizeof(g_state_machine) / sizeof(g_state_machine[0]); i++) {
        if (g_state_machine[i].state == state) {
            return g_state_machine[i].handler;
        }
    }
    return handle_mp4_error;
}

// 解析ftyp box
static void parse_ftyp_box(MP4DecoderData* data, const uint8_t* box_data, size_t box_size) {
    if (box_size < 8) return;

    memcpy(data->major_brand, box_data, 4);
    data->major_brand[4] = '\0';
    data->minor_version = read_be32(box_data + 4);
    data->found_ftyp = true;

    LANG_PRINT("  [MP4 decoder] ftyp box: major_brand='%s', minor_version=%u\n",
               "[MP4解码器] ftyp box: major_brand='%s', minor_version=%u\n",
               data->major_brand, data->minor_version);
}

// 解析mvhd box
static void parse_mvhd_box(MP4DecoderData* data, const uint8_t* box_data, size_t box_size) {
    if (box_size < 24) return;

    uint8_t version = box_data[0];

    if (version == 0) {
        data->timescale = read_be32(box_data + 12);
        data->duration = read_be32(box_data + 16);
    } else if (version == 1) {
        data->timescale = read_be32(box_data + 20);
        data->duration = read_be64(box_data + 24);
    }

    if (data->timescale > 0) {
        data->duration_ms = (data->duration * 1000) / data->timescale;
    }

    LANG_PRINT("  [MP4 decoder] mvhd box: timescale=%u, duration=%llu ticks, %llu ms\n",
               "[MP4解码器] mvhd box: timescale=%u, duration=%llu ticks, %llu ms\n",
               data->timescale, (unsigned long long)data->duration,
               (unsigned long long)data->duration_ms);
}

// 解析tkhd box
static void parse_tkhd_box(MP4DecoderData* data, const uint8_t* box_data, size_t box_size) {
    if (box_size < 24) return;

    uint8_t version = box_data[0];
    uint32_t track_id;

    if (version == 0) {
        track_id = read_be32(box_data + 12);
    } else if (version == 1) {
        track_id = read_be32(box_data + 20);
    } else {
        return;
    }

    data->track_count++;

    LANG_PRINT("  [MP4 decoder] tkhd box: track_id=%u\n",
               "[MP4解码器] tkhd box: track_id=%u\n", track_id);
}

// 处理Box头状态
static bool handle_mp4_box_header(MP4DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    // 收集8字节Box头
    while (data->data_received < 8 && *offset < buffer_size) {
        data->box_header_buffer[data->data_received] = buffer[*offset];
        (*offset)++;
        data->data_received++;
    }

    if (data->data_received < 8) {
        data->bytes_needed = 8 - data->data_received;
        return false; // 需要更多数据
    }

    // 解析Box头
    data->current_box_size = read_be32(data->box_header_buffer);
    data->current_box_type = read_be32(data->box_header_buffer + 4);
    data->box_count++;

    // 转换FourCC为字符串
    char type_str[5] = {0};
    type_str[0] = (data->current_box_type >> 24) & 0xFF;
    type_str[1] = (data->current_box_type >> 16) & 0xFF;
    type_str[2] = (data->current_box_type >> 8) & 0xFF;
    type_str[3] = data->current_box_type & 0xFF;

    // 验证第一个Box必须是ftyp
    if (data->box_count == 1) {
        if (data->current_box_type != MP4_BOX_FTYP) {
            LANG_PRINT_SIMPLE("  [MP4 decoder] Error: First box must be ftyp\n",
                              "[MP4解码器] 错误：第一个Box必须是ftyp\n");
            data->state = MP4_STATE_ERROR;
            return false;
        }
    }

    // 处理特殊size值
    if (data->current_box_size == 1) {
        // 需要读取64位扩展大小
        LANG_PRINT("  [MP4 decoder] Box #%u: type=%.4s, size=1 (extended size)\n",
                   "[MP4解码器] Box #%u: 类型=%.4s, 大小=1 (扩展大小)\n",
                   data->box_count, type_str);
        data->state = MP4_STATE_BOX_EXTENDED;
        data->bytes_needed = 8;
        data->data_received = 0;
        return true;
    } else if (data->current_box_size == 0) {
        // size==0表示box延伸到文件末尾
        LANG_PRINT("  [MP4 decoder] Box #%u: type=%.4s, size=to EOF\n",
                   "[MP4解码器] Box #%u: 类型=%.4s, 大小=到文件末尾\n",
                   data->box_count, type_str);
        data->current_box_data_size = 0;
        data->state = MP4_STATE_BOX_DATA;
        data->box_data_received = 0;
        data->data_received = 0;
        return true;
    } else {
        LANG_PRINT("  [MP4 decoder] Box #%u: type=%.4s, size=%u\n",
                   "[MP4解码器] Box #%u: 类型=%.4s, 大小=%u\n",
                   data->box_count, type_str, data->current_box_size);
        data->current_box_data_size = data->current_box_size - 8;
        data->state = MP4_STATE_BOX_DATA;
        data->box_data_received = 0;
        data->data_received = 0;
        return true;
    }
}

// 处理扩展大小状态
static bool handle_mp4_box_extended(MP4DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    // 收集8字节扩展大小
    while (data->data_received < 8 && *offset < buffer_size) {
        data->box_header_buffer[8 + data->data_received] = buffer[*offset];
        (*offset)++;
        data->data_received++;
    }

    if (data->data_received < 8) {
        data->bytes_needed = 8 - data->data_received;
        return false; // 需要更多数据
    }

    data->current_box_size_64 = read_be64(data->box_header_buffer + 8);

    char type_str[5] = {0};
    type_str[0] = (data->current_box_type >> 24) & 0xFF;
    type_str[1] = (data->current_box_type >> 16) & 0xFF;
    type_str[2] = (data->current_box_type >> 8) & 0xFF;
    type_str[3] = data->current_box_type & 0xFF;

    LANG_PRINT("  [MP4 decoder] Box #%u extended size: %llu\n",
               "[MP4解码器] Box #%u 扩展大小: %llu\n",
               data->box_count, (unsigned long long)data->current_box_size_64);

    data->current_box_data_size = data->current_box_size_64 - 16;
    data->state = MP4_STATE_BOX_DATA;
    data->box_data_received = 0;
    data->data_received = 0;
    return true;
}

// 处理Box数据状态
static bool handle_mp4_box_data(MP4DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    // 如果size==0，跳过所有剩余数据
    if (data->current_box_size == 0) {
        *offset = buffer_size;
        data->state = MP4_STATE_COMPLETE;
        return true;
    }

    size_t available = buffer_size - *offset;
    size_t remaining = data->current_box_data_size - data->box_data_received;
    size_t to_process = available < remaining ? available : remaining;

    // 如果是需要解析的Box类型，保存数据
    bool need_parse = false;
    if (data->current_box_type == MP4_BOX_FTYP ||
        data->current_box_type == MP4_BOX_MVHD ||
        data->current_box_type == MP4_BOX_TKHD) {
        need_parse = true;

        // 扩展缓冲区并保存数据
        expand_buffer(data, data->box_data_received + to_process, MEM_CATEGORY_MP4_DECODER);
        if (data->buffer_capacity >= data->box_data_received + to_process) {
            memcpy(data->buffer + data->box_data_received, buffer + *offset, to_process);
        }
    }

    // 识别Box类型
    if (data->box_data_received == 0) {
        if (data->current_box_type == MP4_BOX_MOOV) {
            data->found_moov = true;
            data->parsed_moov = true;
            LANG_PRINT_SIMPLE("  [MP4 decoder] Movie Box detected\n",
                              "[MP4解码器] 检测到电影Box\n");
        } else if (data->current_box_type == MP4_BOX_MDAT) {
            data->found_mdat = true;
            LANG_PRINT_SIMPLE("  [MP4 decoder] Media Data Box detected\n",
                              "[MP4解码器] 检测到媒体数据Box\n");
        }
    }

    data->box_data_received += to_process;
    *offset += to_process;

    if (data->box_data_received >= data->current_box_data_size) {
        // Box数据完成，解析特定Box
        if (need_parse && data->buffer) {
            if (data->current_box_type == MP4_BOX_FTYP) {
                parse_ftyp_box(data, data->buffer, data->box_data_received);
            } else if (data->current_box_type == MP4_BOX_MVHD) {
                parse_mvhd_box(data, data->buffer, data->box_data_received);
            } else if (data->current_box_type == MP4_BOX_TKHD) {
                parse_tkhd_box(data, data->buffer, data->box_data_received);
            }
        }

        // 检查是否还有更多Box
        if (*offset < buffer_size) {
            data->state = MP4_STATE_BOX_HEADER;
            data->bytes_needed = 8;
            data->data_received = 0;
            data->box_data_received = 0;
        } else {
            data->state = MP4_STATE_COMPLETE;
        }
        return true;
    }

    return false; // 需要更多数据
}

// 处理完成状态
static bool handle_mp4_complete(MP4DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT("  [MP4 decoder] MP4 file processing complete - %u boxes\n",
               "[MP4解码器] MP4文件处理完成 - %u 个Box\n",
               data->box_count);
    *offset = buffer_size;
    return true;
}

// 处理错误状态
static bool handle_mp4_error(MP4DecoderData* data, const uint8_t* buffer, size_t buffer_size, size_t* offset) {
    LANG_PRINT_SIMPLE("  [MP4 decoder] Error state encountered\n", "[MP4解码器] 遇到错误状态\n");
    return false;
}

// MP4解码函数
static size_t mp4_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    MP4DecoderData* mp4_data = (MP4DecoderData*)decoder->private_data;

    // 更新统计
    mp4_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(mp4_data, mp4_data->buffer_size + length, decoder->mem_category);
    if (mp4_data->buffer_capacity < mp4_data->buffer_size + length) {
        return 0;
    }

    memcpy(mp4_data->buffer + mp4_data->buffer_size, data, length);
    mp4_data->buffer_size += length;

    // 解析MP4数据
    size_t offset = 0;
    size_t processed = 0;

    // 状态机解析
    while (offset < mp4_data->buffer_size) {
        MP4StateHandler handler = get_state_handler(mp4_data->state);
        if (!handler) {
            LANG_PRINT("  [MP4 decoder] Error: No handler for state %d\n",
                      "[MP4解码器] 错误：状态 %d 没有处理函数\n",
                      mp4_data->state);
            mp4_data->state = MP4_STATE_ERROR;
            return 0;
        }

        bool success = handler(mp4_data, mp4_data->buffer, mp4_data->buffer_size, &offset);

        if (!success) {
            if (mp4_data->state == MP4_STATE_ERROR) {
                return 0;
            }
            break;
        }

        if (mp4_data->state == MP4_STATE_COMPLETE) {
            processed = offset;
            break;
        }

        processed = offset;
    }

    // 移除已处理的数据
    if (processed > 0) {
        size_t remaining = mp4_data->buffer_size - processed;
        if (remaining > 0) {
            memmove(mp4_data->buffer, mp4_data->buffer + processed, remaining);
        }
        mp4_data->buffer_size = remaining;
    }

    LANG_PRINT("  [MP4 decoder] Processed %zu bytes, total %zu bytes, is_final: %d\n",
               "[MP4解码器] 处理 %zu 字节，累计 %zu 字节，是否结束: %d\n",
               length, mp4_data->total_bytes, is_final);

    if (is_final) {
        mp4_data->parsing_complete = true;
        LANG_PRINT_SIMPLE("  [MP4 decoder] Parsing completed\n", "[MP4解码器] 解析完成\n");
    }

    // MP4解码器主要用于元数据提取，不产生输出数据
    return 0;
}

// 获取协议名称
static const char* mp4_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    MP4DecoderData* data = (MP4DecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void mp4_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        MP4DecoderData* data = (MP4DecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}

// 获取MP4元数据
static void* mp4_decoder_get_metadata(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;

    MP4DecoderData* data = (MP4DecoderData*)decoder->private_data;

    DecoderMetadata* metadata = (DecoderMetadata*)DEC_MALLOC(decoder, sizeof(DecoderMetadata));
    if (!metadata) {
        return NULL;
    }

    memset(metadata, 0, sizeof(DecoderMetadata));

    metadata->format_name = "MP4";
    metadata->mime_type = "video/mp4";
    metadata->has_video = data->has_video;
    metadata->has_audio = data->has_audio;
    metadata->duration_ms = data->duration_ms;
    metadata->file_size = data->file_size;
    metadata->stream_count = data->track_count;
    metadata->parse_errors = data->parse_errors;
    metadata->is_complete = data->parsing_complete;

    if (data->has_video) {
        metadata->video_width = data->video_width;
        metadata->video_height = data->video_height;
        metadata->frame_rate_num = data->video_frame_rate_num;
        metadata->frame_rate_den = data->video_frame_rate_den;
        metadata->total_frames = data->video_total_frames;
        metadata->codec_name = data->video_codec[0] ? data->video_codec : "Unknown";
        metadata->video_stream_index = data->video_track_id;
    }

    if (data->has_audio) {
        metadata->audio_sample_rate = data->audio_sample_rate;
        metadata->audio_channels = data->audio_channels;
        metadata->audio_bits_per_sample = data->audio_bits_per_sample;
        metadata->codec_name = data->audio_codec[0] ? data->audio_codec : "Unknown";
        metadata->audio_stream_index = data->audio_track_id;
    }

    return metadata;
}

// 释放MP4元数据
static void mp4_decoder_free_metadata(void* metadata) {
    if (!metadata) return;

    DecoderMetadata* mp4_metadata = (DecoderMetadata*)metadata;

    if (mp4_metadata->format_specific_data) {
        DEC_FREE_CAT(mp4_metadata->format_specific_data);
    }

    DEC_FREE_CAT(mp4_metadata);
}
