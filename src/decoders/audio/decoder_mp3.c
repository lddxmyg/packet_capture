#include "memory_stats_helper.h"
#include "decoders/audio/decoder_mp3.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool mp3_decoder_init(Decoder* decoder);
static void mp3_decoder_reset(Decoder* decoder);
static size_t mp3_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* mp3_decoder_get_protocol(Decoder* decoder);
static void mp3_decoder_destroy(Decoder* decoder);
static void* mp3_decoder_get_metadata(Decoder* decoder);
static void mp3_decoder_free_metadata(void* metadata);

// MP3解析辅助函数
static bool parse_mp3_frame_header(MP3DecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_id3_tag(MP3DecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_xing_header(MP3DecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_vbri_header(MP3DecoderData* data, const uint8_t* buffer, size_t length);
static uint32_t calculate_frame_size(const MP3FrameHeader* header);
static uint32_t get_bitrate_from_index(uint8_t version, uint8_t layer, uint8_t bitrate_index);
static uint32_t get_sampling_rate_from_index(uint8_t version, uint8_t sampling_index);
static uint32_t get_samples_per_frame(uint8_t version, uint8_t layer);
static void update_mp3_metadata(MP3DecoderData* data);
static void expand_buffer(MP3DecoderData* data, size_t needed_size, int mem_category);
static bool find_sync_word(MP3DecoderData* data, const uint8_t* data_ptr, size_t length, size_t* sync_pos);
static void process_frame_data(MP3DecoderData* data, const uint8_t* buffer, size_t length);

// MP3位率表 (kbps) [version][layer][index]
// version: 0=MPEG2.5, 1=保留, 2=MPEG2, 3=MPEG1
// layer: 0=保留, 1=Layer III, 2=Layer II, 3=Layer I
// index: 0=自由格式, 1-14=有效位率, 15=无效
const uint16_t mp3_bitrate_table[4][4][16] = {
    // MPEG2.5
    {
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, // 保留
        {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0}, // Layer III
        {0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256, 0}, // Layer II
        {0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448, 0}  // Layer I
    },
    // 保留 (不使用)
    {{0}, {0}, {0}, {0}},
    // MPEG2
    {
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, // 保留
        {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0}, // Layer III
        {0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256, 0}, // Layer II
        {0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448, 0}  // Layer I
    },
    // MPEG1
    {
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, // 保留
        {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0}, // Layer III
        {0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256, 0}, // Layer II
        {0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448, 0}  // Layer I
    }
};

// MP3采样率表 (Hz) [version][index]
// version: 0=MPEG2.5, 1=保留, 2=MPEG2, 3=MPEG1
// index: 0=44100, 1=48000, 2=32000, 3=保留
const uint16_t mp3_sampling_rate_table[4][4] = {
    {11025, 12000,  8000, 0}, // MPEG2.5
    {0, 0, 0, 0},             // 保留
    {22050, 24000, 16000, 0}, // MPEG2
    {44100, 48000, 32000, 0}  // MPEG1
};

// 每帧样本数表 [version][layer]
// version: 0=MPEG2.5, 1=保留, 2=MPEG2, 3=MPEG1
// layer: 0=保留, 1=Layer III, 2=Layer II, 3=Layer I
const uint16_t mp3_samples_per_frame_table[4][4] = {
    {0, 576, 1152, 384}, // MPEG2.5 (同MPEG2)
    {0, 0, 0, 0},        // 保留
    {0, 576, 1152, 384}, // MPEG2
    {0, 1152, 1152, 384} // MPEG1
};

// 创建MP3解码器
Decoder* mp3_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_MP3_DECODER);
    if (!decoder) {
        return NULL;
    }

    MP3DecoderData* data = (MP3DecoderData*)DEC_MALLOC_CAT(sizeof(MP3DecoderData), MEM_CATEGORY_MP3_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(MP3DecoderData));
    strncpy(data->protocol, "mp3", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;

    // 初始化MP3特定字段
    data->state = MP3_STATE_SYNC_SEARCH;
    data->bytes_needed = 4; // 初始需要足够字节来检测同步字
    data->data_received = 0;
    data->frame_count = 0;
    data->valid_frames = 0;
    data->sync_errors = 0;
    data->crc_errors = 0;
    data->bitrate = 0;
    data->sampling_rate = 0;
    data->channels = 2; // 默认立体声
    data->duration_ms = 0;
    data->id3_tag.has_id3v1 = 0;
    data->id3_tag.has_id3v2 = 0;

    decoder->private_data = data;
    decoder->init = mp3_decoder_init;
    decoder->reset = mp3_decoder_reset;
    decoder->decode = mp3_decoder_decode;
    decoder->get_protocol = mp3_decoder_get_protocol;
    decoder->destroy = mp3_decoder_destroy;
    decoder->get_metadata = mp3_decoder_get_metadata;
    decoder->free_metadata = mp3_decoder_free_metadata;

    decoder->mem_category = MEM_CATEGORY_MP3_DECODER;
    return decoder;
}

// 初始化解码器
static bool mp3_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    MP3DecoderData* data = (MP3DecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    return true;
}

// 重置解码器
static void mp3_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    MP3DecoderData* data = (MP3DecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
}

// 辅助函数实现
static uint32_t get_bitrate_from_index(uint8_t version, uint8_t layer, uint8_t bitrate_index) {
    if (bitrate_index == 0 || bitrate_index == 15) return 0; // 自由格式或无效
    if (version >= 4 || layer >= 4 || bitrate_index >= 16) return 0;
    return mp3_bitrate_table[version][layer][bitrate_index] * 1000; // 转换为bps
}

static uint32_t get_sampling_rate_from_index(uint8_t version, uint8_t sampling_index) {
    if (sampling_index >= 4) return 0;
    if (version >= 4) return 0;
    return mp3_sampling_rate_table[version][sampling_index];
}

static uint32_t get_samples_per_frame(uint8_t version, uint8_t layer) {
    if (version >= 4 || layer >= 4) return 0;
    return mp3_samples_per_frame_table[version][layer];
}

static uint32_t calculate_frame_size(const MP3FrameHeader* header) {
    // 提取字段
    uint8_t version = header->version;
    uint8_t layer = header->layer;
    uint8_t bitrate_index = header->bitrate_index;
    uint8_t sampling_index = header->sampling_freq;
    uint8_t padding = header->padding;

    uint32_t bitrate = get_bitrate_from_index(version, layer, bitrate_index);
    uint32_t sampling_rate = get_sampling_rate_from_index(version, sampling_index);

    if (bitrate == 0 || sampling_rate == 0) return 0;

    // 计算帧大小 (字节)
    // 对于Layer I: 帧大小 = (12 * 位率 / 采样率 + 填充) * 4
    // 对于Layer II/III: 帧大小 = 144 * 位率 / 采样率 + 填充
    uint32_t frame_size;
    if (layer == 3) { // Layer I
        frame_size = (12 * bitrate / sampling_rate + padding) * 4;
    } else { // Layer II or III
        frame_size = 144 * bitrate / sampling_rate + padding;
    }

    return frame_size;
}

static void expand_buffer(MP3DecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;

    size_t new_capacity = data->buffer_capacity * 2;
    if (new_capacity < needed_size) new_capacity = needed_size;
    if (new_capacity < 1024) new_capacity = 1024;

    uint8_t* new_buffer = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_capacity, mem_category);
    if (!new_buffer) return;

    data->buffer = new_buffer;
    data->buffer_capacity = new_capacity;
}

static bool find_sync_word(MP3DecoderData* data, const uint8_t* data_ptr, size_t length, size_t* sync_pos) {
    // 简化实现：搜索0xFFFx同步字
    for (size_t i = 0; i + 1 < length; i++) {
        if ((data_ptr[i] & 0xFF) == 0xFF && (data_ptr[i+1] & 0xE0) == 0xE0) {
            *sync_pos = i;
            return true;
        }
    }
    return false;
}

// 解析MP3帧头
static bool parse_mp3_frame_header(MP3DecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 4) return false;

    // 检查同步字: 0xFFFx (x >= 0xE0)
    if (buffer[0] != 0xFF || (buffer[1] & 0xE0) != 0xE0) {
        return false;
    }

    MP3FrameHeader header;
    // 解析帧头位字段 (注意：位字段顺序依赖于字节序)
    // 简化解析：直接访问字节
    uint32_t header_word = (buffer[0] << 24) | (buffer[1] << 16) | (buffer[2] << 8) | buffer[3];

    // 提取字段 (大端序)
    header.sync1 = buffer[0];
    header.sync2 = (buffer[1] >> 5) & 0x07;
    header.version = (buffer[1] >> 3) & 0x03;
    header.layer = (buffer[1] >> 1) & 0x03;
    header.protection = (buffer[1] >> 0) & 0x01;

    header.bitrate_index = (buffer[2] >> 4) & 0x0F;
    header.sampling_freq = (buffer[2] >> 2) & 0x03;
    header.padding = (buffer[2] >> 1) & 0x01;
    header.private_bit = (buffer[2] >> 0) & 0x01;

    header.channel_mode = (buffer[3] >> 6) & 0x03;
    header.mode_extension = (buffer[3] >> 4) & 0x03;
    header.copyright = (buffer[3] >> 3) & 0x01;
    header.original = (buffer[3] >> 2) & 0x01;
    header.emphasis = (buffer[3] >> 0) & 0x03;

    // 验证字段
    if (header.sync1 != 0xFF || header.sync2 != 0x07) {
        data->sync_errors++;
        return false;
    }

    if (header.version == 1 || header.layer == 0) { // 保留值
        return false;
    }

    if (header.bitrate_index == 0 || header.bitrate_index == 15) { // 自由格式或无效
        return false;
    }

    if (header.sampling_freq == 3) { // 保留采样率
        return false;
    }

    // 保存当前帧头
    data->current_frame = header;

    // 计算帧信息
    uint32_t bitrate = get_bitrate_from_index(header.version, header.layer, header.bitrate_index);
    uint32_t sampling_rate = get_sampling_rate_from_index(header.version, header.sampling_freq);
    uint32_t samples_per_frame = get_samples_per_frame(header.version, header.layer);
    uint32_t frame_size = calculate_frame_size(&header);

    if (bitrate == 0 || sampling_rate == 0 || samples_per_frame == 0 || frame_size == 0) {
        return false;
    }

    // 更新帧信息
    data->frame_info.header = header;
    data->frame_info.frame_size = frame_size;
    data->frame_info.samples_per_frame = samples_per_frame;
    data->frame_info.bitrate = bitrate;
    data->frame_info.sampling_rate = sampling_rate;

    // 计算帧时长 (毫秒)
    if (sampling_rate > 0) {
        data->frame_info.duration_ms = (samples_per_frame * 1000) / sampling_rate;
    } else {
        data->frame_info.duration_ms = 0;
    }

    // 更新文件信息
    if (data->frame_count == 0) {
        // 第一帧，设置音频参数
        data->bitrate = bitrate;
        data->sampling_rate = sampling_rate;
        data->channels = (header.channel_mode == 3) ? 1 : 2; // 单声道=1，其他=2

        // 版本和层描述
        const char* version_str = "";
        switch (header.version) {
            case 0: version_str = "MPEG2.5"; break;
            case 2: version_str = "MPEG2"; break;
            case 3: version_str = "MPEG1"; break;
            default: version_str = "未知";
        }

        const char* layer_str = "";
        switch (header.layer) {
            case 1: layer_str = "Layer III"; break;
            case 2: layer_str = "Layer II"; break;
            case 3: layer_str = "Layer I"; break;
            default: layer_str = "未知";
        }

        snprintf(data->file_info.version, sizeof(data->file_info.version), "%s", version_str);
        snprintf(data->file_info.layer, sizeof(data->file_info.layer), "%s", layer_str);

        // 声道模式
        const char* mode_str = "";
        switch (header.channel_mode) {
            case 0: mode_str = "立体声"; break;
            case 1: mode_str = "联合立体声"; break;
            case 2: mode_str = "双声道"; break;
            case 3: mode_str = "单声道"; break;
            default: mode_str = "未知";
        }
        snprintf(data->file_info.channel_mode_str, sizeof(data->file_info.channel_mode_str), "%s", mode_str);
    }

    // 更新平均位率（简单平均）
    if (data->frame_count > 0) {
        data->bitrate = (data->bitrate * data->frame_count + bitrate) / (data->frame_count + 1);
    }

    data->bytes_needed = frame_size - 4; // 还需要读取帧数据（不包括已读的4字节帧头）
    data->data_received = 0;
    data->state = MP3_STATE_FRAME_DATA;

    printf("[MP3解码器] 解析帧头: 版本=%s, 层=%s, 位率=%u kbps, 采样率=%u Hz, 帧大小=%u 字节\n",
           data->file_info.version, data->file_info.layer, bitrate/1000, sampling_rate, frame_size);

    return true;
}

// 解析ID3v2标签
static bool parse_id3_tag(MP3DecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 10) return false;

    // 检查ID3v2标识符
    if (memcmp(buffer, "ID3", 3) != 0) {
        return false;
    }

    ID3v2Header header;
    memcpy(&header, buffer, 10);

    // 验证版本号 (支持v2.2, v2.3, v2.4)
    if (header.version_major < 2 || header.version_major > 4) {
        return false;
    }

    // 计算标签大小 (同步安全编码)
    uint32_t size = 0;
    size = (header.size & 0x7F) |
           ((header.size >> 8) & 0x7F) << 7 |
           ((header.size >> 16) & 0x7F) << 14 |
           ((header.size >> 24) & 0x7F) << 21;

    data->id3_tag.has_id3v2 = 1;
    data->id3_tag.id3v2_version_major = header.version_major;
    data->id3_tag.id3v2_version_minor = header.version_minor;
    data->id3_tag.id3v2_size = size;

    data->bytes_needed = size + 10; // 标签大小 + 头大小
    data->data_received = 10; // 已读取头
    data->state = MP3_STATE_ID3_TAG;
    data->audio_data_offset = size + 10; // 音频数据开始位置

    printf("[MP3解码器] 发现ID3v2.%d.%d标签，大小: %u 字节\n",
           header.version_major, header.version_minor, size);

    return true;
}

// 解析Xing/Info头
static bool parse_xing_header(MP3DecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 12) return false;

    // 检查Xing或Info标识符
    if (memcmp(buffer, "Xing", 4) != 0 && memcmp(buffer, "Info", 4) != 0) {
        return false;
    }

    XingHeader xing;
    memcpy(&xing, buffer, 12); // 至少读取头12字节

    data->xing_info.has_xing = 1;
    memcpy(&data->xing_info.xing, &xing, sizeof(xing));

    // 读取标志位
    uint32_t flags = (buffer[7] << 24) | (buffer[6] << 16) | (buffer[5] << 8) | buffer[4];
    data->xing_info.xing.flags = flags;

    // 如果标志指示有帧数和字节数
    if (flags & 0x01) { // 有帧数
        if (length >= 16) {
            data->xing_info.xing.frames = (buffer[11] << 24) | (buffer[10] << 16) | (buffer[9] << 8) | buffer[8];
            data->xing_info.total_frames = data->xing_info.xing.frames;
        }
    }

    if (flags & 0x02) { // 有字节数
        if (length >= 20) {
            data->xing_info.xing.bytes = (buffer[15] << 24) | (buffer[14] << 16) | (buffer[13] << 8) | buffer[12];
            data->xing_info.total_bytes = data->xing_info.xing.bytes;
        }
    }

    printf("[MP3解码器] 发现%s头，标志: 0x%08X",
           memcmp(buffer, "Xing", 4) == 0 ? "Xing" : "Info", flags);

    if (flags & 0x01) printf(", 帧数: %u", data->xing_info.total_frames);
    if (flags & 0x02) printf(", 字节数: %u", data->xing_info.total_bytes);
    printf("\n");

    // 如果Xing头在第一个音频帧中，需要跳过它
    // 注意：Xing头在第一个音频帧的数据部分，解析后状态应返回帧数据解析

    return true;
}

// 解析VBRI头
static bool parse_vbri_header(MP3DecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 26) return false;

    // 检查VBRI标识符
    if (memcmp(buffer, "VBRI", 4) != 0) {
        return false;
    }

    VBRIHeader vbri;
    memcpy(&vbri, buffer, 26);

    data->xing_info.has_vbri = 1;
    memcpy(&data->xing_info.vbri, &vbri, sizeof(vbri));

    // VBRI头是固定格式
    data->xing_info.total_bytes = vbri.bytes;
    data->xing_info.total_frames = vbri.frames;

    printf("[MP3解码器] 发现VBRI头，版本: %u, 帧数: %u, 字节数: %u\n",
           vbri.version, vbri.frames, vbri.bytes);

    return true;
}

// 更新MP3元数据
static void update_mp3_metadata(MP3DecoderData* data) {
    // 基于已解析的帧更新元数据
    if (data->valid_frames > 0 && data->sampling_rate > 0) {
        // 计算时长 (基于帧数)
        uint32_t total_samples = data->valid_frames * data->frame_info.samples_per_frame;
        data->duration_ms = (total_samples * 1000) / data->sampling_rate;

        // 如果Xing/VBRI头提供了总帧数，使用它
        if (data->xing_info.total_frames > 0) {
            data->file_info.total_frames = data->xing_info.total_frames;
            data->file_info.total_samples = data->xing_info.total_frames * data->frame_info.samples_per_frame;
            data->file_info.total_duration_ms = (data->file_info.total_samples * 1000) / data->sampling_rate;
        } else {
            // 基于当前帧估算
            data->file_info.total_frames = data->valid_frames;
            data->file_info.total_samples = total_samples;
            data->file_info.total_duration_ms = data->duration_ms;
        }

        // 音频数据大小估算
        data->file_info.audio_size = (uint32_t)(data->total_bytes - data->audio_data_offset);

        printf("[MP3解码器] 元数据更新: 时长=%u ms, 帧数=%u, 采样率=%u Hz\n",
               data->duration_ms, data->valid_frames, data->sampling_rate);
    }
}

// 处理帧数据
static void process_frame_data(MP3DecoderData* data, const uint8_t* buffer, size_t length) {
    // 简单计数处理，实际解码器需要解码MP3数据
    data->data_received += length;

    // 检查是否收到完整帧数据
    if (data->data_received >= data->bytes_needed) {
        // 完成当前帧
        data->frame_count++;
        data->valid_frames++;

        printf("[MP3解码器] 完成帧 #%u，大小: %u 字节\n",
               data->valid_frames, data->frame_info.frame_size);

        // 重置状态，搜索下一帧
        data->state = MP3_STATE_SYNC_SEARCH;
        data->bytes_needed = 4; // 需要4字节来检测下一帧
        data->data_received = 0;

        // 更新元数据
        update_mp3_metadata(data);
    }
}

// MP3解码函数
static size_t mp3_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) {
        // 允许空数据但长度为零的调用（用于流式边界测试）
        return 0;
    }

    MP3DecoderData* mp3_data = (MP3DecoderData*)decoder->private_data;

    // 更新统计
    mp3_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(mp3_data, mp3_data->buffer_size + length, decoder->mem_category);
    if (mp3_data->buffer_capacity < mp3_data->buffer_size + length) {
        return 0;
    }

    memcpy(mp3_data->buffer + mp3_data->buffer_size, data, length);
    mp3_data->buffer_size += length;

    // 解析MP3数据
    size_t offset = 0;
    size_t processed = 0;
    size_t output_used = 0;

    while (offset < mp3_data->buffer_size) {
        switch (mp3_data->state) {
            case MP3_STATE_SYNC_SEARCH: {
                // 搜索MP3同步字或ID3标签
                if (mp3_data->buffer_size - offset < mp3_data->bytes_needed) {
                    // 数据不足，等待更多数据
                    goto end_processing;
                }

                // 检查是否是ID3v2标签
                if (offset + 10 <= mp3_data->buffer_size) {
                    if (memcmp(mp3_data->buffer + offset, "ID3", 3) == 0) {
                        if (parse_id3_tag(mp3_data, mp3_data->buffer + offset, mp3_data->buffer_size - offset)) {
                            offset += 10; // 跳过ID3头
                            processed = offset;
                            continue;
                        }
                    }
                }

                // 搜索MP3同步字
                size_t sync_pos = 0;
                if (find_sync_word(mp3_data, mp3_data->buffer + offset, mp3_data->buffer_size - offset, &sync_pos)) {
                    // 找到同步字，可能是一个MP3帧
                    offset += sync_pos;
                    mp3_data->state = MP3_STATE_FRAME_HEADER;
                    mp3_data->bytes_needed = 4; // 需要4字节帧头
                    mp3_data->data_received = 0;
                    continue;
                } else {
                    // 没有找到同步字，跳过一些字节继续搜索
                    size_t skip = mp3_data->buffer_size - offset;
                    if (skip > 1024) skip = 1024; // 最多跳过1KB
                    offset += skip;
                    processed = offset;
                    printf("[MP3解码器] 未找到同步字，跳过 %zu 字节\n", skip);
                }
                break;
            }

            case MP3_STATE_FRAME_HEADER: {
                if (mp3_data->buffer_size - offset < 4) {
                    goto end_processing;
                }

                // 尝试解析MP3帧头
                if (parse_mp3_frame_header(mp3_data, mp3_data->buffer + offset, 4)) {
                    offset += 4;
                    processed = offset;
                    // 状态已更改为MP3_STATE_FRAME_DATA，由parse_mp3_frame_header设置
                } else {
                    // 帧头无效，返回搜索同步字
                    mp3_data->sync_errors++;
                    mp3_data->state = MP3_STATE_SYNC_SEARCH;
                    mp3_data->bytes_needed = 4;
                    offset += 1; // 跳过1字节后继续搜索
                    processed = offset;
                    printf("[MP3解码器] 帧头无效，继续搜索同步字\n");
                }
                break;
            }

            case MP3_STATE_FRAME_DATA: {
                // 检查是否有足够的数据处理当前帧
                size_t bytes_remaining = mp3_data->bytes_needed - mp3_data->data_received;
                size_t bytes_available = mp3_data->buffer_size - offset;

                if (bytes_available < bytes_remaining) {
                    // 数据不足，等待更多数据
                    goto end_processing;
                }

                // 在第一个音频帧中检查Xing/VBRI头
                if (mp3_data->frame_count == 0 && mp3_data->data_received == 0) {
                    // 检查Xing头 (通常在帧数据的前12+字节)
                    if (bytes_available >= 12) {
                        if (memcmp(mp3_data->buffer + offset, "Xing", 4) == 0 ||
                            memcmp(mp3_data->buffer + offset, "Info", 4) == 0) {
                            parse_xing_header(mp3_data, mp3_data->buffer + offset, bytes_available);
                            // 跳过Xing头继续处理帧数据
                            size_t xing_size = 12; // 最小大小
                            offset += xing_size;
                            mp3_data->data_received += xing_size;
                            continue;
                        }
                    }

                    // 检查VBRI头
                    if (bytes_available >= 26) {
                        if (memcmp(mp3_data->buffer + offset, "VBRI", 4) == 0) {
                            parse_vbri_header(mp3_data, mp3_data->buffer + offset, bytes_available);
                            // 跳过VBRI头
                            offset += 26;
                            mp3_data->data_received += 26;
                            continue;
                        }
                    }
                }

                // 处理帧数据（这里简化处理，实际需要解码MP3）
                size_t to_process = bytes_remaining;
                if (to_process > bytes_available) to_process = bytes_available;

                process_frame_data(mp3_data, mp3_data->buffer + offset, to_process);
                offset += to_process;
                processed = offset;

                break;
            }

            case MP3_STATE_ID3_TAG: {
                // 处理ID3标签数据
                size_t bytes_needed = mp3_data->bytes_needed - mp3_data->data_received;
                size_t bytes_available = mp3_data->buffer_size - offset;

                if (bytes_available < bytes_needed) {
                    goto end_processing;
                }

                // 简单跳过ID3标签数据（实际应该解析）
                offset += bytes_needed;
                mp3_data->data_received += bytes_needed;
                processed = offset;

                // ID3标签处理完成
                mp3_data->state = MP3_STATE_SYNC_SEARCH;
                mp3_data->bytes_needed = 4;

                printf("[MP3解码器] 跳过ID3v2标签，大小: %u 字节\n", mp3_data->id3_tag.id3v2_size);

                break;
            }

            case MP3_STATE_XING_HEADER: {
                // 已并入帧数据处理
                mp3_data->state = MP3_STATE_FRAME_DATA;
                break;
            }
        }
    }

end_processing:
    // 移除已处理的数据
    if (processed > 0) {
        size_t remaining = mp3_data->buffer_size - processed;
        if (remaining > 0) {
            memmove(mp3_data->buffer, mp3_data->buffer + processed, remaining);
        }
        mp3_data->buffer_size = remaining;
    }

    printf("[MP3解码器] 处理 %zu 字节，累计 %zu 字节，帧数: %u，有效帧: %u，同步错误: %u，是否结束: %d\n",
           length, mp3_data->total_bytes, mp3_data->frame_count,
           mp3_data->valid_frames, mp3_data->sync_errors, is_final);

    // 如果is_final为true，生成模拟输出
    if (is_final && mp3_data->valid_frames > 0 && output_capacity > 0) {
        // 模拟解码：生成简单的音频数据
        // 实际实现需要解码MP3帧
        size_t samples_needed = mp3_data->valid_frames * mp3_data->frame_info.samples_per_frame;
        size_t output_size = samples_needed * mp3_data->channels * 2; // 16位PCM

        if (output_size > output_capacity) {
            output_size = output_capacity;
        }

        // 生成简单的测试音
        for (size_t i = 0; i < output_size; i++) {
            output_buffer[i] = (uint8_t)(i % 256);
        }

        printf("[MP3解码器] 完成解码，输出 %zu 字节音频数据\n", output_size);
        return output_size;
    }

    return 0;  // 流式处理中，等待更多数据
}

// 获取协议名称
static const char* mp3_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    MP3DecoderData* data = (MP3DecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void mp3_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        MP3DecoderData* data = (MP3DecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}

// 获取元数据
static void* mp3_decoder_get_metadata(Decoder* decoder) {
    if (!decoder || !decoder->private_data) {
        return NULL;
    }

    MP3DecoderData* data = (MP3DecoderData*)decoder->private_data;

    // 分配并填充元数据结构
    DecoderMetadata* metadata = (DecoderMetadata*)DEC_MALLOC_CAT(sizeof(DecoderMetadata), decoder->mem_category);
    if (!metadata) return NULL;

    memset(metadata, 0, sizeof(DecoderMetadata));

    // 设置通用信息
    metadata->format_name = "MP3";
    metadata->codec_name = "MPEG Audio Layer III";
    metadata->mime_type = "audio/mpeg";

    // 设置音频参数
    metadata->audio_sample_rate = data->sampling_rate;
    metadata->audio_channels = data->channels;
    metadata->audio_bits_per_sample = 16; // MP3通常解码为16位PCM
    metadata->audio_bitrate = data->bitrate;
    metadata->audio_stream_index = 0; // MP3只有一个音频流

    // 设置容器参数
    metadata->file_size = data->total_bytes;
    metadata->stream_count = 1; // MP3只有一个音频流
    metadata->parse_errors = data->sync_errors + data->crc_errors;
    metadata->duration_ms = data->duration_ms;

    // 设置解析状态
    metadata->is_complete = (data->frame_count > 0);
    metadata->has_video = false;
    metadata->has_audio = (data->sampling_rate > 0 && data->channels > 0);

    // ID3标签信息可以存储在格式特定数据中
    if (data->id3_tag.has_id3v1 || data->id3_tag.has_id3v2) {
        // 可以存储ID3标签信息
    }

    return metadata;
}

// 释放元数据
static void mp3_decoder_free_metadata(void* metadata) {
    if (!metadata) return;

    DecoderMetadata* mp3_metadata = (DecoderMetadata*)metadata;

    // 如果分配了格式特定数据，需要释放
    if (mp3_metadata->format_specific_data) {
        DEC_FREE_CAT(mp3_metadata->format_specific_data);
    }

    DEC_FREE_CAT(mp3_metadata);
}
