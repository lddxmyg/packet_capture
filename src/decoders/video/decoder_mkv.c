#include "decoders/video/decoder_mkv.h"
#include "memory_stats_helper.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool mkv_decoder_init(Decoder* decoder);
static void mkv_decoder_reset(Decoder* decoder);
static size_t mkv_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* mkv_decoder_get_protocol(Decoder* decoder);
static void mkv_decoder_destroy(Decoder* decoder);
static bool parse_mkv_header(MKVDecoderData* data, const uint8_t* buffer, size_t length);

// EBML解析辅助函数
static uint64_t read_vint(const uint8_t* data, size_t* length);
static bool parse_ebml_element_header(MKVDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_ebml_header(MKVDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_segment_info(MKVDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_track_entry(MKVDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_video_info(MKVDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_audio_info(MKVDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_cluster(MKVDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_cue_point(MKVDecoderData* data, const uint8_t* buffer, size_t length);
static void expand_buffer(MKVDecoderData* data, size_t needed_size, int mem_category);
static void process_element_data(MKVDecoderData* data, const uint8_t* buffer, size_t length);
static void update_metadata_from_tracks(MKVDecoderData* data);

// 创建MKV解码器
Decoder* mkv_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_MALLOC_CAT(sizeof(Decoder), MEM_CATEGORY_MKV_DECODER);
    if (!decoder) {
        return NULL;
    }

    MKVDecoderData* data = (MKVDecoderData*)DEC_MALLOC_CAT(sizeof(MKVDecoderData), MEM_CATEGORY_MKV_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(MKVDecoderData));
    strncpy(data->protocol, "mkv", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;

    // 初始化MKV特定字段
    data->state = MKV_STATE_EBML_HEADER;
    data->bytes_needed = 4; // 初始需要足够字节来检测EBML头
    data->data_received = 0;
    data->track_count = 0;
    data->track_capacity = 0;
    data->tracks = NULL;
    data->cluster_count = 0;
    data->cluster_capacity = 0;
    data->clusters = NULL;
    data->cue_count = 0;
    data->cue_capacity = 0;
    data->cues = NULL;
    data->video_track_index = 0xFFFFFFFF;
    data->audio_track_index = 0xFFFFFFFF;
    data->element_count = 0;
    data->cluster_data_size = 0;
    data->parsed_video_frames = 0;
    data->parsed_audio_blocks = 0;

    decoder->private_data = data;
    decoder->init = mkv_decoder_init;
    decoder->reset = mkv_decoder_reset;
    decoder->decode = mkv_decoder_decode;
    decoder->get_protocol = mkv_decoder_get_protocol;
    decoder->destroy = mkv_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_MKV_DECODER;
    return decoder;
}

// 初始化解码器
static bool mkv_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    MKVDecoderData* data = (MKVDecoderData*)decoder->private_data;

    // 释放动态分配的内存
    if (data->tracks) {
        DEC_FREE_CAT(data->tracks);
        data->tracks = NULL;
    }
    if (data->clusters) {
        DEC_FREE_CAT(data->clusters);
        data->clusters = NULL;
    }
    if (data->cues) {
        DEC_FREE_CAT(data->cues);
        data->cues = NULL;
    }
    if (data->buffer) {
        DEC_FREE_CAT(data->buffer);
        data->buffer = NULL;
        data->buffer_capacity = 0;
    }

    // 重置所有字段
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->state = MKV_STATE_EBML_HEADER;
    data->bytes_needed = 4;
    data->data_received = 0;
    data->track_count = 0;
    data->track_capacity = 0;
    data->cluster_count = 0;
    data->cluster_capacity = 0;
    data->cue_count = 0;
    data->cue_capacity = 0;
    data->video_track_index = 0xFFFFFFFF;
    data->audio_track_index = 0xFFFFFFFF;
    data->video_width = 0;
    data->video_height = 0;
    data->video_frame_rate_num = 0;
    data->video_frame_rate_den = 0;
    data->audio_channels = 0;
    data->audio_sample_rate = 0;
    data->audio_bit_depth = 0;
    data->element_count = 0;
    data->cluster_data_size = 0;
    data->parsed_video_frames = 0;
    data->parsed_audio_blocks = 0;

    memset(&data->ebml_header, 0, sizeof(data->ebml_header));
    memset(&data->segment_info, 0, sizeof(data->segment_info));
    memset(&data->current_element, 0, sizeof(data->current_element));

    return true;
}

// 重置解码器
static void mkv_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    MKVDecoderData* data = (MKVDecoderData*)decoder->private_data;

    // 不清除动态分配的内存，只重置状态
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->state = MKV_STATE_EBML_HEADER;
    data->bytes_needed = 4;
    data->data_received = 0;
    data->video_track_index = 0xFFFFFFFF;
    data->audio_track_index = 0xFFFFFFFF;
    data->video_width = 0;
    data->video_height = 0;
    data->video_frame_rate_num = 0;
    data->video_frame_rate_den = 0;
    data->audio_channels = 0;
    data->audio_sample_rate = 0;
    data->audio_bit_depth = 0;
    data->element_count = 0;
    data->cluster_data_size = 0;
    data->parsed_video_frames = 0;
    data->parsed_audio_blocks = 0;

    memset(&data->current_element, 0, sizeof(data->current_element));
}

// 解析MKV视频格式头
static bool parse_mkv_header(MKVDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 4) return false;

    // TODO: 实现具体的MKV视频格式头解析
    printf("[MKV解码器] 解析MKV视频格式头，数据长度: %zu\n", length);

    // 示例：检查魔数
    // if (memcmp(buffer, "mkv_signature", 4) != 0) {
    //     return false;
    // }

    return true;
}

// MKV解码函数
static size_t mkv_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    MKVDecoderData* mkv_data = (MKVDecoderData*)decoder->private_data;
    size_t processed = 0;
    size_t output_size = 0;

    // 更新统计
    mkv_data->total_bytes += length;

    while (processed < length) {
        size_t remaining = length - processed;
        const uint8_t* current_data = data + processed;

        // 根据当前状态处理数据
        switch (mkv_data->state) {
            case MKV_STATE_EBML_HEADER: {
                // 等待足够的数据来检测EBML头
                size_t to_copy = (remaining < mkv_data->bytes_needed) ? remaining : mkv_data->bytes_needed;

                expand_buffer(mkv_data, mkv_data->bytes_needed, decoder->mem_category);
                memcpy(mkv_data->buffer + mkv_data->data_received, current_data, to_copy);
                mkv_data->data_received += to_copy;
                processed += to_copy;
                mkv_data->bytes_needed -= to_copy;

                if (mkv_data->bytes_needed == 0) {
                    // 尝试解析EBML元素头
                    if (parse_ebml_element_header(mkv_data, mkv_data->buffer, mkv_data->data_received)) {
                        if (mkv_data->current_element.id == EBML_ID_EBML) {
                            // 进入元素数据状态
                            mkv_data->bytes_needed = mkv_data->current_element.size;
                            mkv_data->state = MKV_STATE_ELEMENT_DATA;
                        } else {
                            printf("[MKV解码器] 错误：第一个元素不是EBML头\n");
                            return 0;
                        }
                    } else {
                        // 可能不是有效的EBML文件
                        printf("[MKV解码器] 错误：无效的EBML格式\n");
                        return 0;
                    }
                    mkv_data->data_received = 0;
                }
                break;
            }

            case MKV_STATE_ELEMENT_HEADER: {
                // 等待元素头
                size_t to_copy = (remaining < mkv_data->bytes_needed) ? remaining : mkv_data->bytes_needed;

                memcpy(mkv_data->buffer + mkv_data->data_received, current_data, to_copy);
                mkv_data->data_received += to_copy;
                processed += to_copy;
                mkv_data->bytes_needed -= to_copy;

                if (mkv_data->bytes_needed == 0) {
                    // 解析元素头
                    if (parse_ebml_element_header(mkv_data, mkv_data->buffer, mkv_data->data_received)) {
                        mkv_data->bytes_needed = mkv_data->current_element.size;
                        mkv_data->state = MKV_STATE_ELEMENT_DATA;
                        mkv_data->data_received = 0;
                    } else {
                        printf("[MKV解码器] 错误：解析元素头失败\n");
                        return 0;
                    }
                }
                break;
            }

            case MKV_STATE_ELEMENT_DATA: {
                // 等待元素数据
                size_t to_copy = (remaining < mkv_data->bytes_needed) ? remaining : mkv_data->bytes_needed;

                expand_buffer(mkv_data, mkv_data->current_element.size, decoder->mem_category);
                memcpy(mkv_data->buffer + mkv_data->data_received, current_data, to_copy);
                mkv_data->data_received += to_copy;
                processed += to_copy;
                mkv_data->bytes_needed -= to_copy;

                if (mkv_data->bytes_needed == 0) {
                    // 已收到完整元素数据
                    mkv_data->element_count++;

                    // 处理元素数据
                    process_element_data(mkv_data, mkv_data->buffer, mkv_data->data_received);

                    // 输出模拟数据（反转输入作为示例）
                    size_t element_output_size = mkv_data->data_received;
                    if (element_output_size > 0 && output_buffer && output_capacity > 0) {
                        size_t copy_size = (element_output_size > output_capacity) ? output_capacity : element_output_size;
                        for (size_t i = 0; i < copy_size; i++) {
                            output_buffer[output_size + i] = mkv_data->buffer[copy_size - 1 - i];
                        }
                        output_size += copy_size;
                    }

                    // 回到元素头状态，处理下一个元素
                    mkv_data->bytes_needed = 2; // 最小元素头大小
                    mkv_data->state = MKV_STATE_ELEMENT_HEADER;
                    mkv_data->data_received = 0;
                }
                break;
            }

            case MKV_STATE_SEGMENT:
            case MKV_STATE_TRACKS:
            case MKV_STATE_CLUSTER:
            case MKV_STATE_CUES: {
                // 这些状态当前使用通用的元素解析
                // 简化处理：回到元素头状态
                mkv_data->bytes_needed = 2;
                mkv_data->state = MKV_STATE_ELEMENT_HEADER;
                break;
            }
        }
    }

    // 如果收到结束标志，强制完成当前状态
    if (is_final && mkv_data->bytes_needed > 0) {
        printf("[MKV解码器] 流结束，但仍有 %zu 字节数据未完成\n", mkv_data->bytes_needed);
    }

    if (is_final) {
        printf("[MKV解码器] 完成解码，总计: %u 个元素, %u 个轨道 (视频轨道: %s, 音频轨道: %s)\n",
               mkv_data->element_count, mkv_data->track_count,
               (mkv_data->video_track_index != 0xFFFFFFFF) ? "有" : "无",
               (mkv_data->audio_track_index != 0xFFFFFFFF) ? "有" : "无");
        if (mkv_data->video_width > 0 && mkv_data->video_height > 0) {
            printf("  视频尺寸: %ux%u, 帧率: %u/%u\n",
                   mkv_data->video_width, mkv_data->video_height,
                   mkv_data->video_frame_rate_num, mkv_data->video_frame_rate_den);
        }
        if (mkv_data->audio_sample_rate > 0) {
            printf("  音频: %u Hz, %u 声道, %u 位\n",
                   mkv_data->audio_sample_rate, mkv_data->audio_channels,
                   mkv_data->audio_bit_depth);
        }
    }

    return output_size;
}

// 获取协议名称
static const char* mkv_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    MKVDecoderData* data = (MKVDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void mkv_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        MKVDecoderData* data = (MKVDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        if (data->tracks) DEC_FREE(decoder, data->tracks);
        if (data->clusters) DEC_FREE(decoder, data->clusters);
        if (data->cues) DEC_FREE(decoder, data->cues);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}

// ============================================================================
// EBML解析辅助函数实现
// ============================================================================

// 读取可变长度整数 (VINT)
static uint64_t read_vint(const uint8_t* data, size_t* length) {
    if (!data || !length) return 0;

    uint8_t first_byte = data[0];
    size_t vint_length = 1;

    // 计算长度：第一个字节的前导零的个数
    uint8_t mask = 0x80;
    while ((first_byte & mask) == 0 && mask > 0) {
        mask >>= 1;
        vint_length++;
    }

    if (vint_length > 8) {
        *length = 1;
        return 0; // 无效的VINT
    }

    // 提取值
    uint64_t value = first_byte & (mask - 1);
    for (size_t i = 1; i < vint_length; i++) {
        value = (value << 8) | data[i];
    }

    *length = vint_length;
    return value;
}

// 扩展缓冲区
static void expand_buffer(MKVDecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;

    size_t new_capacity = data->buffer_capacity * 2;
    if (new_capacity < needed_size) new_capacity = needed_size;
    if (new_capacity < 1024) new_capacity = 1024;

    uint8_t* new_buffer = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_capacity, mem_category);
    if (!new_buffer) return;

    data->buffer = new_buffer;
    data->buffer_capacity = new_capacity;
}

// 解析EBML元素头
static bool parse_ebml_element_header(MKVDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 2) return false; // 至少需要2字节

    size_t id_len = 0;
    uint64_t id = read_vint(buffer, &id_len);
    if (id_len == 0 || id_len > 4) return false;

    if (length < id_len + 1) return false; // 还需要大小字段

    size_t size_len = 0;
    uint64_t size = read_vint(buffer + id_len, &size_len);
    if (size_len == 0 || size_len > 8) return false;

    // 存储元素头信息
    memcpy(data->current_element.id_bytes, buffer, id_len);
    memcpy(data->current_element.size_bytes, buffer + id_len, size_len);
    data->current_element.id_length = id_len;
    data->current_element.size_length = size_len;
    data->current_element.id = id;
    data->current_element.size = size;

    printf("[MKV解码器] 元素头: ID=0x%llX, Size=%llu\n", id, size);
    return true;
}

// 解析EBML头
static bool parse_ebml_header(MKVDecoderData* data, const uint8_t* buffer, size_t length) {
    // 简化的EBML头解析
    // 实际实现需要解析EBMLVersion、EBMLReadVersion等
    printf("[MKV解码器] 解析EBML头，大小: %zu 字节\n", length);
    data->ebml_header.ebml_version = 1;
    data->ebml_header.ebml_read_version = 1;
    data->ebml_header.ebml_max_id_length = 4;
    data->ebml_header.ebml_max_size_length = 8;
    strncpy(data->ebml_header.doc_type, "matroska", sizeof(data->ebml_header.doc_type) - 1);
    data->ebml_header.doc_type_version = 4;
    data->ebml_header.doc_type_read_version = 2;
    return true;
}

// 解析Segment信息
static bool parse_segment_info(MKVDecoderData* data, const uint8_t* buffer, size_t length) {
    printf("[MKV解码器] 解析Segment信息，大小: %zu 字节\n", length);
    // 简化的解析
    data->segment_info.timecode_scale = 1000000; // 默认1ms
    data->segment_info.duration = 0.0;
    return true;
}

// 解析Track条目
static bool parse_track_entry(MKVDecoderData* data, const uint8_t* buffer, size_t length) {
    printf("[MKV解码器] 解析Track条目，大小: %zu 字节\n", length);

    // 确保有足够容量
    if (data->track_count >= 16) {
        printf("[MKV解码器] 警告：轨道数量超过限制\n");
        return false;
    }

    size_t new_count = data->track_count + 1;
    TrackEntry* new_tracks = (TrackEntry*)DEC_REALLOC_CAT(
        data->tracks, new_count * sizeof(TrackEntry), MEM_CATEGORY_MKV_DECODER);
    if (!new_tracks) {
        printf("[MKV解码器] 错误：分配轨道内存失败\n");
        return false;
    }

    data->tracks = new_tracks;
    TrackEntry* track = &data->tracks[data->track_count];
    memset(track, 0, sizeof(TrackEntry));

    // 简化的解析：设置默认值
    track->track_number = data->track_count + 1;
    track->track_uid = data->track_count + 1000;
    track->track_type = MKV_TRACK_TYPE_VIDEO; // 默认为视频
    strncpy(track->codec_id, "V_MPEG4/ISO/AVC", sizeof(track->codec_id) - 1); // H.264
    strncpy(track->name, "Track", sizeof(track->name) - 1);
    strncpy(track->language, "und", sizeof(track->language) - 1);

    data->track_count++;

    // 更新元数据
    update_metadata_from_tracks(data);

    return true;
}

// 解析视频信息
static bool parse_video_info(MKVDecoderData* data, const uint8_t* buffer, size_t length) {
    printf("[MKV解码器] 解析视频信息，大小: %zu 字节\n", length);

    if (data->track_count == 0) {
        printf("[MKV解码器] 警告：视频信息没有对应的轨道\n");
        return false;
    }

    TrackEntry* track = &data->tracks[data->track_count - 1];
    track->video_width = 1920;
    track->video_height = 1080;
    track->video_display_width = 1920;
    track->video_display_height = 1080;
    track->video_frame_rate = 29970; // 29.97 fps * 1000

    // 更新全局视频元数据
    data->video_width = track->video_width;
    data->video_height = track->video_height;
    data->video_frame_rate_num = 30000;
    data->video_frame_rate_den = 1001;

    return true;
}

// 解析音频信息
static bool parse_audio_info(MKVDecoderData* data, const uint8_t* buffer, size_t length) {
    printf("[MKV解码器] 解析音频信息，大小: %zu 字节\n", length);

    if (data->track_count == 0) {
        printf("[MKV解码器] 警告：音频信息没有对应的轨道\n");
        return false;
    }

    TrackEntry* track = &data->tracks[data->track_count - 1];
    track->audio_channels = 2;
    track->audio_bit_depth = 16;
    track->audio_sampling_frequency = 48000;

    // 更新全局音频元数据
    data->audio_channels = track->audio_channels;
    data->audio_sample_rate = track->audio_sampling_frequency;
    data->audio_bit_depth = track->audio_bit_depth;

    return true;
}

// 解析Cluster
static bool parse_cluster(MKVDecoderData* data, const uint8_t* buffer, size_t length) {
    printf("[MKV解码器] 解析Cluster，大小: %zu 字节\n", length);
    data->cluster_data_size += length;
    return true;
}

// 解析Cue点
static bool parse_cue_point(MKVDecoderData* data, const uint8_t* buffer, size_t length) {
    printf("[MKV解码器] 解析Cue点，大小: %zu 字节\n", length);
    return true;
}

// 处理元素数据
static void process_element_data(MKVDecoderData* data, const uint8_t* buffer, size_t length) {
    uint64_t id = data->current_element.id;

    switch (id) {
        case EBML_ID_EBML:
            parse_ebml_header(data, buffer, length);
            break;
        case EBML_ID_SEGMENT:
            // Segment是一个容器元素，不直接解析数据
            printf("[MKV解码器] 进入Segment\n");
            break;
        case EBML_ID_INFO:
            parse_segment_info(data, buffer, length);
            break;
        case EBML_ID_TRACKS:
            // Tracks是一个容器元素
            printf("[MKV解码器] 进入Tracks\n");
            break;
        case EBML_ID_TRACK_ENTRY:
            parse_track_entry(data, buffer, length);
            break;
        case EBML_ID_VIDEO:
            parse_video_info(data, buffer, length);
            break;
        case EBML_ID_AUDIO:
            parse_audio_info(data, buffer, length);
            break;
        case EBML_ID_CLUSTER:
            parse_cluster(data, buffer, length);
            break;
        case EBML_ID_CUES:
            // Cues是一个容器元素
            printf("[MKV解码器] 进入Cues\n");
            break;
        default:
            printf("[MKV解码器] 未知元素: 0x%llX, 大小: %zu\n", id, length);
            break;
    }
}

// 从轨道更新元数据
static void update_metadata_from_tracks(MKVDecoderData* data) {
    for (uint32_t i = 0; i < data->track_count; i++) {
        TrackEntry* track = &data->tracks[i];
        if (track->track_type == MKV_TRACK_TYPE_VIDEO && data->video_track_index == 0xFFFFFFFF) {
            data->video_track_index = i;
            data->video_width = track->video_width;
            data->video_height = track->video_height;
            if (track->video_frame_rate > 0) {
                data->video_frame_rate_num = track->video_frame_rate;
                data->video_frame_rate_den = 1000;
            }
            printf("[MKV解码器] 发现视频轨道: %ux%u\n", data->video_width, data->video_height);
        } else if (track->track_type == MKV_TRACK_TYPE_AUDIO && data->audio_track_index == 0xFFFFFFFF) {
            data->audio_track_index = i;
            data->audio_channels = track->audio_channels;
            data->audio_sample_rate = track->audio_sampling_frequency;
            data->audio_bit_depth = track->audio_bit_depth;
            printf("[MKV解码器] 发现音频轨道: %u通道, %u Hz, %u位\n",
                   data->audio_channels, data->audio_sample_rate, data->audio_bit_depth);
        }
    }
}
