#include "memory_stats_helper.h"
#include "decoders/audio/decoder_ogg.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool ogg_decoder_init(Decoder* decoder);
static void ogg_decoder_reset(Decoder* decoder);
static size_t ogg_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* ogg_decoder_get_protocol(Decoder* decoder);
static void ogg_decoder_destroy(Decoder* decoder);

// OGG解析辅助函数
static bool parse_ogg_page_header(OGGDecoderData* data, const uint8_t* buffer, size_t length);
static bool process_ogg_page(OGGDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_vorbis_identification_header(OGGDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_vorbis_comment_header(OGGDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_vorbis_setup_header(OGGDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_opus_identification_header(OGGDecoderData* data, const uint8_t* buffer, size_t length);
static void expand_buffer(OGGDecoderData* data, size_t needed_size, int mem_category);
static uint32_t read_le32(const uint8_t* buffer);
static uint64_t read_le64(const uint8_t* buffer);
static bool is_ogg_capture_pattern(const uint8_t* buffer);

// 创建OGG解码器
Decoder* ogg_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_OGG_DECODER);
    if (!decoder) {
        return NULL;
    }

    OGGDecoderData* data = (OGGDecoderData*)DEC_MALLOC_CAT(sizeof(OGGDecoderData), MEM_CATEGORY_OGG_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(OGGDecoderData));
    strncpy(data->protocol, "ogg", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;

    // 初始化OGG特定字段
    data->state = OGG_STATE_PAGE_SEARCH;
    data->bytes_needed = 4; // 初始需要4字节来检测'OggS'捕获模式
    data->data_received = 0;
    data->page_count = 0;
    data->valid_pages = 0;
    data->parse_errors = 0;

    // 初始化音频参数
    data->sample_rate = 0;
    data->channels = 0;
    data->bitrate = 0;
    data->duration_ms = 0;

    // 初始化文件信息
    memset(&data->file_info, 0, sizeof(OGGFileInfo));
    strncpy(data->file_info.codec, "Unknown", sizeof(data->file_info.codec) - 1);
    data->file_info.codec[sizeof(data->file_info.codec) - 1] = '\0';

    decoder->private_data = data;
    decoder->init = ogg_decoder_init;
    decoder->reset = ogg_decoder_reset;
    decoder->decode = ogg_decoder_decode;
    decoder->get_protocol = ogg_decoder_get_protocol;
    decoder->destroy = ogg_decoder_destroy;
    decoder->get_metadata = NULL;      // 暂时使用默认实现
    decoder->free_metadata = NULL;     // 暂时使用默认实现

    decoder->mem_category = MEM_CATEGORY_OGG_DECODER;

    return decoder;
}

// 初始化解码器
static bool ogg_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    OGGDecoderData* data = (OGGDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    return true;
}

// 重置解码器
static void ogg_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    OGGDecoderData* data = (OGGDecoderData*)decoder->private_data;

    // 重置缓冲区
    data->buffer_size = 0;
    data->total_bytes = 0;

    // 重置状态机
    data->state = OGG_STATE_PAGE_SEARCH;
    data->bytes_needed = 4;
    data->data_received = 0;

    // 重置统计
    data->page_count = 0;
    data->valid_pages = 0;
    data->parse_errors = 0;

    // 重置音频参数
    data->sample_rate = 0;
    data->channels = 0;
    data->bitrate = 0;
    data->duration_ms = 0;

    // 重置文件信息
    memset(&data->file_info, 0, sizeof(OGGFileInfo));
    strncpy(data->file_info.codec, "Unknown", sizeof(data->file_info.codec) - 1);
    data->file_info.codec[sizeof(data->file_info.codec) - 1] = '\0';
}


// OGG解码函数
static size_t ogg_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data) {
        // 允许空数据但长度为零的调用（用于流式边界测试）
        return 0;
    }

    if (length == 0) return 0;

    OGGDecoderData* ogg_data = (OGGDecoderData*)decoder->private_data;

    // 更新统计
    ogg_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(ogg_data, ogg_data->buffer_size + length, decoder->mem_category);
    if (ogg_data->buffer_capacity < ogg_data->buffer_size + length) {
        return 0;
    }

    memcpy(ogg_data->buffer + ogg_data->buffer_size, data, length);
    ogg_data->buffer_size += length;

    // 解析OGG数据
    size_t offset = 0;
    size_t processed = 0;

    while (offset < ogg_data->buffer_size) {
        switch (ogg_data->state) {
            case OGG_STATE_PAGE_SEARCH:
                // 搜索'OggS'捕获模式
                if (ogg_data->buffer_size - offset < 4) {
                    // 数据不足，等待更多数据
                    goto end_processing;
                }

                // 在当前位置和后继位置搜索'OggS'
                bool found = false;
                size_t search_limit = ogg_data->buffer_size - offset;
                if (search_limit > 1024) search_limit = 1024; // 限制搜索范围

                for (size_t i = 0; i < search_limit - 3; i++) {
                    if (is_ogg_capture_pattern(ogg_data->buffer + offset + i)) {
                        offset += i;
                        processed = offset;
                        ogg_data->state = OGG_STATE_PAGE_HEADER;
                        ogg_data->bytes_needed = 27; // 页头基本大小
                        ogg_data->data_received = 0;
                        found = true;
                        break;
                    }
                }

                if (!found) {
                    // 未找到捕获模式，跳过部分数据继续搜索
                    size_t skip = search_limit - 3;
                    offset += skip;
                    processed = offset;
                    ogg_data->parse_errors++;
                }
                break;

            case OGG_STATE_PAGE_HEADER:
                // 检查是否有足够的数据解析页头
                if (ogg_data->buffer_size - offset < ogg_data->bytes_needed) {
                    goto end_processing;
                }

                if (parse_ogg_page_header(ogg_data, ogg_data->buffer + offset, ogg_data->buffer_size - offset)) {
                    size_t page_header_size = 27 + ogg_data->current_page.page_segments;
                    offset += page_header_size;
                    processed = offset;

                    ogg_data->state = OGG_STATE_PAGE_DATA;
                    ogg_data->bytes_needed = 0; // 页数据大小由段表决定
                    ogg_data->data_received = 0;

                    // 计算总页数据大小
                    for (int i = 0; i < ogg_data->current_page.page_segments; i++) {
                        ogg_data->bytes_needed += ogg_data->current_page.segment_table[i];
                    }
                } else {
                    // 页头解析失败，返回搜索状态
                    ogg_data->state = OGG_STATE_PAGE_SEARCH;
                    ogg_data->bytes_needed = 4;
                    ogg_data->parse_errors++;
                }
                break;

            case OGG_STATE_PAGE_DATA:
                // 检查是否有足够的数据处理当前页
                if (ogg_data->buffer_size - offset < ogg_data->bytes_needed) {
                    goto end_processing;
                }

                // 处理页数据
                if (process_ogg_page(ogg_data, ogg_data->buffer + offset, ogg_data->bytes_needed)) {
                    offset += ogg_data->bytes_needed;
                    processed = offset;
                    ogg_data->page_count++;
                    ogg_data->valid_pages++;
                } else {
                    ogg_data->parse_errors++;
                }

                // 返回搜索下一页
                ogg_data->state = OGG_STATE_PAGE_SEARCH;
                ogg_data->bytes_needed = 4;
                ogg_data->data_received = 0;
                break;

            case OGG_STATE_ID_HEADER:
            case OGG_STATE_COMMENT_HEADER:
            case OGG_STATE_SETUP_HEADER:
                // 简化处理：在process_ogg_page中处理Vorbis头
                ogg_data->state = OGG_STATE_PAGE_SEARCH;
                ogg_data->bytes_needed = 4;
                break;

            default:
                ogg_data->state = OGG_STATE_PAGE_SEARCH;
                ogg_data->bytes_needed = 4;
                break;
        }
    }

end_processing:
    // 移除已处理的数据
    if (processed > 0) {
        size_t remaining = ogg_data->buffer_size - processed;
        if (remaining > 0) {
            memmove(ogg_data->buffer, ogg_data->buffer + processed, remaining);
        }
        ogg_data->buffer_size = remaining;
    }

    printf("[OGG解码器] 处理 %zu 字节，累计 %zu 字节，页数: %u，有效页: %u，解析错误: %u，是否结束: %d\n",
           length, ogg_data->total_bytes, ogg_data->page_count,
           ogg_data->valid_pages, ogg_data->parse_errors, is_final);

    // 如果is_final为true，生成模拟输出
    if (is_final && output_capacity > 0) {
        // 模拟解码：生成简单的音频数据
        size_t output_size = 1024; // 固定大小
        if (output_size > output_capacity) {
            output_size = output_capacity;
        }

        // 生成简单的测试音
        for (size_t i = 0; i < output_size; i++) {
            output_buffer[i] = (uint8_t)(i % 256);
        }

        printf("[OGG解码器] 完成解码，输出 %zu 字节音频数据\n", output_size);
        return output_size;
    }

    return 0;  // 流式处理中，等待更多数据
}

// 获取协议名称
static const char* ogg_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    OGGDecoderData* data = (OGGDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void ogg_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        OGGDecoderData* data = (OGGDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}

// ==================== 辅助函数实现 ====================

// 读取小端32位整数
static uint32_t read_le32(const uint8_t* buffer) {
    return buffer[0] | (buffer[1] << 8) | (buffer[2] << 16) | (buffer[3] << 24);
}

// 读取小端64位整数
static uint64_t read_le64(const uint8_t* buffer) {
    uint64_t low = read_le32(buffer);
    uint64_t high = read_le32(buffer + 4);
    return low | (high << 32);
}

// 检查是否是OGG捕获模式 ('OggS')
static bool is_ogg_capture_pattern(const uint8_t* buffer) {
    return buffer[0] == 'O' && buffer[1] == 'g' && buffer[2] == 'g' && buffer[3] == 'S';
}

// 扩展缓冲区
static void expand_buffer(OGGDecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;

    size_t new_capacity = data->buffer_capacity * 2;
    if (new_capacity < needed_size) new_capacity = needed_size;
    if (new_capacity < 1024) new_capacity = 1024;

    uint8_t* new_buffer = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_capacity, mem_category);
    if (!new_buffer) return;

    data->buffer = new_buffer;
    data->buffer_capacity = new_capacity;
}

// 解析OGG页头
static bool parse_ogg_page_header(OGGDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 27) return false;

    // 验证捕获模式
    if (!is_ogg_capture_pattern(buffer)) {
        printf("[OGG解码器] 错误：无效的捕获模式\n");
        return false;
    }

    OGGPageHeader* header = &data->current_page;
    memcpy(header->capture_pattern, buffer, 4);
    header->version = buffer[4];
    header->header_type = buffer[5];
    header->granule_position = read_le64(buffer + 6);
    header->bitstream_serial = read_le32(buffer + 14);
    header->page_sequence = read_le32(buffer + 18);
    header->checksum = read_le32(buffer + 22);
    header->page_segments = buffer[26];

    // 检查段数是否合理
    if (header->page_segments > 255) {
        printf("[OGG解码器] 错误：段数超出范围: %u\n", header->page_segments);
        return false;
    }

    // 读取段表
    if (length < 27 + header->page_segments) {
        // 数据不足，需要更多数据
        return false;
    }

    memcpy(header->segment_table, buffer + 27, header->page_segments);

    printf("[OGG解码器] 解析页头: 版本=%u, 类型=0x%02X, 颗粒位置=%llu, 序列号=%u, 页序列=%u, 段数=%u\n",
           header->version, header->header_type, (unsigned long long)header->granule_position,
           header->bitstream_serial, header->page_sequence, header->page_segments);

    // 检查是否是BOS（位流开始）页，可能包含标识头
    if (header->header_type & OGG_FLAG_BOS) {
        printf("[OGG解码器] 检测到位流开始页\n");
    }

    // 检查是否是EOS（位流结束）页
    if (header->header_type & OGG_FLAG_EOS) {
        printf("[OGG解码器] 检测到位流结束页\n");
    }

    return true;
}

// 处理OGG页数据
static bool process_ogg_page(OGGDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length == 0) return true;

    OGGPageHeader* header = &data->current_page;

    // 检查是否是BOS页（可能包含编解码器标识头）
    if (header->header_type & OGG_FLAG_BOS) {
        // 尝试识别编解码器
        if (length >= 8) {
            // 检查Vorbis标识头
            if (buffer[0] == 1 && memcmp(buffer + 1, "vorbis", 6) == 0) {
                printf("[OGG解码器] 检测到Vorbis音频流\n");
                strncpy(data->file_info.codec, "Vorbis", sizeof(data->file_info.codec) - 1);
                data->file_info.codec[sizeof(data->file_info.codec) - 1] = '\0';

                if (parse_vorbis_identification_header(data, buffer, length)) {
                    data->state = OGG_STATE_COMMENT_HEADER;
                }
            }
            // 检查Opus标识头
            else if (memcmp(buffer, "OpusHead", 8) == 0) {
                printf("[OGG解码器] 检测到Opus音频流\n");
                strncpy(data->file_info.codec, "Opus", sizeof(data->file_info.codec) - 1);
                data->file_info.codec[sizeof(data->file_info.codec) - 1] = '\0';

                if (parse_opus_identification_header(data, buffer, length)) {
                    // Opus不需要注释头
                }
            }
        }
    }

    // 更新文件信息统计
    data->file_info.total_pages = data->page_count + 1;
    if (header->granule_position > 0) {
        data->file_info.total_samples = header->granule_position;
    }

    return true;
}

// 解析Vorbis标识头
static bool parse_vorbis_identification_header(OGGDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 30) return false;

    // Vorbis标识头格式: [1] + "vorbis" + vorbis_version + audio_channels + audio_sample_rate
    // 跳过前7字节 (1 + "vorbis")
    uint32_t vorbis_version = read_le32(buffer + 7);
    uint8_t channels = buffer[11];
    uint32_t sample_rate = read_le32(buffer + 12);
    uint32_t bitrate_maximum = read_le32(buffer + 16);
    uint32_t bitrate_nominal = read_le32(buffer + 20);
    uint32_t bitrate_minimum = read_le32(buffer + 24);
    uint8_t blocksize_0 = buffer[28] & 0x0F;
    uint8_t blocksize_1 = (buffer[28] >> 4) & 0x0F;

    data->channels = channels;
    data->sample_rate = sample_rate;
    data->bitrate = bitrate_nominal;

    data->file_info.version = vorbis_version;
    data->file_info.channels = channels;
    data->file_info.sample_rate = sample_rate;
    data->file_info.bitrate_nominal = bitrate_nominal;
    data->file_info.bitrate_maximum = bitrate_maximum;
    data->file_info.bitrate_minimum = bitrate_minimum;
    data->file_info.blocksize_0 = blocksize_0;
    data->file_info.blocksize_1 = blocksize_1;

    printf("[OGG解码器] Vorbis参数: 版本=%u, 声道数=%u, 采样率=%u Hz, 标称位率=%u bps\n",
           vorbis_version, channels, sample_rate, bitrate_nominal);

    return true;
}

// 解析Vorbis注释头（简化实现）
static bool parse_vorbis_comment_header(OGGDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 8) return false;

    // 检查是否是注释头: [3] + "vorbis"
    if (buffer[0] != 3 || memcmp(buffer + 1, "vorbis", 6) != 0) {
        return false;
    }

    printf("[OGG解码器] 解析Vorbis注释头\n");
    return true;
}

// 解析Vorbis设置头（简化实现）
static bool parse_vorbis_setup_header(OGGDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 8) return false;

    // 检查是否是设置头: [5] + "vorbis"
    if (buffer[0] != 5 || memcmp(buffer + 1, "vorbis", 6) != 0) {
        return false;
    }

    printf("[OGG解码器] 解析Vorbis设置头\n");
    data->state = OGG_STATE_PAGE_SEARCH; // 返回正常页处理
    return true;
}

// 解析Opus标识头
static bool parse_opus_identification_header(OGGDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 19) return false;

    // OpusHead格式: "OpusHead" + version + channels + preskip + input_sample_rate + output_gain + channel_mapping
    uint8_t version = buffer[8];
    uint8_t channels = buffer[9];
    uint16_t preskip = read_le32(buffer + 10) & 0xFFFF;
    uint32_t input_sample_rate = read_le32(buffer + 12);
    uint16_t output_gain = read_le32(buffer + 16) & 0xFFFF;
    uint8_t channel_mapping = buffer[18];

    data->channels = channels;
    data->sample_rate = 48000; // Opus固定输出采样率
    data->bitrate = 0; // Opus位率可变

    data->file_info.version = version;
    data->file_info.channels = channels;
    data->file_info.sample_rate = 48000; // Opus输出总是48kHz
    data->file_info.bitrate_nominal = 0; // 可变位率
    data->file_info.bitrate_maximum = 0;
    data->file_info.bitrate_minimum = 0;

    printf("[OGG解码器] Opus参数: 版本=%u, 声道数=%u, 输入采样率=%u Hz, 预跳过=%u\n",
           version, channels, input_sample_rate, preskip);

    return true;
}
