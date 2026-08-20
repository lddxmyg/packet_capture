#include "memory_stats_helper.h"
#include "decoders/audio/decoder_aac.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

// 内部函数声明
static bool aac_decoder_init(Decoder* decoder);
static void aac_decoder_reset(Decoder* decoder);
static size_t aac_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* aac_decoder_get_protocol(Decoder* decoder);
static void aac_decoder_destroy(Decoder* decoder);
static void* aac_decoder_get_metadata(Decoder* decoder);
static void aac_decoder_free_metadata(void* metadata);
static bool parse_aac_header(AACDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_adts_header(AACDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_adif_header(AACDecoderData* data, const uint8_t* buffer, size_t length);
static void expand_buffer(AACDecoderData* data, size_t needed_size, int mem_category);
static uint32_t get_sample_rate_from_index(uint8_t index);
static const char* get_profile_name(uint8_t profile);

// 采样率查找表 (根据MPEG-4 AAC标准)
static const uint32_t SAMPLE_RATES[] = {
    96000, 88200, 64000, 48000, 44100, 32000,
    24000, 22050, 16000, 12000, 11025, 8000, 7350
};

// 获取采样率
static uint32_t get_sample_rate_from_index(uint8_t index) {
    if (index < sizeof(SAMPLE_RATES) / sizeof(SAMPLE_RATES[0])) {
        return SAMPLE_RATES[index];
    }
    return 0;
}

// 获取Profile名称
static const char* get_profile_name(uint8_t profile) {
    switch (profile) {
        case 0: return "Main";
        case 1: return "LC (Low Complexity)";
        case 2: return "SSR (Scalable Sample Rate)";
        case 3: return "LTP (Long Term Prediction)";
        case 4: return "SBR (Spectral Band Replication)";
        case 5: return "AAC Scalable";
        case 6: return "TwinVQ";
        case 7: return "CELP";
        case 8: return "HVXC";
        case 9: return "TTSI";
        case 10: return "Main Synthetic";
        case 11: return "Wavetable Synthesis";
        case 12: return "General MIDI";
        case 13: return "Algorithmic Synthesis";
        case 14: return "ER AAC LC";
        case 15: return "ER AAC LTP";
        case 16: return "ER AAC Scalable";
        case 17: return "ER TwinVQ";
        case 18: return "ER BSAC";
        case 19: return "ER AAC LD";
        case 20: return "ER CELP";
        case 21: return "ER HVXC";
        case 22: return "ER HILN";
        case 23: return "ER Parametric";
        case 24: return "SSC";
        case 25: return "PS";
        case 26: return "MPEG Surround";
        case 27: return "(Escape)";
        case 28: return "Layer-1";
        case 29: return "Layer-2";
        case 30: return "Layer-3";
        case 31: return "DST";
        default: return "Unknown";
    }
}

// 扩展缓冲区
static void expand_buffer(AACDecoderData* data, size_t needed_size, int mem_category) {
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

// 创建AAC解码器
Decoder* aac_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_AAC_DECODER);
    if (!decoder) {
        return NULL;
    }

    AACDecoderData* data = (AACDecoderData*)DEC_MALLOC_CAT(sizeof(AACDecoderData), MEM_CATEGORY_AAC_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(AACDecoderData));
    strncpy(data->protocol, "aac", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';

    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;

    // 初始化格式特定字段
    data->format_type = 0;           // 未知格式
    data->header_parsed = false;
    data->in_frame = false;
    data->frame_bytes_needed = 0;
    data->frame_bytes_received = 0;

    // 初始化音频参数
    data->sample_rate = 0;
    data->channels = 0;
    data->profile = 0;
    data->bit_depth = 16;            // AAC通常使用16位

    // 初始化统计信息
    data->frame_count = 0;
    data->total_samples = 0;
    data->bitrate = 0;
    data->adts_frame_count = 0;

    decoder->private_data = data;
    decoder->init = aac_decoder_init;
    decoder->reset = aac_decoder_reset;
    decoder->decode = aac_decoder_decode;
    decoder->get_protocol = aac_decoder_get_protocol;
    decoder->destroy = aac_decoder_destroy;
    decoder->get_metadata = aac_decoder_get_metadata;
    decoder->free_metadata = aac_decoder_free_metadata;

    decoder->mem_category = MEM_CATEGORY_AAC_DECODER;
    return decoder;
}

// 初始化解码器
static bool aac_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    AACDecoderData* data = (AACDecoderData*)decoder->private_data;

    data->total_bytes = 0;
    data->buffer_size = 0;
    data->header_parsed = false;
    data->in_frame = false;
    data->frame_bytes_needed = 0;
    data->frame_bytes_received = 0;
    data->frame_count = 0;
    data->total_samples = 0;
    data->adts_frame_count = 0;

    return true;
}

// 重置解码器
static void aac_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;

    AACDecoderData* data = (AACDecoderData*)decoder->private_data;

    // 保留格式检测结果，重置状态
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->in_frame = false;
    data->frame_bytes_needed = 0;
    data->frame_bytes_received = 0;
    data->frame_count = 0;
    data->total_samples = 0;
    data->adts_frame_count = 0;

    // 保留头部信息和音频参数
    // 这些在重新解析时会被覆盖
}

// 解析ADTS头部
static bool parse_adts_header(AACDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 7) return false;  // ADTS头部至少7字节

    // 检查同步字
    if ((buffer[0] != 0xFF) || ((buffer[1] & 0xF0) != 0xF0)) {
        return false;  // 无效的ADTS同步字
    }

    // 解析ADTS头部
    ADTSHeader header;
    memset(&header, 0, sizeof(header));

    // 手动解析字段（避免结构体对齐问题）
    header.syncword = ((buffer[0] << 4) | (buffer[1] >> 4)) & 0x0FFF;
    header.mpeg_version = (buffer[1] >> 3) & 0x01;
    header.layer = (buffer[1] >> 1) & 0x03;
    header.protection_absent = buffer[1] & 0x01;

    header.profile = (buffer[2] >> 6) & 0x03;
    header.sampling_frequency_index = (buffer[2] >> 2) & 0x0F;
    header.private_bit = (buffer[2] >> 1) & 0x01;
    header.channel_configuration = ((buffer[2] & 0x01) << 2) | ((buffer[3] >> 6) & 0x03);
    header.original_copy = (buffer[3] >> 5) & 0x01;
    header.home = (buffer[3] >> 4) & 0x01;
    header.copyright_identification_bit = (buffer[3] >> 3) & 0x01;
    header.copyright_identification_start = (buffer[3] >> 2) & 0x01;
    header.frame_length = ((buffer[3] & 0x03) << 11) | (buffer[4] << 3) | ((buffer[5] >> 5) & 0x07);
    header.buffer_fullness = ((buffer[5] & 0x1F) << 6) | ((buffer[6] >> 2) & 0x3F);
    header.number_of_frames = buffer[6] & 0x03;

    // 如果有CRC，解析CRC字段
    if (!header.protection_absent && length >= 9) {
        header.crc_check = (buffer[7] << 8) | buffer[8];
    }

    // 保存头部信息
    data->adts_header = header;
    data->format_type = 1;  // ADTS格式
    data->header_parsed = true;

    // 设置音频参数
    data->sample_rate = get_sample_rate_from_index(header.sampling_frequency_index);
    data->channels = header.channel_configuration;
    data->profile = header.profile;

    // 计算比特率（如果帧长度和采样率已知）
    if (header.frame_length > 0 && data->sample_rate > 0) {
        // 帧长度包括头部，计算净比特率
        size_t header_size = header.protection_absent ? 7 : 9;
        size_t payload_size = header.frame_length - header_size;
        data->bitrate = (payload_size * 8 * data->sample_rate) / 1024; // 假设1024样本/帧
    }

    printf("[AAC解码器] ADTS头部解析成功:\n");
    printf("  同步字: 0x%03X\n", header.syncword);
    printf("  MPEG版本: %s\n", header.mpeg_version ? "MPEG-2" : "MPEG-4");
    printf("  对象类型: %s (profile %d)\n", get_profile_name(header.profile), header.profile);
    printf("  采样率: %u Hz (索引 %d)\n", data->sample_rate, header.sampling_frequency_index);
    printf("  声道配置: %d\n", header.channel_configuration);
    printf("  帧长度: %u 字节\n", header.frame_length);
    printf("  缓冲器充满度: %u\n", header.buffer_fullness);
    printf("  帧数: %u\n", header.number_of_frames);
    printf("  CRC保护: %s\n", header.protection_absent ? "无" : "有");

    return true;
}

// 解析ADIF头部
static bool parse_adif_header(AACDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 10) return false;  // ADIF头部至少10字节

    // 检查ADIF同步字 (0x41444946 = "ADIF")
    if (memcmp(buffer, "ADIF", 4) != 0) {
        return false;
    }

    // 解析ADIF头部
    ADIFHeader header;
    memset(&header, 0, sizeof(header));

    // 手动解析字段
    header.syncword = (buffer[0] << 24) | (buffer[1] << 16) | (buffer[2] << 8) | buffer[3];

    // 跳过"ADIF"标记
    size_t offset = 4;

    // 解析版权标识存在标志
    uint8_t flags = buffer[offset];
    header.copyright_id_present = (flags >> 7) & 0x01;
    header.original_copy = (flags >> 6) & 0x01;
    header.home = (flags >> 5) & 0x01;
    header.bitstream_type = (flags >> 4) & 0x01;

    offset++;

    // 解析比特率字段
    if (header.bitstream_type == 0) {
        // CBR: 32位比特率
        if (offset + 4 <= length) {
            header.bitrate = (buffer[offset] << 24) | (buffer[offset + 1] << 16) |
                            (buffer[offset + 2] << 8) | buffer[offset + 3];
            offset += 4;
        }
    } else {
        // VBR: 每个帧都有比特率信息
        header.bitrate = 0;
    }

    // 程序配置元素数量
    if (offset + 4 <= length) {
        header.num_program_config_elements = (buffer[offset] << 24) |
                                            (buffer[offset + 1] << 16) |
                                            (buffer[offset + 2] << 8) |
                                            buffer[offset + 3];
        offset += 4;
    }

    // 保存头部信息
    data->adif_header = header;
    data->format_type = 2;  // ADIF格式
    data->header_parsed = true;

    printf("[AAC解码器] ADIF头部解析成功:\n");
    printf("  同步字: ADIF\n");
    printf("  版权标识存在: %s\n", header.copyright_id_present ? "是" : "否");
    printf("  原始/复制: %s\n", header.original_copy ? "原始" : "复制");
    printf("  比特流类型: %s\n", header.bitstream_type == 0 ? "CBR" : "VBR");
    printf("  比特率: %u bps\n", header.bitrate);
    printf("  程序配置元素数量: %u\n", header.num_program_config_elements);

    return true;
}

// 解析AAC音频格式头
static bool parse_aac_header(AACDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 4) return false;

    // 首先尝试ADTS格式检测
    if (parse_adts_header(data, buffer, length)) {
        return true;
    }

    // 然后尝试ADIF格式检测
    if (parse_adif_header(data, buffer, length)) {
        return true;
    }

    // 最后检查原始AAC数据（没有容器）
    // 对于原始AAC，我们无法从头部获取参数，需要外部提供
    printf("[AAC解码器] 无法识别的AAC格式，可能需要外部参数\n");
    return false;
}

// 处理ADTS帧数据
static size_t process_adts_frames(AACDecoderData* data, const uint8_t* buffer, size_t length,
                                  uint8_t* output_buffer, size_t output_capacity) {
    size_t total_processed = 0;
    size_t offset = 0;

    while (offset < length) {
        // 检查是否有足够的字节检查同步字
        if (offset + 2 > length) {
            break;  // 数据不足
        }

        // 查找ADTS同步字 (0xFFF)
        if (buffer[offset] == 0xFF && (buffer[offset + 1] & 0xF0) == 0xF0) {
            // 尝试解析ADTS头部以获取帧长度
            if (offset + 7 > length) {
                break;  // 数据不足，无法解析帧长度
            }

            // 解析帧长度
            uint16_t frame_length = ((buffer[offset + 3] & 0x03) << 11) |
                                   (buffer[offset + 4] << 3) |
                                   ((buffer[offset + 5] >> 5) & 0x07);

            if (frame_length < 7) {
                // 无效的帧长度
                offset++;
                continue;
            }

            // 检查是否有完整的帧
            if (offset + frame_length > length) {
                break;  // 帧不完整，等待更多数据
            }

            // 处理完整的ADTS帧
            data->adts_frame_count++;
            data->frame_count++;

            // 计算帧中的样本数（AAC通常每帧1024个样本）
            uint32_t samples_per_frame = 1024;
            data->total_samples += samples_per_frame;

            // 输出模拟的PCM数据（在实际解码器中，这里会调用AAC解码库）
            size_t pcm_samples = samples_per_frame * data->channels;
            size_t pcm_bytes = pcm_samples * (data->bit_depth / 8);

            if (total_processed + pcm_bytes <= output_capacity && output_buffer) {
                // 模拟解码：生成简单的正弦波作为测试音频
                for (size_t i = 0; i < pcm_samples && total_processed + i * 2 < output_capacity; i++) {
                    // 简单的16位PCM正弦波
                    int16_t sample = (int16_t)(32767.0 * sin(2.0 * 3.14159265 * 440.0 * i / data->sample_rate));
                    output_buffer[total_processed + i * 2] = sample & 0xFF;
                    output_buffer[total_processed + i * 2 + 1] = (sample >> 8) & 0xFF;
                }
                total_processed += pcm_bytes;
            }

            printf("[AAC解码器] 解码ADTS帧 %u: 长度=%u, 累计样本=%u\n",
                   data->adts_frame_count, frame_length, data->total_samples);

            offset += frame_length;
        } else {
            // 不是有效的ADTS同步字，跳过1字节继续查找
            offset++;
        }
    }

    return total_processed;
}

// AAC解码函数
static size_t aac_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    AACDecoderData* aac_data = (AACDecoderData*)decoder->private_data;

    // 更新统计
    aac_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(aac_data, aac_data->buffer_size + length, decoder->mem_category);
    if (aac_data->buffer_capacity < aac_data->buffer_size + length) {
        printf("[AAC解码器] 错误：无法扩展缓冲区\n");
        return 0;
    }

    memcpy(aac_data->buffer + aac_data->buffer_size, data, length);
    aac_data->buffer_size += length;

    // 如果头部尚未解析，尝试解析
    if (!aac_data->header_parsed) {
        // 尝试从缓冲区解析头部
        if (parse_aac_header(aac_data, aac_data->buffer, aac_data->buffer_size)) {
            printf("[AAC解码器] 头部解析成功\n");
        } else {
            // 头部解析失败，但可能数据不足，继续等待
            printf("[AAC解码器] 警告：无法解析头部，等待更多数据\n");
        }
    }

    size_t output_size = 0;

    // 根据格式类型处理数据
    if (aac_data->header_parsed) {
        switch (aac_data->format_type) {
            case 1: // ADTS格式
                output_size = process_adts_frames(aac_data, aac_data->buffer, aac_data->buffer_size,
                                                  output_buffer, output_capacity);
                break;

            case 2: // ADIF格式
                // ADIF格式通常整个文件一次处理
                if (is_final) {
                    // 模拟解码ADIF文件
                    printf("[AAC解码器] 处理ADIF格式数据\n");
                    // 在实际实现中，这里会解析ADIF并解码音频
                }
                break;

            default:
                printf("[AAC解码器] 未知格式类型: %d\n", aac_data->format_type);
                break;
        }
    }

    // 移除已处理的数据
    if (output_size > 0 || is_final) {
        // 在实际实现中，需要根据实际处理的数据量来更新缓冲区
        // 这里简化处理：如果有输出或流结束，清空缓冲区
        aac_data->buffer_size = 0;
    }

    printf("[AAC解码器] 处理 %zu 字节，累计 %zu 字节，输出 %zu 字节，是否结束: %d\n",
           length, aac_data->total_bytes, output_size, is_final);

    if (is_final) {
        printf("[AAC解码器] 完成解码: 总帧数=%u, 总样本=%u, 采样率=%u Hz, 声道数=%d\n",
               aac_data->frame_count, aac_data->total_samples,
               aac_data->sample_rate, aac_data->channels);
    }

    return output_size;
}

// 获取协议名称
static const char* aac_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    AACDecoderData* data = (AACDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void aac_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        AACDecoderData* data = (AACDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}

// 获取元数据
static void* aac_decoder_get_metadata(Decoder* decoder) {
    if (!decoder || !decoder->private_data) {
        return NULL;
    }

    AACDecoderData* data = (AACDecoderData*)decoder->private_data;

    // 分配并填充元数据结构
    DecoderMetadata* metadata = (DecoderMetadata*)DEC_MALLOC_CAT(sizeof(DecoderMetadata), decoder->mem_category);
    if (!metadata) return NULL;

    memset(metadata, 0, sizeof(DecoderMetadata));

    // 设置通用信息
    metadata->format_name = "AAC";
    metadata->codec_name = get_profile_name(data->profile);
    metadata->mime_type = "audio/aac";

    // 设置音频参数
    metadata->audio_sample_rate = data->sample_rate;
    metadata->audio_channels = data->channels;
    metadata->audio_bits_per_sample = data->bit_depth;
    metadata->audio_bitrate = (uint32_t)data->bitrate;
    metadata->audio_stream_index = 0; // AAC通常只有一个音频流

    // 设置容器参数
    metadata->file_size = data->total_bytes;
    metadata->stream_count = 1; // AAC通常只有一个音频流
    metadata->parse_errors = 0; // 这里可以添加错误计数

    // 设置解析状态
    metadata->is_complete = data->header_parsed;
    metadata->has_video = false;
    metadata->has_audio = (data->sample_rate > 0 && data->channels > 0);

    // 计算时长（如果可能）
    if (data->sample_rate > 0 && data->total_samples > 0) {
        metadata->duration_ms = (uint64_t)data->total_samples * 1000 / data->sample_rate;
    }

    // 添加格式特定数据（可选）
    // 可以存储ADTS或ADIF头部信息

    return metadata;
}

// 释放元数据
static void aac_decoder_free_metadata(void* metadata) {
    if (!metadata) return;

    DecoderMetadata* aac_metadata = (DecoderMetadata*)metadata;

    // 如果分配了格式特定数据，需要释放
    if (aac_metadata->format_specific_data) {
        DEC_FREE_CAT(aac_metadata->format_specific_data);
    }

    DEC_FREE_CAT(aac_metadata);
}
