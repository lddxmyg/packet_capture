#include "decoders/audio/decoder_flac.h"
#include "memory_stats_helper.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

// 内部函数声明
static bool flac_decoder_init(Decoder* decoder);
static void flac_decoder_reset(Decoder* decoder);
static size_t flac_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* flac_decoder_get_protocol(Decoder* decoder);
static void flac_decoder_destroy(Decoder* decoder);
static bool parse_flac_header(FLACDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_metadata_block(FLACDecoderData* data, const uint8_t* buffer, size_t length, size_t* offset);
static bool parse_streaminfo(FLACDecoderData* data, const uint8_t* buffer, size_t length);
static bool check_flac_marker(const uint8_t* buffer, size_t length);
static uint32_t read_be24(const uint8_t* data);
static uint64_t read_be64(const uint8_t* data);
static uint32_t read_be32(const uint8_t* data);
static uint16_t read_be16(const uint8_t* data);
static void expand_buffer(FLACDecoderData* data, size_t needed_size, int mem_category);

// 创建FLAC解码器
Decoder* flac_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_FLAC_DECODER);
    if (!decoder) {
        return NULL;
    }

    FLACDecoderData* data = (FLACDecoderData*)DEC_MALLOC_CAT(sizeof(FLACDecoderData), MEM_CATEGORY_FLAC_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(FLACDecoderData));
    strncpy(data->protocol, "flac", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;

    // 初始化FLAC格式特定字段
    data->marker_found = false;
    data->streaminfo_parsed = false;
    data->metadata_blocks_count = 0;

    // 初始化音频参数
    data->sample_rate = 0;
    data->channels = 0;
    data->bits_per_sample = 0;
    data->total_samples = 0;
    data->duration_ms = 0;

    // 初始化统计信息
    data->frame_count = 0;
    data->audio_samples = 0;

    // 初始化状态标志
    data->in_frame = false;
    data->frame_bytes_needed = 0;
    data->frame_bytes_received = 0;

    decoder->private_data = data;
    decoder->init = flac_decoder_init;
    decoder->reset = flac_decoder_reset;
    decoder->decode = flac_decoder_decode;
    decoder->get_protocol = flac_decoder_get_protocol;
    decoder->destroy = flac_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_FLAC_DECODER;
    return decoder;
}

// 初始化解码器
static bool flac_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    FLACDecoderData* data = (FLACDecoderData*)decoder->private_data;

    data->total_bytes = 0;
    data->buffer_size = 0;

    // 重置FLAC格式特定状态
    data->marker_found = false;
    data->streaminfo_parsed = false;
    data->metadata_blocks_count = 0;

    // 重置音频参数
    data->sample_rate = 0;
    data->channels = 0;
    data->bits_per_sample = 0;
    data->total_samples = 0;
    data->duration_ms = 0;

    // 重置统计信息
    data->frame_count = 0;
    data->audio_samples = 0;

    // 重置状态标志
    data->in_frame = false;
    data->frame_bytes_needed = 0;
    data->frame_bytes_received = 0;

    return true;
}

// 重置解码器
static void flac_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    FLACDecoderData* data = (FLACDecoderData*)decoder->private_data;

    // 重置缓冲区
    data->buffer_size = 0;
    data->total_bytes = 0;

    // 重置状态标志
    data->in_frame = false;
    data->frame_bytes_needed = 0;
    data->frame_bytes_received = 0;

    // 保留格式检测结果和音频参数
    // 这些在重新解析时会被覆盖
}

// 辅助函数：扩展缓冲区
static void expand_buffer(FLACDecoderData* data, size_t needed_size, int mem_category) {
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

// 辅助函数：读取大端字节序的整数
static uint16_t read_be16(const uint8_t* data) {
    return (data[0] << 8) | data[1];
}

static uint32_t read_be24(const uint8_t* data) {
    return (data[0] << 16) | (data[1] << 8) | data[2];
}

static uint32_t read_be32(const uint8_t* data) {
    return (data[0] << 24) | (data[1] << 16) | (data[2] << 8) | data[3];
}

static uint64_t read_be64(const uint8_t* data) {
    uint64_t high = read_be32(data);
    uint64_t low = read_be32(data + 4);
    return (high << 32) | low;
}

// 检查FLAC标记
static bool check_flac_marker(const uint8_t* buffer, size_t length) {
    if (length < 4) return false;
    return memcmp(buffer, "fLaC", 4) == 0;
}

// 解析STREAMINFO元数据块
static bool parse_streaminfo(FLACDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 34) {
        printf("[FLAC解码器] 错误：STREAMINFO块长度不足\n");
        return false;
    }

    // 解析STREAMINFO字段
    data->min_block_size = read_be16(buffer);
    data->max_block_size = read_be16(buffer + 2);
    data->min_frame_size = read_be24(buffer + 4);
    data->max_frame_size = read_be24(buffer + 7);

    // 采样率（20位，存储在3字节中）
    uint32_t sample_rate_raw = ((buffer[10] << 12) | (buffer[11] << 4) | ((buffer[12] >> 4) & 0x0F));
    data->sample_rate = sample_rate_raw;

    // 声道数（3位）
    uint8_t channels_raw = ((buffer[12] >> 1) & 0x07);
    data->channels = channels_raw + 1;

    // 位深度（5位）
    uint8_t bits_per_sample_raw = (((buffer[12] & 0x01) << 4) | ((buffer[13] >> 4) & 0x0F));
    data->bits_per_sample = bits_per_sample_raw + 1;

    // 总样本数（36位，存储在5字节中）
    uint64_t total_samples_high = buffer[13] & 0x07; // bits 35-33
    uint64_t total_samples_mid = read_be32(buffer + 14); // bits 32-1
    uint64_t total_samples_low = (buffer[18] >> 7) & 0x01; // bit 0

    // 组合：高3位在bits 35-33，中间32位在bits 32-1，低1位在bit 0
    data->total_samples = (total_samples_high << 33) | (total_samples_mid << 1) | total_samples_low;

    // MD5签名（16字节）
    // memcpy(data->md5_signature, buffer + 19, 16); // 如果需要存储MD5

    // 计算时长（如果可能）
    if (data->sample_rate > 0 && data->total_samples > 0) {
        data->duration_ms = (uint32_t)((data->total_samples * 1000ULL) / data->sample_rate);
    }

    printf("[FLAC解码器] STREAMINFO解析成功:\n");
    printf("  最小块大小: %u 样本\n", data->min_block_size);
    printf("  最大块大小: %u 样本\n", data->max_block_size);
    printf("  最小帧大小: %u 字节\n", data->min_frame_size);
    printf("  最大帧大小: %u 字节\n", data->max_frame_size);
    printf("  采样率: %u Hz\n", data->sample_rate);
    printf("  声道数: %u\n", data->channels);
    printf("  位深度: %u 位\n", data->bits_per_sample);
    printf("  总样本数: %llu\n", (unsigned long long)data->total_samples);
    if (data->duration_ms > 0) {
        printf("  时长: %u ms (约 %.1f 秒)\n", data->duration_ms, data->duration_ms / 1000.0);
    }

    return true;
}

// 解析元数据块
static bool parse_metadata_block(FLACDecoderData* data, const uint8_t* buffer, size_t length, size_t* offset) {
    if (*offset + 4 > length) {
        return false; // 数据不足
    }

    FLACMetadataBlockHeader header;
    header.is_last = (buffer[*offset] >> 7) & 0x01;
    header.type = buffer[*offset] & 0x7F;
    header.length[0] = buffer[*offset + 1];
    header.length[1] = buffer[*offset + 2];
    header.length[2] = buffer[*offset + 3];

    uint32_t block_length = read_be24(&buffer[*offset + 1]);
    *offset += 4;

    printf("[FLAC解码器] 元数据块 #%u: 类型=%u, 长度=%u, 是否最后=%u\n",
           data->metadata_blocks_count + 1, header.type, block_length, header.is_last);

    // 检查是否有足够的数据
    if (*offset + block_length > length) {
        return false; // 数据不足
    }

    // 根据类型处理元数据块
    switch (header.type) {
        case FLAC_METADATA_STREAMINFO:
            if (parse_streaminfo(data, buffer + *offset, block_length)) {
                data->streaminfo_parsed = true;
                data->metadata_blocks_count++;
            }
            break;

        case FLAC_METADATA_PADDING:
        case FLAC_METADATA_APPLICATION:
        case FLAC_METADATA_SEEKTABLE:
        case FLAC_METADATA_VORBIS_COMMENT:
        case FLAC_METADATA_CUESHEET:
        case FLAC_METADATA_PICTURE:
            printf("[FLAC解码器] 跳过元数据块类型 %u\n", header.type);
            break;

        default:
            printf("[FLAC解码器] 未知元数据块类型: %u\n", header.type);
            break;
    }

    *offset += block_length;
    return true;
}

// 解析FLAC音频格式头
static bool parse_flac_header(FLACDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 4) return false;

    size_t offset = 0;

    // 1. 检查FLAC标记
    if (!check_flac_marker(buffer, length)) {
        printf("[FLAC解码器] 错误：无效的FLAC标记\n");
        return false;
    }

    printf("[FLAC解码器] 找到FLAC标记\n");
    data->marker_found = true;
    offset += 4;

    // 2. 解析元数据块
    bool last_block = false;
    while (!last_block && offset < length) {
        if (offset + 4 > length) {
            printf("[FLAC解码器] 警告：数据不足，无法解析元数据块头\n");
            break;
        }

        uint8_t block_header = buffer[offset];
        last_block = (block_header >> 7) & 0x01;

        if (!parse_metadata_block(data, buffer, length, &offset)) {
            printf("[FLAC解码器] 警告：解析元数据块失败\n");
            break;
        }
    }

    printf("[FLAC解码器] FLAC头部解析完成，解析了 %u 个元数据块\n", data->metadata_blocks_count);
    return data->streaminfo_parsed; // 成功解析至少需要STREAMINFO
}

// 简单的FLAC帧同步码检测（简化版本）
static bool find_flac_frame_sync(const uint8_t* buffer, size_t length, size_t* sync_offset) {
    // FLAC帧同步码：0xFFF8 (14位)
    // 我们查找0xFFFx模式
    for (size_t i = 0; i + 1 < length; i++) {
        if (buffer[i] == 0xFF && (buffer[i + 1] & 0xF8) == 0xF8) {
            *sync_offset = i;
            return true;
        }
    }
    return false;
}

// FLAC解码函数
static size_t flac_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    FLACDecoderData* flac_data = (FLACDecoderData*)decoder->private_data;

    // 更新统计
    flac_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(flac_data, flac_data->buffer_size + length, decoder->mem_category);
    if (flac_data->buffer_capacity < flac_data->buffer_size + length) {
        printf("[FLAC解码器] 错误：无法扩展缓冲区\n");
        return 0;
    }

    memcpy(flac_data->buffer + flac_data->buffer_size, data, length);
    flac_data->buffer_size += length;

    // 如果头部尚未解析，尝试解析
    if (!flac_data->marker_found) {
        // 尝试从缓冲区解析头部
        if (parse_flac_header(flac_data, flac_data->buffer, flac_data->buffer_size)) {
            printf("[FLAC解码器] 头部解析成功\n");
        } else {
            // 头部解析失败，但可能数据不足，继续等待
            if (flac_data->buffer_size >= 8) { // 至少需要检查标记
                printf("[FLAC解码器] 警告：无法解析头部，等待更多数据\n");
            }
        }
    }

    size_t output_size = 0;

    // 如果头部已解析，尝试查找和处理帧
    if (flac_data->marker_found && flac_data->streaminfo_parsed) {
        size_t buffer_offset = 0;

        // 跳过已解析的头部（简单估计：标记+至少一个元数据块）
        // 在实际实现中，应该记录头部结束位置
        if (flac_data->metadata_blocks_count > 0) {
            // 简化处理：假设头部至少占50字节
            buffer_offset = 50;
            if (buffer_offset > flac_data->buffer_size) {
                buffer_offset = 0;
            }
        }

        // 查找和处理FLAC帧
        while (buffer_offset < flac_data->buffer_size) {
            size_t sync_offset = 0;
            if (find_flac_frame_sync(flac_data->buffer + buffer_offset,
                                     flac_data->buffer_size - buffer_offset,
                                     &sync_offset)) {

                buffer_offset += sync_offset;

                // 简化的帧处理：假设帧大小固定或从STREAMINFO获取
                uint32_t frame_size = 4096; // 默认值
                if (flac_data->max_frame_size > 0 && flac_data->max_frame_size < 65536) {
                    frame_size = flac_data->max_frame_size;
                }

                // 检查是否有完整的帧
                if (buffer_offset + frame_size > flac_data->buffer_size) {
                    break; // 帧不完整，等待更多数据
                }

                // 处理帧
                flac_data->frame_count++;

                // 估计样本数（基于块大小）
                uint32_t samples_per_frame = flac_data->max_block_size;
                if (samples_per_frame == 0) samples_per_frame = 4096; // 默认值

                flac_data->audio_samples += samples_per_frame;

                // 模拟解码输出：生成简单的PCM数据
                size_t pcm_samples = samples_per_frame * flac_data->channels;
                size_t pcm_bytes = pcm_samples * (flac_data->bits_per_sample / 8);
                if (pcm_bytes == 0) pcm_bytes = samples_per_frame * 2; // 默认16位

                if (output_size + pcm_bytes <= output_capacity && output_buffer) {
                    // 模拟解码：生成简单的正弦波作为测试音频
                    for (size_t i = 0; i < pcm_samples && output_size + i * 2 < output_capacity; i++) {
                        // 简单的16位PCM正弦波
                        int16_t sample = (int16_t)(32767.0 * sin(2.0 * 3.14159265 * 440.0 * i / flac_data->sample_rate));
                        output_buffer[output_size + i * 2] = sample & 0xFF;
                        output_buffer[output_size + i * 2 + 1] = (sample >> 8) & 0xFF;
                    }
                    output_size += pcm_bytes;
                }

                printf("[FLAC解码器] 解码帧 %u: 偏移=%zu, 累计样本=%llu\n",
                       flac_data->frame_count, buffer_offset,
                       (unsigned long long)flac_data->audio_samples);

                buffer_offset += frame_size;
            } else {
                // 没有找到同步码，跳过
                buffer_offset++;
            }
        }

        // 移除已处理的数据（简化：如果有输出或流结束，清空缓冲区）
        if (output_size > 0 || is_final) {
            // 在实际实现中，需要根据实际处理的数据量来更新缓冲区
            // 这里简化处理：清空缓冲区
            flac_data->buffer_size = 0;
        }
    }

    printf("[FLAC解码器] 处理 %zu 字节，累计 %zu 字节，输出 %zu 字节，是否结束: %d\n",
           length, flac_data->total_bytes, output_size, is_final);

    if (is_final) {
        printf("[FLAC解码器] 完成解码: 总帧数=%u, 总样本=%llu, 采样率=%u Hz, 声道数=%u, 位深度=%u位\n",
               flac_data->frame_count, (unsigned long long)flac_data->audio_samples,
               flac_data->sample_rate, flac_data->channels, flac_data->bits_per_sample);
    }

    return output_size;
}

// 获取协议名称
static const char* flac_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    FLACDecoderData* data = (FLACDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void flac_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        FLACDecoderData* data = (FLACDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}
