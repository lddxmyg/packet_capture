#include "decoders/video/decoder_flv.h"
#include "memory_stats_helper.h"
#include "language_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

// 内部函数声明
static bool flv_decoder_init(Decoder* decoder);
static void flv_decoder_reset(Decoder* decoder);
static size_t flv_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* flv_decoder_get_protocol(Decoder* decoder);
static void flv_decoder_destroy(Decoder* decoder);

// 辅助函数
static uint32_t read_be32(const uint8_t* data);
static uint16_t read_be16(const uint8_t* data);
static uint32_t read_be24(const uint8_t* data);
static double read_be_double(const uint8_t* data);
static void parse_flv_header(FLVDecoderData* data, const uint8_t* buffer);
static void parse_tag_header(FLVDecoderData* data, const uint8_t* buffer);
static void process_audio_tag(FLVDecoderData* data, const uint8_t* buffer, size_t length);
static void process_video_tag(FLVDecoderData* data, const uint8_t* buffer, size_t length);
static void process_script_tag(FLVDecoderData* data, const uint8_t* buffer, size_t length);
static void expand_buffer(FLVDecoderData* data, size_t needed_size, int mem_category);

// 详细解析函数
static void parse_aac_sequence_header(FLVDecoderData* data, const uint8_t* buffer, size_t length);
static void parse_avc_sequence_header(FLVDecoderData* data, const uint8_t* buffer, size_t length);
static void parse_avc_nalu(FLVDecoderData* data, const uint8_t* buffer, size_t length);
static size_t parse_amf_value(const uint8_t* buffer, size_t length, size_t offset, FLVDecoderData* data);
static size_t parse_amf_string(const uint8_t* buffer, size_t length, size_t offset, char* out_str, size_t max_len);
static size_t parse_amf_number(const uint8_t* buffer, size_t length, size_t offset, double* out_num);
static size_t parse_amf_object(const uint8_t* buffer, size_t length, size_t offset, FLVDecoderData* data);

// 创建FLV解码器
Decoder* flv_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_FLV_DECODER);
    if (!decoder) {
        return NULL;
    }

    FLVDecoderData* data = (FLVDecoderData*)DEC_MALLOC_CAT(sizeof(FLVDecoderData), MEM_CATEGORY_FLV_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(FLVDecoderData));
    strncpy(data->protocol, "flv", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;

    // 初始化FLV特定字段
    data->previous_tag_size = 0;
    data->tag_count = 0;
    data->audio_tag_count = 0;
    data->video_tag_count = 0;
    data->script_tag_count = 0;
    data->keyframe_count = 0;
    data->has_avc_config = 0;
    data->has_aac_config = 0;
    memset(&data->avc_config, 0, sizeof(data->avc_config));
    memset(&data->aac_config, 0, sizeof(data->aac_config));
    memset(&data->metadata, 0, sizeof(data->metadata));

    // 初始状态：等待FLV文件头 (9字节)
    data->state = FLV_STATE_HEADER;
    data->bytes_needed = sizeof(FLVHeader);
    data->data_received = 0;

    decoder->private_data = data;
    decoder->init = flv_decoder_init;
    decoder->reset = flv_decoder_reset;
    decoder->decode = flv_decoder_decode;
    decoder->get_protocol = flv_decoder_get_protocol;
    decoder->destroy = flv_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_FLV_DECODER;
    return decoder;
}

// 初始化解码器
static bool flv_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    FLVDecoderData* data = (FLVDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->previous_tag_size = 0;
    data->tag_count = 0;
    data->audio_tag_count = 0;
    data->video_tag_count = 0;
    data->script_tag_count = 0;
    data->state = FLV_STATE_HEADER;
    data->bytes_needed = sizeof(FLVHeader);
    data->data_received = 0;
    memset(&data->header, 0, sizeof(data->header));
    memset(&data->current_tag, 0, sizeof(data->current_tag));
    return true;
}

// 重置解码器
static void flv_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    FLVDecoderData* data = (FLVDecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->previous_tag_size = 0;
    data->tag_count = 0;
    data->audio_tag_count = 0;
    data->video_tag_count = 0;
    data->script_tag_count = 0;
    data->state = FLV_STATE_HEADER;
    data->bytes_needed = sizeof(FLVHeader);
    data->data_received = 0;
    memset(&data->header, 0, sizeof(data->header));
    memset(&data->current_tag, 0, sizeof(data->current_tag));
}

// 读取大端序32位整数
static uint32_t read_be32(const uint8_t* data) {
    return ((uint32_t)data[0] << 24) |
           ((uint32_t)data[1] << 16) |
           ((uint32_t)data[2] << 8) |
           (uint32_t)data[3];
}

// 读取大端序16位整数
static uint16_t read_be16(const uint8_t* data) {
    return ((uint16_t)data[0] << 8) | (uint16_t)data[1];
}

// 读取大端序24位整数
static uint32_t read_be24(const uint8_t* data) {
    return ((uint32_t)data[0] << 16) |
           ((uint32_t)data[1] << 8) |
           (uint32_t)data[2];
}

// 读取大端序double (8字节)
static double read_be_double(const uint8_t* data) {
    uint64_t value = 0;
    for (int i = 0; i < 8; i++) {
        value = (value << 8) | data[i];
    }
    double result;
    memcpy(&result, &value, sizeof(double));
    return result;
}

// 解析FLV文件头
static void parse_flv_header(FLVDecoderData* data, const uint8_t* buffer) {
    memcpy(data->header.signature, buffer, 3);
    data->header.version = buffer[3];
    data->header.flags = buffer[4];
    data->header.header_size = read_be32(buffer + 5);

    LANG_PRINT("[FLV decoder] FLV header parsed:\\n", "[FLV解码器] FLV文件头解析成功:\\n");
    LANG_PRINT("  Signature: %c%c%c\\n", "  签名: %c%c%c\\n",
               data->header.signature[0], data->header.signature[1], data->header.signature[2]);
    LANG_PRINT("  Version: %u\\n", "  版本: %u\\n", data->header.version);
    LANG_PRINT("  Flags: 0x%02X", "  标志: 0x%02X", data->header.flags);
    if (data->header.flags & 0x01) LANG_PRINT_SIMPLE(" (has audio)", " (有音频)");
    if (data->header.flags & 0x04) LANG_PRINT_SIMPLE(" (has video)", " (有视频)");
    LANG_PRINT_SIMPLE("\\n", "\\n");
    LANG_PRINT("  Header size: %u bytes\\n", "  头部大小: %u 字节\\n", data->header.header_size);
}

// 解析标签头
static void parse_tag_header(FLVDecoderData* data, const uint8_t* buffer) {
    data->current_tag.tag_type = buffer[0];
    data->current_tag.data_size = read_be24(buffer + 1);
    data->current_tag.timestamp = read_be24(buffer + 4);
    data->current_tag.timestamp_ext = buffer[7];
    data->current_tag.stream_id = read_be24(buffer + 8);

    uint32_t full_timestamp = ((uint32_t)data->current_tag.timestamp_ext << 24) | data->current_tag.timestamp;

    LANG_PRINT("[FLV decoder] Tag #%u header parsed:\\n", "[FLV解码器] 标签 #%u 头部解析成功:\\n", data->tag_count + 1);
    LANG_PRINT("  Tag type: %u", "  标签类型: %u", data->current_tag.tag_type);
    switch (data->current_tag.tag_type) {
        case 8: LANG_PRINT_SIMPLE(" (Audio)", " (音频)"); break;
        case 9: LANG_PRINT_SIMPLE(" (Video)", " (视频)"); break;
        case 18: LANG_PRINT_SIMPLE(" (Script Data)", " (脚本数据)"); break;
        default: LANG_PRINT_SIMPLE(" (Unknown)", " (未知)"); break;
    }
    LANG_PRINT_SIMPLE("\\n", "\\n");
    LANG_PRINT("  Data size: %u bytes\\n", "  数据大小: %u 字节\\n", data->current_tag.data_size);
    LANG_PRINT("  Timestamp: %u ms\\n", "  时间戳: %u ms\\n", full_timestamp);
    LANG_PRINT("  Stream ID: %u\\n", "  流ID: %u\\n", data->current_tag.stream_id);
}

// 处理音频标签
static void process_audio_tag(FLVDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 1) return;

    uint8_t audio_header_byte = buffer[0];
    uint8_t sound_format = (audio_header_byte >> 4) & 0x0F;
    uint8_t sound_rate = (audio_header_byte >> 2) & 0x03;
    uint8_t sound_size = (audio_header_byte >> 1) & 0x01;
    uint8_t sound_type = audio_header_byte & 0x01;

    LANG_PRINT_SIMPLE("[FLV decoder] Audio tag info:\\n", "[FLV解码器] 音频标签信息:\\n");
    LANG_PRINT("  Sound format: %u", "  声音格式: %u", sound_format);
    switch (sound_format) {
        case 0: LANG_PRINT_SIMPLE(" (Linear PCM, platform endian)", " (Linear PCM)"); break;
        case 1: LANG_PRINT_SIMPLE(" (ADPCM)", " (ADPCM)"); break;
        case 2: LANG_PRINT_SIMPLE(" (MP3)", " (MP3)"); break;
        case 3: LANG_PRINT_SIMPLE(" (Linear PCM, little endian)", " (Linear PCM, 小端)"); break;
        case 4: LANG_PRINT_SIMPLE(" (Nellymoser 16kHz mono)", " (Nellymoser 16kHz 单声道)"); break;
        case 5: LANG_PRINT_SIMPLE(" (Nellymoser 8kHz mono)", " (Nellymoser 8kHz 单声道)"); break;
        case 6: LANG_PRINT_SIMPLE(" (Nellymoser)", " (Nellymoser)"); break;
        case 7: LANG_PRINT_SIMPLE(" (G.711 A-law)", " (G.711 A-law)"); break;
        case 8: LANG_PRINT_SIMPLE(" (G.711 mu-law)", " (G.711 mu-law)"); break;
        case 10: LANG_PRINT_SIMPLE(" (AAC)", " (AAC)"); break;
        case 11: LANG_PRINT_SIMPLE(" (Speex)", " (Speex)"); break;
        case 14: LANG_PRINT_SIMPLE(" (MP3 8kHz)", " (MP3 8kHz)"); break;
        case 15: LANG_PRINT_SIMPLE(" (Device-specific)", " (设备特定)"); break;
        default: LANG_PRINT_SIMPLE(" (Unknown)", " (未知)"); break;
    }
    LANG_PRINT_SIMPLE("\\n", "\\n");

    LANG_PRINT_SIMPLE("  Sample rate: ", "  采样率: ");
    switch (sound_rate) {
        case 0: LANG_PRINT_SIMPLE("5.5kHz\\n", "5.5kHz\\n"); break;
        case 1: LANG_PRINT_SIMPLE("11kHz\\n", "11kHz\\n"); break;
        case 2: LANG_PRINT_SIMPLE("22kHz\\n", "22kHz\\n"); break;
        case 3: LANG_PRINT_SIMPLE("44kHz\\n", "44kHz\\n"); break;
    }

    LANG_PRINT("  Sample size: %s\\n", "  采样大小: %s\\n", sound_size ? "16-bit" : "8-bit");
    LANG_PRINT("  Channels: %s\\n", "  声道: %s\\n", sound_type ? "Stereo" : "Mono");

    // 如果是AAC，解析AAC包
    if (sound_format == 10 && length >= 2) {
        uint8_t aac_packet_type = buffer[1];
        LANG_PRINT("  AAC packet type: %u", "  AAC包类型: %u", aac_packet_type);
        if (aac_packet_type == AAC_SEQUENCE_HEADER) {
            LANG_PRINT_SIMPLE(" (Sequence header)\\n", " (序列头)\\n");
            if (length >= 4) {
                parse_aac_sequence_header(data, buffer + 2, length - 2);
            }
        } else if (aac_packet_type == AAC_RAW_DATA) {
            LANG_PRINT_SIMPLE(" (Raw AAC frame data)\\n", " (原始AAC帧数据)\\n");
        }
        LANG_PRINT_SIMPLE("\\n", "\\n");
    }

    data->audio_tag_count++;
}

// 处理视频标签
static void process_video_tag(FLVDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 1) return;

    uint8_t video_header_byte = buffer[0];
    uint8_t frame_type = (video_header_byte >> 4) & 0x0F;
    uint8_t codec_id = video_header_byte & 0x0F;

    LANG_PRINT_SIMPLE("[FLV decoder] Video tag info:\\n", "[FLV解码器] 视频标签信息:\\n");
    LANG_PRINT("  Frame type: %u", "  帧类型: %u", frame_type);
    switch (frame_type) {
        case 1:
            LANG_PRINT_SIMPLE(" (Keyframe)", " (关键帧)");
            data->keyframe_count++;
            break;
        case 2: LANG_PRINT_SIMPLE(" (Inter frame)", " (普通帧)"); break;
        case 3: LANG_PRINT_SIMPLE(" (Disposable inter frame)", " (可丢弃帧)"); break;
        case 4: LANG_PRINT_SIMPLE(" (Generated keyframe)", " (生成关键帧)"); break;
        case 5: LANG_PRINT_SIMPLE(" (Video info/command frame)", " (视频信息/命令帧)"); break;
        default: LANG_PRINT_SIMPLE(" (Unknown)", " (未知)"); break;
    }
    LANG_PRINT_SIMPLE("\\n", "\\n");

    LANG_PRINT("  Codec ID: %u", "  编码ID: %u", codec_id);
    switch (codec_id) {
        case 1: LANG_PRINT_SIMPLE(" (JPEG)", " (JPEG)"); break;
        case 2: LANG_PRINT_SIMPLE(" (Sorenson H.263)", " (Sorenson H.263)"); break;
        case 3: LANG_PRINT_SIMPLE(" (Screen video)", " (Screen video)"); break;
        case 4: LANG_PRINT_SIMPLE(" (On2 VP6)", " (On2 VP6)"); break;
        case 5: LANG_PRINT_SIMPLE(" (On2 VP6 with alpha)", " (On2 VP6 带alpha)"); break;
        case 6: LANG_PRINT_SIMPLE(" (Screen video v2)", " (Screen video v2)"); break;
        case 7: LANG_PRINT_SIMPLE(" (AVC/H.264)", " (AVC/H.264)"); break;
        default: LANG_PRINT_SIMPLE(" (Unknown)", " (未知)"); break;
    }
    LANG_PRINT_SIMPLE("\\n", "\\n");

    // 如果是AVC/H.264，解析AVC包
    if (codec_id == 7 && length >= 5) {
        uint8_t avc_packet_type = buffer[1];
        int32_t composition_time = (int32_t)read_be24(buffer + 2);

        LANG_PRINT("  AVC packet type: %u", "  AVC包类型: %u", avc_packet_type);
        if (avc_packet_type == AVC_SEQUENCE_HEADER) {
            LANG_PRINT_SIMPLE(" (Sequence header)\\n", " (序列头)\\n");
            if (length >= 10) {
                parse_avc_sequence_header(data, buffer + 5, length - 5);
            }
        } else if (avc_packet_type == AVC_NALU) {
            LANG_PRINT_SIMPLE(" (NALU)\\n", " (NALU)\\n");
            LANG_PRINT("  Composition time: %d ms\\n", "  合成时间偏移: %d ms\\n", composition_time);
            if (length > 5) {
                parse_avc_nalu(data, buffer + 5, length - 5);
            }
        } else if (avc_packet_type == AVC_END_OF_SEQUENCE) {
            LANG_PRINT_SIMPLE(" (End of sequence)\\n", " (序列结束)\\n");
        }
    }

    data->video_tag_count++;
}

// 处理脚本标签
static void process_script_tag(FLVDecoderData* data, const uint8_t* buffer, size_t length) {
    LANG_PRINT("  [FLV decoder] Script data tag, size: %zu bytes\\n", "  [FLV解码器] 脚本数据标签，大小: %zu 字节\\n", length);

    if (length < 1) return;

    // 解析AMF数据
    size_t offset = 0;

    // 第一个值通常是字符串 "onMetaData"
    if (buffer[offset] == AMF_STRING) {
        char method_name[256] = {0};
        offset = parse_amf_string(buffer, length, offset, method_name, sizeof(method_name));
        LANG_PRINT("  Method: %s\\n", "  方法: %s\\n", method_name);

        // 第二个值通常是ECMA数组，包含元数据
        if (offset < length && buffer[offset] == AMF_ECMA_ARRAY) {
            offset = parse_amf_object(buffer, length, offset, data);
            data->metadata.has_metadata = 1;

            // 打印解析的元数据
            if (data->metadata.duration > 0) {
                LANG_PRINT("  Duration: %.2f seconds\\n", "  时长: %.2f 秒\\n", data->metadata.duration);
            }
            if (data->metadata.width > 0 && data->metadata.height > 0) {
                LANG_PRINT("  Video: %.0fx%.0f @ %.2f fps\\n", "  视频: %.0fx%.0f @ %.2f 帧/秒\\n",
                           data->metadata.width, data->metadata.height, data->metadata.framerate);
            }
            if (data->metadata.videodatarate > 0) {
                LANG_PRINT("  Video bitrate: %.2f kbps\\n", "  视频码率: %.2f kbps\\n", data->metadata.videodatarate);
            }
            if (data->metadata.audiosamplerate > 0) {
                LANG_PRINT("  Audio: %.0f Hz, %.0f-bit, %s\\n", "  音频: %.0f Hz, %.0f-位, %s\\n",
                           data->metadata.audiosamplerate, data->metadata.audiosamplesize,
                           data->metadata.stereo ? "Stereo" : "Mono");
            }
            if (data->metadata.audiodatarate > 0) {
                LANG_PRINT("  Audio bitrate: %.2f kbps\\n", "  音频码率: %.2f kbps\\n", data->metadata.audiodatarate);
            }
        }
    }

    data->script_tag_count++;
}

// 扩展缓冲区
static void expand_buffer(FLVDecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;

    size_t new_capacity = data->buffer_capacity * 2;
    if (new_capacity < needed_size) new_capacity = needed_size;
    if (new_capacity < 1024) new_capacity = 1024;

    uint8_t* new_buffer = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_capacity, mem_category);
    if (!new_buffer) return;

    data->buffer = new_buffer;
    data->buffer_capacity = new_capacity;
}

// FLV解码函数
static size_t flv_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    FLVDecoderData* flv_data = (FLVDecoderData*)decoder->private_data;
    size_t processed = 0;
    size_t output_size = 0;

    // 更新统计
    flv_data->total_bytes += length;

    while (processed < length) {
        size_t remaining = length - processed;
        const uint8_t* current_data = data + processed;

        // 根据当前状态处理数据
        switch (flv_data->state) {
            case FLV_STATE_HEADER: {
                // 等待FLV文件头 (9字节)
                size_t to_copy = (remaining < flv_data->bytes_needed) ? remaining : flv_data->bytes_needed;

                // 确保有足够空间存储头部
                expand_buffer(flv_data, sizeof(FLVHeader), decoder->mem_category);
                memcpy(flv_data->buffer + flv_data->data_received, current_data, to_copy);
                flv_data->data_received += to_copy;
                processed += to_copy;
                flv_data->bytes_needed -= to_copy;

                if (flv_data->bytes_needed == 0) {
                    // 已收到完整头部
                    if (flv_data->data_received < sizeof(FLVHeader)) {
                        printf("[FLV解码器] 错误：头部数据不完整\n");
                        return 0;
                    }

                    // 验证FLV签名
                    if (flv_data->buffer[0] != 'F' || flv_data->buffer[1] != 'L' || flv_data->buffer[2] != 'V') {
                        printf("[FLV解码器] 错误：无效的FLV签名\n");
                        return 0;
                    }

                    parse_flv_header(flv_data, flv_data->buffer);

                    // 如果头部大小大于9，需要跳过额外字节
                    if (flv_data->header.header_size > sizeof(FLVHeader)) {
                        size_t extra = flv_data->header.header_size - sizeof(FLVHeader);
                        flv_data->bytes_needed = extra;
                        flv_data->state = FLV_STATE_HEADER;  // 继续跳过额外头部数据
                    } else {
                        // 头部解析完成，进入标签大小状态（第一个previous_tag_size为0）
                        flv_data->bytes_needed = 4;
                        flv_data->state = FLV_STATE_TAG_SIZE;
                    }
                    flv_data->data_received = 0;
                }
                break;
            }

            case FLV_STATE_TAG_SIZE: {
                // 等待上一个标签大小 (4字节)
                size_t to_copy = (remaining < flv_data->bytes_needed) ? remaining : flv_data->bytes_needed;
                memcpy(flv_data->buffer + flv_data->data_received, current_data, to_copy);
                flv_data->data_received += to_copy;
                processed += to_copy;
                flv_data->bytes_needed -= to_copy;

                if (flv_data->bytes_needed == 0) {
                    // 解析上一个标签大小
                    flv_data->previous_tag_size = read_be32(flv_data->buffer);
                    if (flv_data->tag_count > 0) {
                        printf("[FLV解码器] 上一个标签大小: %u 字节\n", flv_data->previous_tag_size);
                    }

                    // 进入标签头状态
                    flv_data->bytes_needed = sizeof(FLVTagHeader);
                    flv_data->state = FLV_STATE_TAG_HEADER;
                    flv_data->data_received = 0;
                }
                break;
            }

            case FLV_STATE_TAG_HEADER: {
                // 等待标签头 (11字节)
                size_t to_copy = (remaining < flv_data->bytes_needed) ? remaining : flv_data->bytes_needed;
                memcpy(flv_data->buffer + flv_data->data_received, current_data, to_copy);
                flv_data->data_received += to_copy;
                processed += to_copy;
                flv_data->bytes_needed -= to_copy;

                if (flv_data->bytes_needed == 0) {
                    // 解析标签头
                    parse_tag_header(flv_data, flv_data->buffer);

                    // 进入标签数据状态
                    flv_data->bytes_needed = flv_data->current_tag.data_size;
                    flv_data->state = FLV_STATE_TAG_DATA;
                    flv_data->data_received = 0;
                }
                break;
            }

            case FLV_STATE_TAG_DATA: {
                // 等待标签数据
                size_t to_copy = (remaining < flv_data->bytes_needed) ? remaining : flv_data->bytes_needed;

                // 确保有足够空间存储标签数据
                expand_buffer(flv_data, flv_data->current_tag.data_size, decoder->mem_category);
                memcpy(flv_data->buffer + flv_data->data_received, current_data, to_copy);
                flv_data->data_received += to_copy;
                processed += to_copy;
                flv_data->bytes_needed -= to_copy;

                if (flv_data->bytes_needed == 0) {
                    // 已收到完整的标签数据
                    flv_data->tag_count++;

                    // 根据标签类型处理数据
                    switch (flv_data->current_tag.tag_type) {
                        case 8:  // 音频标签
                            process_audio_tag(flv_data, flv_data->buffer, flv_data->current_tag.data_size);
                            break;
                        case 9:  // 视频标签
                            process_video_tag(flv_data, flv_data->buffer, flv_data->current_tag.data_size);
                            break;
                        case 18: // 脚本标签
                            process_script_tag(flv_data, flv_data->buffer, flv_data->current_tag.data_size);
                            break;
                        default:
                            printf("[FLV解码器] 未知标签类型: %u\n", flv_data->current_tag.tag_type);
                            break;
                    }

                    // 输出模拟数据（反转输入作为示例）
                    size_t tag_output_size = flv_data->current_tag.data_size;
                    if (tag_output_size > 0 && output_buffer && output_capacity > 0) {
                        size_t copy_size = (tag_output_size > output_capacity) ? output_capacity : tag_output_size;
                        for (size_t i = 0; i < copy_size; i++) {
                            output_buffer[output_size + i] = flv_data->buffer[copy_size - 1 - i];
                        }
                        output_size += copy_size;
                    }

                    // 回到标签大小状态，处理下一个标签
                    flv_data->bytes_needed = 4;
                    flv_data->state = FLV_STATE_TAG_SIZE;
                    flv_data->data_received = 0;
                }
                break;
            }
        }
    }

    // 如果收到结束标志，强制完成当前状态
    if (is_final && flv_data->bytes_needed > 0) {
        printf("[FLV解码器] 流结束，但仍有 %zu 字节数据未完成\n", flv_data->bytes_needed);
    }

    if (is_final) {
        printf("[FLV解码器] 完成解码，总计: %u 个标签 (音频: %u, 视频: %u, 脚本: %u)\n",
               flv_data->tag_count, flv_data->audio_tag_count, flv_data->video_tag_count, flv_data->script_tag_count);
    }

    return output_size;
}

// 获取协议名称
static const char* flv_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    FLVDecoderData* data = (FLVDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void flv_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        FLVDecoderData* data = (FLVDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}

// 解析AAC序列头 (AudioSpecificConfig)
static void parse_aac_sequence_header(FLVDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 2) return;

    // AudioSpecificConfig 前2字节
    uint16_t config = read_be16(buffer);
    data->aac_config.audio_object_type = (config >> 11) & 0x1F;
    data->aac_config.sampling_frequency_index = (config >> 7) & 0x0F;
    data->aac_config.channel_configuration = (config >> 3) & 0x0F;

    // 采样率表
    static const uint32_t sampling_frequencies[] = {
        96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050,
        16000, 12000, 11025, 8000, 7350, 0, 0, 0
    };
    data->aac_config.sampling_frequency = sampling_frequencies[data->aac_config.sampling_frequency_index];
    data->has_aac_config = 1;

    LANG_PRINT("  AAC config: Object type=%u, Sample rate=%u Hz, Channels=%u\\n",
               "  AAC配置: 对象类型=%u, 采样率=%u Hz, 声道=%u\\n",
               data->aac_config.audio_object_type,
               data->aac_config.sampling_frequency,
               data->aac_config.channel_configuration);
}

// 解析AVC序列头 (AVCDecoderConfigurationRecord)
static void parse_avc_sequence_header(FLVDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 7) return;

    data->avc_config.configuration_version = buffer[0];
    data->avc_config.avc_profile_indication = buffer[1];
    data->avc_config.profile_compatibility = buffer[2];
    data->avc_config.avc_level_indication = buffer[3];
    data->avc_config.length_size_minus_one = buffer[4] & 0x03;
    data->avc_config.num_of_sps = buffer[5] & 0x1F;

    size_t offset = 6;
    if (data->avc_config.num_of_sps > 0 && offset + 2 <= length) {
        data->avc_config.sps_length = read_be16(buffer + offset);
        offset += 2 + data->avc_config.sps_length;
    }

    if (offset + 1 <= length) {
        data->avc_config.num_of_pps = buffer[offset];
        offset++;
        if (data->avc_config.num_of_pps > 0 && offset + 2 <= length) {
            data->avc_config.pps_length = read_be16(buffer + offset);
        }
    }

    data->has_avc_config = 1;

    LANG_PRINT("  AVC config: Profile=%u, Level=%u, NALU length=%u bytes\\n",
               "  AVC配置: Profile=%u, Level=%u, NALU长度=%u 字节\\n",
               data->avc_config.avc_profile_indication,
               data->avc_config.avc_level_indication,
               data->avc_config.length_size_minus_one + 1);
    LANG_PRINT("  SPS count=%u (length=%u), PPS count=%u (length=%u)\\n",
               "  SPS数量=%u (长度=%u), PPS数量=%u (长度=%u)\\n",
               data->avc_config.num_of_sps, data->avc_config.sps_length,
               data->avc_config.num_of_pps, data->avc_config.pps_length);
}

// 解析AVC NALU
static void parse_avc_nalu(FLVDecoderData* data, const uint8_t* buffer, size_t length) {
    if (!data->has_avc_config || length < 4) return;

    uint8_t nalu_length_size = data->avc_config.length_size_minus_one + 1;
    size_t offset = 0;
    uint32_t nalu_count = 0;

    while (offset + nalu_length_size <= length) {
        uint32_t nalu_length = 0;
        if (nalu_length_size == 4) {
            nalu_length = read_be32(buffer + offset);
        } else if (nalu_length_size == 2) {
            nalu_length = read_be16(buffer + offset);
        } else if (nalu_length_size == 1) {
            nalu_length = buffer[offset];
        }
        offset += nalu_length_size;

        if (offset + nalu_length > length) break;

        if (nalu_length > 0) {
            uint8_t nalu_type = buffer[offset] & 0x1F;
            nalu_count++;

            const char* nalu_type_name = "Unknown";
            switch (nalu_type) {
                case 1: nalu_type_name = "Non-IDR slice"; break;
                case 5: nalu_type_name = "IDR slice"; break;
                case 6: nalu_type_name = "SEI"; break;
                case 7: nalu_type_name = "SPS"; break;
                case 8: nalu_type_name = "PPS"; break;
                case 9: nalu_type_name = "AUD"; break;
            }

            LANG_PRINT("    NALU #%u: type=%u (%s), size=%u bytes\\n",
                       "    NALU #%u: 类型=%u (%s), 大小=%u 字节\\n",
                       nalu_count, nalu_type, nalu_type_name, nalu_length);
        }

        offset += nalu_length;
    }
}

// 解析AMF字符串
static size_t parse_amf_string(const uint8_t* buffer, size_t length, size_t offset, char* out_str, size_t max_len) {
    if (offset >= length || buffer[offset] != AMF_STRING) return offset;
    offset++; // 跳过类型字节

    if (offset + 2 > length) return offset;
    uint16_t str_len = read_be16(buffer + offset);
    offset += 2;

    if (offset + str_len > length) return offset;
    size_t copy_len = (str_len < max_len - 1) ? str_len : (max_len - 1);
    memcpy(out_str, buffer + offset, copy_len);
    out_str[copy_len] = '\0';
    offset += str_len;

    return offset;
}

// 解析AMF数字
static size_t parse_amf_number(const uint8_t* buffer, size_t length, size_t offset, double* out_num) {
    if (offset >= length || buffer[offset] != AMF_NUMBER) return offset;
    offset++; // 跳过类型字节

    if (offset + 8 > length) return offset;
    *out_num = read_be_double(buffer + offset);
    offset += 8;

    return offset;
}

// 解析AMF对象/ECMA数组
static size_t parse_amf_object(const uint8_t* buffer, size_t length, size_t offset, FLVDecoderData* data) {
    if (offset >= length) return offset;

    uint8_t type = buffer[offset];
    offset++; // 跳过类型字节

    // 如果是ECMA数组，跳过数组长度
    if (type == AMF_ECMA_ARRAY) {
        if (offset + 4 > length) return offset;
        offset += 4; // 跳过数组长度
    }

    // 解析对象属性
    while (offset + 3 < length) {
        // 读取属性名长度
        uint16_t name_len = read_be16(buffer + offset);
        offset += 2;

        if (name_len == 0) {
            // 对象结束标记
            if (offset < length && buffer[offset] == AMF_OBJECT_END) {
                offset++;
            }
            break;
        }

        if (offset + name_len > length) break;

        // 读取属性名
        char prop_name[256] = {0};
        size_t copy_len = (name_len < sizeof(prop_name) - 1) ? name_len : (sizeof(prop_name) - 1);
        memcpy(prop_name, buffer + offset, copy_len);
        offset += name_len;

        if (offset >= length) break;

        // 读取属性值
        uint8_t value_type = buffer[offset];
        if (value_type == AMF_NUMBER) {
            double value = 0;
            offset = parse_amf_number(buffer, length, offset, &value);

            // 保存常见的元数据字段
            if (strcmp(prop_name, "duration") == 0) data->metadata.duration = value;
            else if (strcmp(prop_name, "width") == 0) data->metadata.width = value;
            else if (strcmp(prop_name, "height") == 0) data->metadata.height = value;
            else if (strcmp(prop_name, "videodatarate") == 0) data->metadata.videodatarate = value;
            else if (strcmp(prop_name, "framerate") == 0) data->metadata.framerate = value;
            else if (strcmp(prop_name, "videocodecid") == 0) data->metadata.videocodecid = value;
            else if (strcmp(prop_name, "audiodatarate") == 0) data->metadata.audiodatarate = value;
            else if (strcmp(prop_name, "audiosamplerate") == 0) data->metadata.audiosamplerate = value;
            else if (strcmp(prop_name, "audiosamplesize") == 0) data->metadata.audiosamplesize = value;
            else if (strcmp(prop_name, "audiocodecid") == 0) data->metadata.audiocodecid = value;
            else if (strcmp(prop_name, "filesize") == 0) data->metadata.filesize = value;
        } else if (value_type == AMF_BOOLEAN) {
            offset++; // 跳过类型
            if (offset < length) {
                uint8_t bool_val = buffer[offset];
                offset++;
                if (strcmp(prop_name, "stereo") == 0) data->metadata.stereo = bool_val;
                else if (strcmp(prop_name, "hasvideo") == 0) data->metadata.has_video = bool_val;
                else if (strcmp(prop_name, "hasaudio") == 0) data->metadata.has_audio = bool_val;
            }
        } else if (value_type == AMF_STRING) {
            char str_value[256] = {0};
            offset = parse_amf_string(buffer, length, offset, str_value, sizeof(str_value));
        } else {
            // 跳过未知类型
            break;
        }
    }

    return offset;
}
