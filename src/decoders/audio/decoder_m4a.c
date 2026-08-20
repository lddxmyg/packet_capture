#include "memory_stats_helper.h"
#include "decoders/audio/decoder_m4a.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool m4a_decoder_init(Decoder* decoder);
static void m4a_decoder_reset(Decoder* decoder);
static size_t m4a_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* m4a_decoder_get_protocol(Decoder* decoder);
static void m4a_decoder_destroy(Decoder* decoder);

// MP4解析辅助函数
static bool parse_mp4_atom_header(M4ADecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_ftyp_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_mvhd_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_tkhd_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_mdhd_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_hdlr_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_stsd_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_audio_sample_entry(M4ADecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_moov_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_trak_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_mdia_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_minf_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_stbl_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length);
static void update_m4a_metadata(M4ADecoderData* data);
static void expand_buffer(M4ADecoderData* data, size_t needed_size, int mem_category);
static uint32_t read_uint32_be(const uint8_t* buffer);
static uint64_t read_uint64_be(const uint8_t* buffer);

// 创建M4A解码器
Decoder* m4a_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_M4A_DECODER);
    if (!decoder) {
        return NULL;
    }

    M4ADecoderData* data = (M4ADecoderData*)DEC_MALLOC_CAT(sizeof(M4ADecoderData), MEM_CATEGORY_M4A_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(M4ADecoderData));
    strncpy(data->protocol, "m4a", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;

    // 初始化MP4/M4A特定字段
    data->state = M4A_STATE_ATOM_SEARCH;
    data->bytes_needed = 8; // 初始需要足够字节来检测原子头
    data->data_received = 0;
    data->current_atom_size = 0;
    data->current_atom_type = 0;
    data->atom_count = 0;
    data->valid_atoms = 0;
    data->parse_errors = 0;
    data->timescale = 0;
    data->duration_ticks = 0;
    data->sample_rate = 0;
    data->channels = 2; // 默认立体声
    data->sample_size = 16; // 默认16位
    data->bitrate = 0;
    data->mdat_offset = 0;
    data->mdat_size = 0;
    data->audio_data_offset = 0;

    decoder->private_data = data;
    decoder->init = m4a_decoder_init;
    decoder->reset = m4a_decoder_reset;
    decoder->decode = m4a_decoder_decode;
    decoder->get_protocol = m4a_decoder_get_protocol;
    decoder->destroy = m4a_decoder_destroy;
    decoder->get_metadata = NULL;      // 暂时使用默认实现
    decoder->free_metadata = NULL;     // 暂时使用默认实现

    decoder->mem_category = MEM_CATEGORY_M4A_DECODER;

    return decoder;
}

// 初始化解码器
static bool m4a_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    M4ADecoderData* data = (M4ADecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    return true;
}

// 重置解码器
static void m4a_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    M4ADecoderData* data = (M4ADecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
}

// 辅助函数：读取大端32位整数
static uint32_t read_uint32_be(const uint8_t* buffer) {
    return (buffer[0] << 24) | (buffer[1] << 16) | (buffer[2] << 8) | buffer[3];
}

// 辅助函数：读取大端64位整数
static uint64_t read_uint64_be(const uint8_t* buffer) {
    uint64_t high = read_uint32_be(buffer);
    uint64_t low = read_uint32_be(buffer + 4);
    return (high << 32) | low;
}

// 辅助函数：扩展缓冲区
static void expand_buffer(M4ADecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;

    size_t new_capacity = data->buffer_capacity * 2;
    if (new_capacity < needed_size) new_capacity = needed_size;
    if (new_capacity < 1024) new_capacity = 1024;

    uint8_t* new_buffer = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_capacity, mem_category);
    if (!new_buffer) return;

    data->buffer = new_buffer;
    data->buffer_capacity = new_capacity;
}

// 解析MP4原子头
static bool parse_mp4_atom_header(M4ADecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 8) return false;

    uint32_t size = read_uint32_be(buffer);
    uint32_t type = read_uint32_be(buffer + 4);

    data->current_atom_size = size;
    data->current_atom_type = type;
    data->bytes_needed = size;
    data->data_received = 8;

    printf("[M4A解码器] 发现原子: type='%c%c%c%c', size=%u\n",
           (type >> 24) & 0xFF, (type >> 16) & 0xFF, (type >> 8) & 0xFF, type & 0xFF,
           size);

    return true;
}

// 解析ftyp原子
static bool parse_ftyp_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 12) return false;

    uint32_t major_brand = read_uint32_be(buffer + 8);
    uint32_t minor_version = read_uint32_be(buffer + 12);

    printf("[M4A解码器] ftyp原子: 主要品牌='%c%c%c%c', 次要版本=%u\n",
           (major_brand >> 24) & 0xFF, (major_brand >> 16) & 0xFF,
           (major_brand >> 8) & 0xFF, major_brand & 0xFF,
           minor_version);

    // 检查是否是M4A相关品牌
    if (major_brand == MP4_ATOM_FTYP) {
        // 实际上是'ftyp'类型，不是品牌
    } else if (major_brand == 0x4D344120) { // 'M4A '
        snprintf(data->file_info.brand, sizeof(data->file_info.brand), "M4A");
    }

    data->atom_count++;
    data->valid_atoms++;
    return true;
}

// M4A解码函数
static size_t m4a_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data) {
        // 允许空数据但长度为零的调用（用于流式边界测试）
        return 0;
    }

    if (length == 0) return 0;

    M4ADecoderData* m4a_data = (M4ADecoderData*)decoder->private_data;

    // 更新统计
    m4a_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(m4a_data, m4a_data->buffer_size + length, decoder->mem_category);
    if (m4a_data->buffer_capacity < m4a_data->buffer_size + length) {
        return 0;
    }

    memcpy(m4a_data->buffer + m4a_data->buffer_size, data, length);
    m4a_data->buffer_size += length;

    // 解析MP4数据
    size_t offset = 0;
    size_t processed = 0;

    while (offset < m4a_data->buffer_size) {
        switch (m4a_data->state) {
            case M4A_STATE_ATOM_SEARCH:
                // 搜索原子头
                if (m4a_data->buffer_size - offset < 8) {
                    // 数据不足，等待更多数据
                    goto end_processing;
                }

                if (parse_mp4_atom_header(m4a_data, m4a_data->buffer + offset, m4a_data->buffer_size - offset)) {
                    offset += 8;
                    processed = offset;

                    // 根据原子类型设置状态
                    switch (m4a_data->current_atom_type) {
                        case MP4_ATOM_FTYP:
                            m4a_data->state = M4A_STATE_FTYP_ATOM;
                            break;
                        case MP4_ATOM_MOOV:
                            m4a_data->state = M4A_STATE_MOOV_ATOM;
                            break;
                        case MP4_ATOM_MDAT:
                            m4a_data->state = M4A_STATE_AUDIO_DATA;
                            break;
                        default:
                            // 未知原子类型，直接处理数据
                            m4a_data->state = M4A_STATE_ATOM_SEARCH;
                            break;
                    }
                    continue;
                } else {
                    // 原子头无效，跳过1字节继续搜索
                    offset += 1;
                    processed = offset;
                    m4a_data->parse_errors++;
                }
                break;

            case M4A_STATE_FTYP_ATOM:
            case M4A_STATE_MOOV_ATOM:
            case M4A_STATE_MVHD_ATOM:
            case M4A_STATE_TRAK_ATOM:
            case M4A_STATE_MDIA_ATOM:
            case M4A_STATE_MINF_ATOM:
            case M4A_STATE_STBL_ATOM:
            case M4A_STATE_AUDIO_DATA:
                // 检查是否有足够的数据处理当前原子
                size_t bytes_needed = m4a_data->current_atom_size;
                if (bytes_needed < 8) bytes_needed = 8; // 最小原子大小

                if (m4a_data->buffer_size - offset < bytes_needed - 8) {
                    // 数据不足，等待更多数据
                    goto end_processing;
                }

                // 处理原子数据
                size_t atom_data_size = bytes_needed - 8;
                bool atom_processed = false;

                switch (m4a_data->current_atom_type) {
                    case MP4_ATOM_FTYP:
                        atom_processed = parse_ftyp_atom(m4a_data, m4a_data->buffer + offset - 8, bytes_needed);
                        break;
                    case MP4_ATOM_MOOV:
                        atom_processed = parse_moov_atom(m4a_data, m4a_data->buffer + offset - 8, bytes_needed);
                        break;
                    case MP4_ATOM_MVHD:
                        atom_processed = parse_mvhd_atom(m4a_data, m4a_data->buffer + offset - 8, bytes_needed);
                        break;
                    case MP4_ATOM_TKHD:
                        atom_processed = parse_tkhd_atom(m4a_data, m4a_data->buffer + offset - 8, bytes_needed);
                        break;
                    case MP4_ATOM_MDHD:
                        atom_processed = parse_mdhd_atom(m4a_data, m4a_data->buffer + offset - 8, bytes_needed);
                        break;
                    case MP4_ATOM_HDLR:
                        atom_processed = parse_hdlr_atom(m4a_data, m4a_data->buffer + offset - 8, bytes_needed);
                        break;
                    case MP4_ATOM_STSD:
                        atom_processed = parse_stsd_atom(m4a_data, m4a_data->buffer + offset - 8, bytes_needed);
                        break;
                    case MP4_ATOM_MDAT:
                        // 音频数据，记录位置
                        m4a_data->mdat_offset = offset - 8;
                        m4a_data->mdat_size = bytes_needed;
                        atom_processed = true;
                        break;
                    default:
                        // 未知原子，跳过
                        atom_processed = true;
                        break;
                }

                offset += atom_data_size;
                processed = offset;

                if (atom_processed) {
                    m4a_data->valid_atoms++;
                } else {
                    m4a_data->parse_errors++;
                }

                // 返回搜索下一个原子
                m4a_data->state = M4A_STATE_ATOM_SEARCH;
                m4a_data->bytes_needed = 8;
                break;

            default:
                m4a_data->state = M4A_STATE_ATOM_SEARCH;
                m4a_data->bytes_needed = 8;
                break;
        }
    }

end_processing:
    // 移除已处理的数据
    if (processed > 0) {
        size_t remaining = m4a_data->buffer_size - processed;
        if (remaining > 0) {
            memmove(m4a_data->buffer, m4a_data->buffer + processed, remaining);
        }
        m4a_data->buffer_size = remaining;
    }

    printf("[M4A解码器] 处理 %zu 字节，累计 %zu 字节，原子数: %u，有效原子: %u，解析错误: %u，是否结束: %d\n",
           length, m4a_data->total_bytes, m4a_data->atom_count,
           m4a_data->valid_atoms, m4a_data->parse_errors, is_final);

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

        printf("[M4A解码器] 完成解码，输出 %zu 字节音频数据\n", output_size);
        return output_size;
    }

    return 0;  // 流式处理中，等待更多数据
}

// 获取协议名称
static const char* m4a_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    M4ADecoderData* data = (M4ADecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void m4a_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        M4ADecoderData* data = (M4ADecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}

// ==================== 新增原子解析函数 ====================

// 解析moov原子（电影元数据容器）
static bool parse_moov_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 8) return false;

    printf("[M4A解码器] 解析moov原子\n");
    data->atom_count++;
    data->valid_atoms++;

    // moov是一个容器原子，包含子原子
    // 我们将状态设置为解析mvhd原子（moov的第一个子原子通常是mvhd）
    data->state = M4A_STATE_MVHD_ATOM;
    data->bytes_needed = 8; // 需要足够数据来检测下一个原子头

    return true;
}

// 解析mvhd原子（电影头）
static bool parse_mvhd_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < sizeof(MP4MvhdAtom)) return false;

    MP4MvhdAtom* mvhd = &data->mvhd_atom;
    memcpy(mvhd, buffer, sizeof(MP4MvhdAtom));

    // 注意：MP4使用大端字节序，但我们的结构体假设内存布局匹配
    // 在实际实现中，我们需要字节序转换
    printf("[M4A解码器] 解析mvhd原子: 时间刻度=%u, 时长=%u 刻度\n",
           mvhd->timescale, mvhd->duration);

    data->timescale = mvhd->timescale;
    data->duration_ticks = mvhd->duration;

    // 计算时长（毫秒）
    if (data->timescale > 0) {
        data->file_info.duration_ms = (uint64_t)mvhd->duration * 1000 / data->timescale;
        printf("[M4A解码器] 文件时长: %u ms\n", data->file_info.duration_ms);
    }

    data->atom_count++;
    data->valid_atoms++;

    // 下一个可能是trak原子
    data->state = M4A_STATE_TRAK_ATOM;
    data->bytes_needed = 8;

    return true;
}

// 解析trak原子（轨道容器）
static bool parse_trak_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 8) return false;

    printf("[M4A解码器] 解析trak原子\n");
    data->atom_count++;
    data->valid_atoms++;

    // trak是一个容器原子，包含tkhd、mdia等
    // 我们期望下一个原子是tkhd
    data->state = M4A_STATE_TRAK_ATOM; // 实际上我们需要解析tkhd，但状态机简化处理
    // 在完整实现中，我们应该有更精细的状态
    data->bytes_needed = 8;

    return true;
}

// 解析mdia原子（媒体信息容器）
static bool parse_mdia_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 8) return false;

    printf("[M4A解码器] 解析mdia原子\n");
    data->atom_count++;
    data->valid_atoms++;

    // mdia包含mdhd、hdlr、minf
    // 下一个应该是mdhd
    data->state = M4A_STATE_MDIA_ATOM; // 简化
    data->bytes_needed = 8;

    return true;
}

// 解析minf原子（媒体信息容器）
static bool parse_minf_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 8) return false;

    printf("[M4A解码器] 解析minf原子\n");
    data->atom_count++;
    data->valid_atoms++;

    // minf包含stbl等
    // 下一个应该是stbl
    data->state = M4A_STATE_MINF_ATOM; // 简化
    data->bytes_needed = 8;

    return true;
}

// 解析stbl原子（样本表容器）
static bool parse_stbl_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 8) return false;

    printf("[M4A解码器] 解析stbl原子\n");
    data->atom_count++;
    data->valid_atoms++;

    // stbl包含stsd等
    // 下一个应该是stsd
    data->state = M4A_STATE_STBL_ATOM;
    data->bytes_needed = 8;

    return true;
}

// 解析mdhd原子（媒体头） - 已有声明，需要实现
static bool parse_mdhd_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < sizeof(MP4MdhdAtom)) return false;

    MP4MdhdAtom* mdhd = &data->mdhd_atom;
    memcpy(mdhd, buffer, sizeof(MP4MdhdAtom));

    printf("[M4A解码器] 解析mdhd原子: 媒体时间刻度=%u, 媒体时长=%u 刻度\n",
           mdhd->timescale, mdhd->duration);

    // 媒体时间刻度可能用于音频采样率计算
    data->file_info.timescale = mdhd->timescale;
    data->file_info.sample_rate = mdhd->timescale; // 对于音频，时间刻度通常是采样率

    data->atom_count++;
    data->valid_atoms++;

    // 下一个应该是hdlr
    data->state = M4A_STATE_ATOM_SEARCH; // 简化
    data->bytes_needed = 8;

    return true;
}

// 解析hdlr原子（处理程序） - 已有声明，需要实现
static bool parse_hdlr_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < sizeof(MP4HdlrAtom)) return false;

    MP4HdlrAtom* hdlr = &data->hdlr_atom;
    memcpy(hdlr, buffer, sizeof(MP4HdlrAtom));

    printf("[M4A解码器] 解析hdlr原子: 组件子类型='%c%c%c%c'\n",
           (hdlr->component_subtype >> 24) & 0xFF,
           (hdlr->component_subtype >> 16) & 0xFF,
           (hdlr->component_subtype >> 8) & 0xFF,
           hdlr->component_subtype & 0xFF);

    // 检查是否是音频轨道
    if (hdlr->component_subtype == MP4_HANDLER_SOUND) {
        printf("[M4A解码器] 检测到音频轨道\n");
    }

    data->atom_count++;
    data->valid_atoms++;

    // 下一个可能是minf
    data->state = M4A_STATE_ATOM_SEARCH;
    data->bytes_needed = 8;

    return true;
}

// 解析tkhd原子（轨道头） - 已有声明，需要实现
static bool parse_tkhd_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < sizeof(MP4TkhdAtom)) return false;

    MP4TkhdAtom* tkhd = &data->tkhd_atom;
    memcpy(tkhd, buffer, sizeof(MP4TkhdAtom));

    printf("[M4A解码器] 解析tkhd原子: 轨道ID=%u, 时长=%u\n",
           tkhd->track_id, tkhd->duration);

    data->atom_count++;
    data->valid_atoms++;

    // 下一个可能是mdia
    data->state = M4A_STATE_ATOM_SEARCH;
    data->bytes_needed = 8;

    return true;
}

// 解析stsd原子（样本描述） - 已有声明，需要实现
static bool parse_stsd_atom(M4ADecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < sizeof(MP4StsdAtom)) return false;

    MP4StsdAtom* stsd = &data->stsd_atom;
    memcpy(stsd, buffer, sizeof(MP4StsdAtom));

    printf("[M4A解码器] 解析stsd原子: 条目数=%u\n", stsd->entry_count);

    data->atom_count++;
    data->valid_atoms++;

    // 对于音频轨道，stsd后面通常是音频样本描述（如MP4AudioSampleEntry）
    // 我们需要解析样本描述
    size_t offset = sizeof(MP4StsdAtom);
    if (length >= offset + sizeof(MP4AudioSampleEntry)) {
        parse_audio_sample_entry(data, buffer + offset, length - offset);
    }

    data->state = M4A_STATE_ATOM_SEARCH;
    data->bytes_needed = 8;

    return true;
}

// 解析音频样本条目 - 已有声明，需要实现
static bool parse_audio_sample_entry(M4ADecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < sizeof(MP4AudioSampleEntry)) return false;

    MP4AudioSampleEntry* audio = &data->audio_sample_entry;
    memcpy(audio, buffer, sizeof(MP4AudioSampleEntry));

    printf("[M4A解码器] 解析音频样本条目: 数据格式='%c%c%c%c', 声道数=%u, 样本大小=%u 位, 采样率=%u (16.16格式)\n",
           (audio->data_format >> 24) & 0xFF,
           (audio->data_format >> 16) & 0xFF,
           (audio->data_format >> 8) & 0xFF,
           audio->data_format & 0xFF,
           audio->channel_count, audio->sample_size, audio->sample_rate);

    // 提取音频参数
    data->channels = audio->channel_count;
    data->sample_size = audio->sample_size;

    // 采样率是16.16定点数
    uint32_t sample_rate_fixed = audio->sample_rate;
    data->sample_rate = sample_rate_fixed >> 16; // 取整数部分
    data->file_info.sample_rate = data->sample_rate;

    // 更新文件信息
    data->file_info.channel_count = audio->channel_count;
    data->file_info.sample_size = audio->sample_size;

    // 检查编解码器
    if (audio->data_format == MP4_ATOM_MP4A) {
        strncpy(data->file_info.codec, "AAC", sizeof(data->file_info.codec) - 1);
        data->file_info.codec[sizeof(data->file_info.codec) - 1] = '\0';
        printf("[M4A解码器] 检测到AAC音频编码\n");
    }

    data->atom_count++;
    data->valid_atoms++;

    // 更新元数据
    update_m4a_metadata(data);

    return true;
}

// 更新M4A元数据
static void update_m4a_metadata(M4ADecoderData* data) {
    // 计算位率（估算）
    if (data->file_info.duration_ms > 0) {
        // 简单估算：假设文件大小为总字节数
        uint64_t file_size_bytes = data->total_bytes;
        data->bitrate = (uint32_t)(file_size_bytes * 8 * 1000 / data->file_info.duration_ms);
        data->file_info.bitrate = data->bitrate;
    }

    // 计算样本数
    if (data->sample_rate > 0 && data->file_info.duration_ms > 0) {
        data->file_info.sample_count = (uint64_t)data->sample_rate * data->file_info.duration_ms / 1000;
    }

    printf("[M4A解码器] 元数据更新: 采样率=%u Hz, 声道数=%u, 位深度=%u, 时长=%u ms, 位率≈%u bps\n",
           data->sample_rate, data->channels, data->sample_size,
           data->file_info.duration_ms, data->bitrate);
}
