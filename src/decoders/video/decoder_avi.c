#include "decoders/video/decoder_avi.h"
#include "memory_stats_helper.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool avi_decoder_init(Decoder* decoder);
static void avi_decoder_reset(Decoder* decoder);
static size_t avi_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* avi_decoder_get_protocol(Decoder* decoder);
static void avi_decoder_destroy(Decoder* decoder);

// 辅助函数
static uint32_t read_le32(const uint8_t* data);
static uint16_t read_le16(const uint8_t* data);
static void parse_riff_header(AVIDecoderData* data, const uint8_t* buffer);
static void parse_chunk_header(AVIDecoderData* data, const uint8_t* buffer);
static void parse_list_header(AVIDecoderData* data, const uint8_t* buffer);
static void process_avi_chunk(AVIDecoderData* data, const uint8_t* buffer, size_t length);
static void expand_buffer(AVIDecoderData* data, size_t needed_size, int mem_category);

// 新的解析函数
static bool parse_avi_main_header(AVIDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_stream_header(AVIDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_video_format(AVIDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_audio_format(AVIDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_index_chunk(AVIDecoderData* data, const uint8_t* buffer, size_t length);
static void process_movi_chunk(AVIDecoderData* data, const uint8_t* buffer, size_t length);
static void calculate_frame_rate(AVIDecoderData* data);

// 创建AVI解码器
Decoder* avi_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_AVI_DECODER);
    if (!decoder) {
        return NULL;
    }

    AVIDecoderData* data = (AVIDecoderData*)DEC_MALLOC_CAT(sizeof(AVIDecoderData), MEM_CATEGORY_AVI_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(AVIDecoderData));
    strncpy(data->protocol, "avi", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;

    // 初始化AVI特定字段
    data->chunk_count = 0;
    data->list_count = 0;
    data->stream_count = 0;
    data->stream_headers = NULL;

    // 初始化视频流信息
    data->video_stream_index = 0xFFFFFFFF; // 无效索引
    data->width = 0;
    data->height = 0;
    data->frame_rate_num = 0;
    data->frame_rate_den = 0;
    data->total_frames = 0;
    data->video_format_size = 0;
    data->video_format_data = NULL;

    // 初始化音频流信息
    data->audio_stream_index = 0xFFFFFFFF; // 无效索引
    data->audio_sample_rate = 0;
    data->audio_channels = 0;
    data->audio_bits_per_sample = 0;
    data->audio_format_size = 0;
    data->audio_format_data = NULL;

    // 初始化索引管理
    data->index_entries = NULL;
    data->index_count = 0;
    data->index_capacity = 0;

    // 初始状态：等待RIFF头 (12字节)
    data->state = AVI_STATE_RIFF_HEADER;
    data->current_list_type = AVI_LIST_NONE;
    data->bytes_needed = sizeof(AVIRIFFHeader);
    data->data_received = 0;
    data->list_remaining = 0;
    data->current_stream_index = 0;

    decoder->private_data = data;
    decoder->init = avi_decoder_init;
    decoder->reset = avi_decoder_reset;
    decoder->decode = avi_decoder_decode;
    decoder->get_protocol = avi_decoder_get_protocol;
    decoder->destroy = avi_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_AVI_DECODER;
    return decoder;
}

// 初始化解码器
static bool avi_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    AVIDecoderData* data = (AVIDecoderData*)decoder->private_data;

    // 释放动态分配的内存
    if (data->stream_headers) {
        DEC_FREE_CAT(data->stream_headers);
        data->stream_headers = NULL;
    }
    if (data->video_format_data) {
        DEC_FREE_CAT(data->video_format_data);
        data->video_format_data = NULL;
    }
    if (data->audio_format_data) {
        DEC_FREE_CAT(data->audio_format_data);
        data->audio_format_data = NULL;
    }
    if (data->index_entries) {
        DEC_FREE_CAT(data->index_entries);
        data->index_entries = NULL;
    }

    data->total_bytes = 0;
    data->buffer_size = 0;
    data->chunk_count = 0;
    data->list_count = 0;
    data->stream_count = 0;

    // 重置视频流信息
    data->video_stream_index = 0xFFFFFFFF;
    data->width = 0;
    data->height = 0;
    data->frame_rate_num = 0;
    data->frame_rate_den = 0;
    data->total_frames = 0;
    data->video_format_size = 0;

    // 重置音频流信息
    data->audio_stream_index = 0xFFFFFFFF;
    data->audio_sample_rate = 0;
    data->audio_channels = 0;
    data->audio_bits_per_sample = 0;
    data->audio_format_size = 0;

    // 重置索引管理
    data->index_count = 0;
    data->index_capacity = 0;

    // 重置状态
    data->state = AVI_STATE_RIFF_HEADER;
    data->current_list_type = AVI_LIST_NONE;
    data->bytes_needed = sizeof(AVIRIFFHeader);
    data->data_received = 0;
    data->list_remaining = 0;
    data->current_stream_index = 0;

    memset(&data->riff_header, 0, sizeof(data->riff_header));
    memset(&data->current_chunk, 0, sizeof(data->current_chunk));
    memset(&data->current_list, 0, sizeof(data->current_list));
    memset(&data->main_header, 0, sizeof(data->main_header));

    return true;
}

// 重置解码器
static void avi_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    AVIDecoderData* data = (AVIDecoderData*)decoder->private_data;

    // 不清除动态分配的内存，只重置状态
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->chunk_count = 0;
    data->list_count = 0;

    // 重置视频流信息（不清除格式数据）
    data->video_stream_index = 0xFFFFFFFF;
    data->width = 0;
    data->height = 0;
    data->frame_rate_num = 0;
    data->frame_rate_den = 0;
    data->total_frames = 0;

    // 重置音频流信息（不清除格式数据）
    data->audio_stream_index = 0xFFFFFFFF;
    data->audio_sample_rate = 0;
    data->audio_channels = 0;
    data->audio_bits_per_sample = 0;

    // 重置索引计数（不清除索引数组）
    data->index_count = 0;

    // 重置状态
    data->state = AVI_STATE_RIFF_HEADER;
    data->current_list_type = AVI_LIST_NONE;
    data->bytes_needed = sizeof(AVIRIFFHeader);
    data->data_received = 0;
    data->list_remaining = 0;
    data->current_stream_index = 0;

    memset(&data->riff_header, 0, sizeof(data->riff_header));
    memset(&data->current_chunk, 0, sizeof(data->current_chunk));
    memset(&data->current_list, 0, sizeof(data->current_list));
    memset(&data->main_header, 0, sizeof(data->main_header));
}

// 读取小端序32位整数
static uint32_t read_le32(const uint8_t* data) {
    return ((uint32_t)data[3] << 24) |
           ((uint32_t)data[2] << 16) |
           ((uint32_t)data[1] << 8) |
           (uint32_t)data[0];
}

// 读取小端序16位整数
static uint16_t read_le16(const uint8_t* data) {
    return ((uint16_t)data[1] << 8) | (uint16_t)data[0];
}

// 解析RIFF头
static void parse_riff_header(AVIDecoderData* data, const uint8_t* buffer) {
    memcpy(&data->riff_header, buffer, sizeof(AVIRIFFHeader));

    printf("[AVI解码器] RIFF头解析成功:\n");
    printf("  RIFF ID: %c%c%c%c\n",
           data->riff_header.riff_id[0], data->riff_header.riff_id[1],
           data->riff_header.riff_id[2], data->riff_header.riff_id[3]);
    printf("  文件大小: %u 字节\n", data->riff_header.file_size);
    printf("  AVI ID: %c%c%c%c\n",
           data->riff_header.avi_id[0], data->riff_header.avi_id[1],
           data->riff_header.avi_id[2], data->riff_header.avi_id[3]);
}

// 解析块头
static void parse_chunk_header(AVIDecoderData* data, const uint8_t* buffer) {
    memcpy(&data->current_chunk, buffer, sizeof(AVIChunkHeader));
    data->current_chunk.chunk_size = read_le32(buffer + 4);

    printf("[AVI解码器] 块头解析成功 (块#%u):\n", data->chunk_count + 1);
    printf("  块ID: %c%c%c%c\n",
           data->current_chunk.chunk_id[0], data->current_chunk.chunk_id[1],
           data->current_chunk.chunk_id[2], data->current_chunk.chunk_id[3]);
    printf("  块大小: %u 字节\n", data->current_chunk.chunk_size);
}

// 解析列表头
static void parse_list_header(AVIDecoderData* data, const uint8_t* buffer) {
    memcpy(&data->current_list, buffer, sizeof(AVIListHeader));
    data->current_list.list_size = read_le32(buffer + 4);

    printf("[AVI解码器] 列表头解析成功 (列表#%u):\n", data->list_count + 1);
    printf("  列表ID: %c%c%c%c\n",
           data->current_list.list_id[0], data->current_list.list_id[1],
           data->current_list.list_id[2], data->current_list.list_id[3]);
    printf("  列表大小: %u 字节\n", data->current_list.list_size);
    printf("  列表类型: %c%c%c%c\n",
           data->current_list.list_type[0], data->current_list.list_type[1],
           data->current_list.list_type[2], data->current_list.list_type[3]);

    // 设置列表类型
    if (memcmp(data->current_list.list_type, AVI_LIST_HDRL_TYPE, 4) == 0) {
        data->current_list_type = AVI_LIST_HDRL;
        printf("  进入hdrl列表（头列表）\n");
    } else if (memcmp(data->current_list.list_type, AVI_LIST_MOVI_TYPE, 4) == 0) {
        data->current_list_type = AVI_LIST_MOVI;
        printf("  进入movi列表（数据列表）\n");
    } else if (memcmp(data->current_list.list_type, AVI_LIST_INFO_TYPE, 4) == 0) {
        data->current_list_type = AVI_LIST_INFO;
        printf("  进入info列表（信息列表）\n");
    } else {
        data->current_list_type = AVI_LIST_NONE;
        printf("  未知列表类型\n");
    }

    // 设置列表中剩余字节数（不包括LIST和list_type）
    data->list_remaining = data->current_list.list_size - 4;
}

// 处理AVI块数据
static void process_avi_chunk(AVIDecoderData* data, const uint8_t* buffer, size_t length) {
    // 根据当前列表类型处理块
    if (data->current_list_type == AVI_LIST_HDRL) {
        // 在hdrl列表中，处理头部块
        if (memcmp(data->current_chunk.chunk_id, AVI_CHUNK_AVIH, 4) == 0) {
            parse_avi_main_header(data, buffer, length);
        } else if (memcmp(data->current_chunk.chunk_id, AVI_CHUNK_STRH, 4) == 0) {
            parse_stream_header(data, buffer, length);
        } else if (memcmp(data->current_chunk.chunk_id, AVI_CHUNK_STRF, 4) == 0) {
            // 根据当前流类型决定是视频还是音频格式
            if (data->current_stream_index < data->stream_count) {
                AVIStreamHeader* stream = &data->stream_headers[data->current_stream_index];
                if (memcmp(stream->stream_type, AVI_STREAM_VIDEO, 4) == 0) {
                    parse_video_format(data, buffer, length);
                } else if (memcmp(stream->stream_type, AVI_STREAM_AUDIO, 4) == 0) {
                    parse_audio_format(data, buffer, length);
                } else {
                    printf("[AVI解码器] 未知流类型的strf块: %.4s\n", stream->stream_type);
                }
            } else {
                printf("[AVI解码器] 警告：strf块没有对应的流头\n");
            }
        } else if (memcmp(data->current_chunk.chunk_id, AVI_CHUNK_STRN, 4) == 0) {
            printf("[AVI解码器] 流名称块，大小: %zu 字节\n", length);
            if (length > 0 && buffer[length-1] == '\0') {
                printf("  流名称: %s\n", buffer);
            }
        }
    } else if (data->current_list_type == AVI_LIST_MOVI) {
        // 在movi列表中，处理数据块
        process_movi_chunk(data, buffer, length);
    } else if (data->current_list_type == AVI_LIST_INFO) {
        // 在info列表中，处理信息块
        printf("[AVI解码器] 信息块: %.4s, 大小: %zu 字节\n",
               data->current_chunk.chunk_id, length);
    } else {
        // 不在列表中或列表类型未知
        if (memcmp(data->current_chunk.chunk_id, AVI_CHUNK_IDX1, 4) == 0) {
            parse_index_chunk(data, buffer, length);
        } else if (memcmp(data->current_chunk.chunk_id, AVI_CHUNK_JUNK, 4) == 0) {
            printf("[AVI解码器] JUNK块，大小: %zu 字节（已跳过）\n", length);
        } else {
            printf("[AVI解码器] 未知块: %.4s, 大小: %zu 字节\n",
                   data->current_chunk.chunk_id, length);
        }
    }
}

// 扩展缓冲区
static void expand_buffer(AVIDecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;

    size_t new_capacity = data->buffer_capacity * 2;
    if (new_capacity < needed_size) new_capacity = needed_size;
    if (new_capacity < 1024) new_capacity = 1024;

    uint8_t* new_buffer = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_capacity, mem_category);
    if (!new_buffer) return;

    data->buffer = new_buffer;
    data->buffer_capacity = new_capacity;
}

// 解析AVI主文件头 (avih块)
static bool parse_avi_main_header(AVIDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 56) {
        printf("[AVI解码器] 错误：AVI主文件头太小 (%zu < 56)\n", length);
        return false;
    }

    AVIMainHeader* header = &data->main_header;
    header->microsec_per_frame = read_le32(buffer);
    header->max_bytes_per_sec = read_le32(buffer + 4);
    header->padding_granularity = read_le32(buffer + 8);
    header->flags = read_le32(buffer + 12);
    header->total_frames = read_le32(buffer + 16);
    header->initial_frames = read_le32(buffer + 20);
    header->streams = read_le32(buffer + 24);
    header->suggested_buffer_size = read_le32(buffer + 28);
    header->width = read_le32(buffer + 32);
    header->height = read_le32(buffer + 36);
    header->reserved[0] = read_le32(buffer + 40);
    header->reserved[1] = read_le32(buffer + 44);
    header->reserved[2] = read_le32(buffer + 48);
    header->reserved[3] = read_le32(buffer + 52);

    // 存储关键元数据
    data->width = header->width;
    data->height = header->height;
    data->total_frames = header->total_frames;

    printf("[AVI解码器] AVI主文件头解析成功:\n");
    printf("  尺寸: %ux%u 像素\n", header->width, header->height);
    printf("  每帧微秒: %u\n", header->microsec_per_frame);
    printf("  最大字节/秒: %u\n", header->max_bytes_per_sec);
    printf("  总帧数: %u\n", header->total_frames);
    printf("  流数量: %u\n", header->streams);
    printf("  标志: 0x%08X\n", header->flags);

    // 计算帧率
    calculate_frame_rate(data);

    return true;
}

// 解析流头 (strh块)
static bool parse_stream_header(AVIDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 56) {
        printf("[AVI解码器] 错误：流头太小 (%zu < 56)\n", length);
        return false;
    }

    // 分配或扩展流头数组
    if (data->stream_count >= 16) { // 合理限制
        printf("[AVI解码器] 警告：流数量超过限制\n");
        return false;
    }

    size_t new_count = data->stream_count + 1;
    AVIStreamHeader* new_headers = (AVIStreamHeader*)DEC_REALLOC_CAT(
        data->stream_headers, new_count * sizeof(AVIStreamHeader), MEM_CATEGORY_AVI_DECODER);
    if (!new_headers) {
        printf("[AVI解码器] 错误：分配流头内存失败\n");
        return false;
    }

    data->stream_headers = new_headers;
    AVIStreamHeader* header = &data->stream_headers[data->stream_count];

    memcpy(header->stream_type, buffer, 4);
    memcpy(header->codec, buffer + 4, 4);
    header->flags = read_le32(buffer + 8);
    header->priority = read_le16(buffer + 12);
    header->language = read_le16(buffer + 14);
    header->initial_frames = read_le32(buffer + 16);
    header->scale = read_le32(buffer + 20);
    header->rate = read_le32(buffer + 24);
    header->start = read_le32(buffer + 28);
    header->length = read_le32(buffer + 32);
    header->suggested_buffer_size = read_le32(buffer + 36);
    header->quality = read_le32(buffer + 40);
    header->sample_size = read_le32(buffer + 44);
    header->rect.left = read_le16(buffer + 48);
    header->rect.top = read_le16(buffer + 50);
    header->rect.right = read_le16(buffer + 52);
    header->rect.bottom = read_le16(buffer + 54);

    // 识别流类型
    if (memcmp(header->stream_type, AVI_STREAM_VIDEO, 4) == 0) {
        if (data->video_stream_index == 0xFFFFFFFF) {
            data->video_stream_index = data->stream_count;
            printf("[AVI解码器] 发现视频流 (索引: %u)\n", data->video_stream_index);
        }
    } else if (memcmp(header->stream_type, AVI_STREAM_AUDIO, 4) == 0) {
        if (data->audio_stream_index == 0xFFFFFFFF) {
            data->audio_stream_index = data->stream_count;
            printf("[AVI解码器] 发现音频流 (索引: %u)\n", data->audio_stream_index);
        }
    }

    printf("[AVI解码器] 流头解析成功 (流#%u):\n", data->stream_count);
    printf("  流类型: %.4s\n", header->stream_type);
    printf("  编解码器: %.4s\n", header->codec);
    printf("  时间尺度: %u/%u\n", header->rate, header->scale);
    printf("  流长度: %u\n", header->length);

    data->stream_count++;
    data->current_stream_index = data->stream_count - 1;

    return true;
}

// 解析视频格式 (strf块 - 视频)
static bool parse_video_format(AVIDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 40) {
        printf("[AVI解码器] 错误：视频格式太小 (%zu < 40)\n", length);
        return false;
    }

    // 分配视频格式数据内存
    DEC_FREE_CAT(data->video_format_data); // 释放之前的格式数据
    data->video_format_data = (uint8_t*)DEC_MALLOC_CAT(length, MEM_CATEGORY_AVI_DECODER);
    if (!data->video_format_data) {
        printf("[AVI解码器] 错误：分配视频格式内存失败\n");
        data->video_format_size = 0;
        return false;
    }

    memcpy(data->video_format_data, buffer, length);
    data->video_format_size = length;

    // 解析BITMAPINFOHEADER
    AVIBitmapInfoHeader* bmi = (AVIBitmapInfoHeader*)data->video_format_data;
    if (bmi->size >= 40) {
        // 更新视频尺寸（如果与主头不同）
        if (bmi->width > 0) data->width = bmi->width;
        if (bmi->height > 0) data->height = bmi->height;

        printf("[AVI解码器] 视频格式解析成功:\n");
        printf("  尺寸: %dx%d 像素\n", bmi->width, bmi->height);
        printf("  位深度: %u\n", bmi->bit_count);
        printf("  压缩: %.4s\n", (char*)&bmi->compression);
        printf("  图像大小: %u 字节\n", bmi->size_image);
    } else {
        printf("[AVI解码器] 视频格式数据大小: %zu 字节\n", length);
    }

    return true;
}

// 解析音频格式 (strf块 - 音频)
static bool parse_audio_format(AVIDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 16) { // WAVEFORMATEX最小大小
        printf("[AVI解码器] 错误：音频格式太小 (%zu < 16)\n", length);
        return false;
    }

    // 分配音频格式数据内存
    DEC_FREE_CAT(data->audio_format_data); // 释放之前的格式数据
    data->audio_format_data = (uint8_t*)DEC_MALLOC_CAT(length, MEM_CATEGORY_AVI_DECODER);
    if (!data->audio_format_data) {
        printf("[AVI解码器] 错误：分配音频格式内存失败\n");
        data->audio_format_size = 0;
        return false;
    }

    memcpy(data->audio_format_data, buffer, length);
    data->audio_format_size = length;

    // 解析WAVEFORMATEX
    AVIAudioFormat* wfx = (AVIAudioFormat*)data->audio_format_data;
    data->audio_sample_rate = wfx->samples_per_sec;
    data->audio_channels = wfx->channels;
    data->audio_bits_per_sample = wfx->bits_per_sample;

    printf("[AVI解码器] 音频格式解析成功:\n");
    printf("  格式: 0x%04X\n", wfx->format_tag);
    printf("  采样率: %u Hz\n", wfx->samples_per_sec);
    printf("  声道数: %u\n", wfx->channels);
    printf("  位深度: %u\n", wfx->bits_per_sample);
    printf("  平均字节率: %u\n", wfx->avg_bytes_per_sec);

    return true;
}

// 解析索引块 (idx1块)
static bool parse_index_chunk(AVIDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length % 16 != 0) {
        printf("[AVI解码器] 警告：索引块大小不是16的倍数\n");
    }

    size_t entry_count = length / 16;
    if (entry_count == 0) {
        printf("[AVI解码器] 索引块为空\n");
        return true;
    }

    // 确保有足够容量
    size_t new_capacity = data->index_count + entry_count;
    if (new_capacity > data->index_capacity) {
        size_t new_cap = data->index_capacity * 2;
        if (new_cap < new_capacity) new_cap = new_capacity;
        if (new_cap < 16) new_cap = 16;

        AVIIndexEntry* new_entries = (AVIIndexEntry*)DEC_REALLOC_CAT(
            data->index_entries, new_cap * sizeof(AVIIndexEntry), MEM_CATEGORY_AVI_DECODER);
        if (!new_entries) {
            printf("[AVI解码器] 错误：分配索引内存失败\n");
            return false;
        }

        data->index_entries = new_entries;
        data->index_capacity = new_cap;
    }

    // 解析索引条目
    for (size_t i = 0; i < entry_count; i++) {
        const uint8_t* entry_data = buffer + i * 16;
        AVIIndexEntry* entry = &data->index_entries[data->index_count];

        memcpy(entry->chunk_id, entry_data, 4);
        entry->flags = read_le32(entry_data + 4);
        entry->offset = read_le32(entry_data + 8);
        entry->size = read_le32(entry_data + 12);

        data->index_count++;
    }

    printf("[AVI解码器] 索引块解析成功: %zu 个条目\n", entry_count);
    return true;
}

// 处理movi列表中的数据块
static void process_movi_chunk(AVIDecoderData* data, const uint8_t* buffer, size_t length) {
    // 当前实现只是记录数据块
    // 在实际解码器中，这里会解析视频帧或音频样本
    printf("[AVI解码器] 处理movi数据块: %zu 字节\n", length);

    // 检查是否是标准AVI数据块（"##db", "##dc", "##wb"等）
    if (length >= 4 && data->current_chunk.chunk_id[0] == '0' &&
        data->current_chunk.chunk_id[1] == '0') {
        char stream_idx[3] = { data->current_chunk.chunk_id[2],
                              data->current_chunk.chunk_id[3], '\0' };
        printf("  流索引: %s, 类型: %c%c\n",
               stream_idx,
               data->current_chunk.chunk_id[0],
               data->current_chunk.chunk_id[1]);
    }
}

// 计算帧率
static void calculate_frame_rate(AVIDecoderData* data) {
    if (data->main_header.microsec_per_frame == 0) {
        data->frame_rate_num = 0;
        data->frame_rate_den = 1;
        return;
    }

    // 帧率 = 1,000,000 / microsec_per_frame
    // 简化计算：使用分数表示
    uint32_t microsec = data->main_header.microsec_per_frame;

    // 查找公约数
    uint32_t gcd = microsec;
    uint32_t divisor = 1000000;
    uint32_t temp;
    while (divisor != 0) {
        temp = divisor;
        divisor = gcd % divisor;
        gcd = temp;
    }

    data->frame_rate_num = 1000000 / gcd;
    data->frame_rate_den = microsec / gcd;

    printf("[AVI解码器] 帧率: %u/%u ≈ %.2f fps\n",
           data->frame_rate_num, data->frame_rate_den,
           (float)data->frame_rate_num / data->frame_rate_den);
}

// AVI解码函数
static size_t avi_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    AVIDecoderData* avi_data = (AVIDecoderData*)decoder->private_data;
    size_t processed = 0;
    size_t output_size = 0;

    // 更新统计
    avi_data->total_bytes += length;

    while (processed < length) {
        size_t remaining = length - processed;
        const uint8_t* current_data = data + processed;

        // 根据当前状态处理数据
        switch (avi_data->state) {
            case AVI_STATE_RIFF_HEADER: {
                // 等待RIFF头 (12字节)
                size_t to_copy = (remaining < avi_data->bytes_needed) ? remaining : avi_data->bytes_needed;

                expand_buffer(avi_data, sizeof(AVIRIFFHeader), decoder->mem_category);
                memcpy(avi_data->buffer + avi_data->data_received, current_data, to_copy);
                avi_data->data_received += to_copy;
                processed += to_copy;
                avi_data->bytes_needed -= to_copy;

                if (avi_data->bytes_needed == 0) {
                    // 已收到完整RIFF头
                    if (avi_data->data_received < sizeof(AVIRIFFHeader)) {
                        printf("[AVI解码器] 错误：RIFF头数据不完整\n");
                        return 0;
                    }

                    // 验证RIFF签名
                    if (memcmp(avi_data->buffer, "RIFF", 4) != 0) {
                        printf("[AVI解码器] 错误：无效的RIFF签名\n");
                        return 0;
                    }

                    // 验证AVI ID
                    if (memcmp(avi_data->buffer + 8, "AVI ", 4) != 0) {
                        printf("[AVI解码器] 警告：不是AVI文件\n");
                    }

                    parse_riff_header(avi_data, avi_data->buffer);

                    // 进入块头状态
                    avi_data->bytes_needed = sizeof(AVIChunkHeader);
                    avi_data->state = AVI_STATE_CHUNK_HEADER;
                    avi_data->data_received = 0;
                }
                break;
            }

            case AVI_STATE_CHUNK_HEADER: {
                // 等待块头 (8字节)
                size_t to_copy = (remaining < avi_data->bytes_needed) ? remaining : avi_data->bytes_needed;

                memcpy(avi_data->buffer + avi_data->data_received, current_data, to_copy);
                avi_data->data_received += to_copy;
                processed += to_copy;
                avi_data->bytes_needed -= to_copy;

                if (avi_data->bytes_needed == 0) {
                    // 解析块头
                    parse_chunk_header(avi_data, avi_data->buffer);

                    // 检查是否是列表块
                    if (memcmp(avi_data->current_chunk.chunk_id, "LIST", 4) == 0) {
                        // 进入列表头状态
                        avi_data->bytes_needed = sizeof(AVIListHeader);
                        avi_data->state = AVI_STATE_LIST_HEADER;
                    } else {
                        // 进入块数据状态
                        avi_data->bytes_needed = avi_data->current_chunk.chunk_size;
                        avi_data->state = AVI_STATE_CHUNK_DATA;
                    }
                    avi_data->data_received = 0;
                }
                break;
            }

            case AVI_STATE_LIST_HEADER: {
                // 等待列表头 (12字节)
                size_t to_copy = (remaining < avi_data->bytes_needed) ? remaining : avi_data->bytes_needed;

                memcpy(avi_data->buffer + avi_data->data_received, current_data, to_copy);
                avi_data->data_received += to_copy;
                processed += to_copy;
                avi_data->bytes_needed -= to_copy;

                if (avi_data->bytes_needed == 0) {
                    // 解析列表头
                    parse_list_header(avi_data, avi_data->buffer);
                    avi_data->list_count++;

                    // 进入列表数据状态（列表大小不包括LIST和列表类型）
                    avi_data->bytes_needed = avi_data->current_list.list_size - 4; // 减去list_type的4字节
                    avi_data->state = AVI_STATE_LIST_DATA;
                    avi_data->data_received = 0;
                }
                break;
            }

            case AVI_STATE_LIST_DATA:
            case AVI_STATE_CHUNK_DATA: {
                // 等待块/列表数据
                size_t to_copy = (remaining < avi_data->bytes_needed) ? remaining : avi_data->bytes_needed;

                expand_buffer(avi_data, avi_data->current_chunk.chunk_size, decoder->mem_category);
                memcpy(avi_data->buffer + avi_data->data_received, current_data, to_copy);
                avi_data->data_received += to_copy;
                processed += to_copy;
                avi_data->bytes_needed -= to_copy;

                if (avi_data->bytes_needed == 0) {
                    // 已收到完整数据
                    avi_data->chunk_count++;

                    // 处理块数据
                    process_avi_chunk(avi_data, avi_data->buffer, avi_data->data_received);

                    // 输出模拟数据（反转输入作为示例）
                    size_t chunk_output_size = avi_data->data_received;
                    if (chunk_output_size > 0 && output_buffer && output_capacity > 0) {
                        size_t copy_size = (chunk_output_size > output_capacity) ? output_capacity : chunk_output_size;
                        for (size_t i = 0; i < copy_size; i++) {
                            output_buffer[output_size + i] = avi_data->buffer[copy_size - 1 - i];
                        }
                        output_size += copy_size;
                    }

                    // 如果是列表数据状态，检查列表是否结束
                    if (avi_data->state == AVI_STATE_LIST_DATA) {
                        // 列表数据处理完成，重置列表类型
                        avi_data->current_list_type = AVI_LIST_NONE;
                        avi_data->list_remaining = 0;
                        printf("[AVI解码器] 列表数据处理完成\n");
                    }

                    // 回到块头状态，处理下一个块
                    avi_data->bytes_needed = sizeof(AVIChunkHeader);
                    avi_data->state = AVI_STATE_CHUNK_HEADER;
                    avi_data->data_received = 0;
                }
                break;
            }
        }
    }

    // 如果收到结束标志，强制完成当前状态
    if (is_final && avi_data->bytes_needed > 0) {
        printf("[AVI解码器] 流结束，但仍有 %zu 字节数据未完成\n", avi_data->bytes_needed);
    }

    if (is_final) {
        uint32_t video_count = 0;
        uint32_t audio_count = 0;
        for (uint32_t i = 0; i < avi_data->stream_count; i++) {
            if (memcmp(avi_data->stream_headers[i].stream_type, AVI_STREAM_VIDEO, 4) == 0) {
                video_count++;
            } else if (memcmp(avi_data->stream_headers[i].stream_type, AVI_STREAM_AUDIO, 4) == 0) {
                audio_count++;
            }
        }
        printf("[AVI解码器] 完成解码，总计: %u 个块, %u 个列表, %u 个流 (视频: %u, 音频: %u)\n",
               avi_data->chunk_count, avi_data->list_count, avi_data->stream_count,
               video_count, audio_count);
        if (avi_data->width > 0 && avi_data->height > 0) {
            printf("  视频尺寸: %ux%u, 帧率: %u/%u\n",
                   avi_data->width, avi_data->height,
                   avi_data->frame_rate_num, avi_data->frame_rate_den);
        }
        if (avi_data->audio_sample_rate > 0) {
            printf("  音频: %u Hz, %u 声道, %u 位\n",
                   avi_data->audio_sample_rate, avi_data->audio_channels,
                   avi_data->audio_bits_per_sample);
        }
        if (avi_data->index_count > 0) {
            printf("  索引条目: %u\n", avi_data->index_count);
        }
    }

    return output_size;
}

// 获取协议名称
static const char* avi_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    AVIDecoderData* data = (AVIDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void avi_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        AVIDecoderData* data = (AVIDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        if (data->stream_headers) DEC_FREE(decoder, data->stream_headers);
        if (data->video_format_data) DEC_FREE(decoder, data->video_format_data);
        if (data->audio_format_data) DEC_FREE(decoder, data->audio_format_data);
        if (data->index_entries) DEC_FREE(decoder, data->index_entries);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}