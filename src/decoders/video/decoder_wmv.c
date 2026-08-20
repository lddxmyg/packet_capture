#include "decoders/video/decoder_wmv.h"
#include "memory_stats_helper.h"
#include "language_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 临时覆盖LANG_PRINT宏以简化编译
#undef LANG_PRINT
#define LANG_PRINT(eng_fmt, chi_fmt, ...) printf(eng_fmt, ##__VA_ARGS__)
#undef LANG_PRINT_SIMPLE
#define LANG_PRINT_SIMPLE(eng_str, chi_str) printf("%s", eng_str)

// 内部函数声明
static bool wmv_decoder_init(Decoder* decoder);
static void wmv_decoder_reset(Decoder* decoder);
static size_t wmv_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* wmv_decoder_get_protocol(Decoder* decoder);
static void wmv_decoder_destroy(Decoder* decoder);
static void* wmv_decoder_get_metadata(Decoder* decoder);
static void wmv_decoder_free_metadata(void* metadata);

// ASF解析函数
static bool parse_asf_object_header(WMVDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_header_object(WMVDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_file_properties_object(WMVDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_stream_properties_object(WMVDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_data_object_header(WMVDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_index_object(WMVDecoderData* data, const uint8_t* buffer, size_t length);
static bool extract_video_stream_info(WMVDecoderData* data, const uint8_t* format_data, size_t format_size);
static bool extract_audio_stream_info(WMVDecoderData* data, const uint8_t* format_data, size_t format_size);
static bool process_asf_state_machine(WMVDecoderData* data, const uint8_t* buffer, size_t length, size_t* bytes_consumed);

// 辅助函数
static uint64_t read_u64_le(const uint8_t* data);
static uint32_t read_u32_le(const uint8_t* data);
static uint16_t read_u16_le(const uint8_t* data);
static bool compare_guid(const uint8_t* guid1, const uint8_t* guid2);
static const char* get_wmv_codec_name(const uint8_t* guid);
static const char* get_wma_codec_name(const uint8_t* guid);
static bool expand_buffer(WMVDecoderData* data, size_t needed_capacity, int mem_category);
static bool add_stream(WMVDecoderData* data, int mem_category);
static bool add_codec_info(WMVDecoderData* data, const uint8_t* codec_data, size_t codec_size);
static size_t utf16le_to_ascii(const uint8_t* utf16, size_t byte_len, char* out, size_t out_cap);

// 当前未使用的旧函数声明（保持兼容性）
static bool parse_wmv_header(WMVDecoderData* data, const uint8_t* buffer, size_t length);

// ============================================================================
// 辅助函数实现
// ============================================================================

// 读取小端字节序的64位整数
static uint64_t read_u64_le(const uint8_t* data) {
    return ((uint64_t)data[0]) |
           ((uint64_t)data[1] << 8) |
           ((uint64_t)data[2] << 16) |
           ((uint64_t)data[3] << 24) |
           ((uint64_t)data[4] << 32) |
           ((uint64_t)data[5] << 40) |
           ((uint64_t)data[6] << 48) |
           ((uint64_t)data[7] << 56);
}

// 读取小端字节序的32位整数
static uint32_t read_u32_le(const uint8_t* data) {
    return ((uint32_t)data[0]) |
           ((uint32_t)data[1] << 8) |
           ((uint32_t)data[2] << 16) |
           ((uint32_t)data[3] << 24);
}

// 读取小端字节序的16位整数
static uint16_t read_u16_le(const uint8_t* data) {
    return ((uint16_t)data[0]) |
           ((uint16_t)data[1] << 8);
}

// 比较两个GUID是否相等
static bool compare_guid(const uint8_t* guid1, const uint8_t* guid2) {
    return memcmp(guid1, guid2, 16) == 0;
}

// 根据GUID获取WMV编解码器名称
static const char* get_wmv_codec_name(const uint8_t* guid) {
    static const uint8_t wmv1_guid[16] = WMV_GUID_WMV1;
    static const uint8_t wmv2_guid[16] = WMV_GUID_WMV2;
    static const uint8_t wmv3_guid[16] = WMV_GUID_WMV3;
    static const uint8_t wvc1_guid[16] = WMV_GUID_WVC1;

    if (compare_guid(guid, wmv1_guid)) return "WMV1";
    if (compare_guid(guid, wmv2_guid)) return "WMV2";
    if (compare_guid(guid, wmv3_guid)) return "WMV3";
    if (compare_guid(guid, wvc1_guid)) return "WVC1 (VC-1)";
    return "Unknown WMV Codec";
}

// 根据GUID获取WMA编解码器名称
static const char* get_wma_codec_name(const uint8_t* guid) {
    static const uint8_t wma7_guid[16] = WMA_GUID_WMA7;
    static const uint8_t wma8_guid[16] = WMA_GUID_WMA8;
    static const uint8_t wma9_guid[16] = WMA_GUID_WMA9;
    static const uint8_t audio_stream_guid[16] = ASF_GUID_AUDIO_STREAM;

    if (compare_guid(guid, wma7_guid)) return "WMA7";
    if (compare_guid(guid, wma8_guid)) return "WMA8";
    if (compare_guid(guid, wma9_guid)) return "WMA9";
    if (compare_guid(guid, audio_stream_guid)) return "WMA (Generic)";
    return "Unknown WMA Codec";
}

// 扩展缓冲区容量
static bool expand_buffer(WMVDecoderData* data, size_t needed_capacity, int mem_category) {
    if (needed_capacity <= data->buffer_capacity) {
        return true;
    }

    // 计算新的容量（按1.5倍增长）
    size_t new_capacity = data->buffer_capacity * 3 / 2;
    if (new_capacity < needed_capacity) {
        new_capacity = needed_capacity;
    }

    // 确保最小容量
    if (new_capacity < 4096) {
        new_capacity = 4096;
    }

    uint8_t* new_buffer = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_capacity, mem_category);
    if (!new_buffer) {
        return false;
    }

    data->buffer = new_buffer;
    data->buffer_capacity = new_capacity;
    return true;
}

// 添加新的流条目
static bool add_stream(WMVDecoderData* data, int mem_category) {
    if (data->stream_count >= data->stream_capacity) {
        // 扩展流数组
        size_t new_capacity = data->stream_capacity == 0 ? 4 : data->stream_capacity * 2;
        void* new_streams = DEC_REALLOC_CAT(data->streams, new_capacity * sizeof(*data->streams), mem_category);
        if (!new_streams) {
            return false;
        }

        data->streams = new_streams;
        /* 流数量远小于 UINT32_MAX, 显式窄化避免 MSVC C4267 */
        data->stream_capacity = (uint32_t)new_capacity;

        // 初始化新分配的条目
        for (size_t i = data->stream_count; i < new_capacity; i++) {
            memset(&data->streams[i], 0, sizeof(data->streams[i]));
        }
    }

    // 初始化新流
    memset(&data->streams[data->stream_count], 0, sizeof(data->streams[0]));
    data->stream_count++;
    return true;
}

// 将 UTF-16LE 字符串转换为 ASCII（仅取低字节，适用于 ASCII 范围的名称）
static size_t utf16le_to_ascii(const uint8_t* utf16, size_t byte_len, char* out, size_t out_cap) {
    size_t n = 0;
    for (size_t i = 0; i + 1 < byte_len && n + 1 < out_cap; i += 2) {
        out[n++] = (char)utf16[i];
    }
    out[n] = '\0';
    return n;
}

// 添加编解码器信息
// 每个 Codec List 条目布局: WORD Type + WORD 名称长度(字节) + 名称(UTF-16LE)
//                          + WORD 描述长度 + 描述 + WORD 信息长度 + 信息
// 存储为一个 blob: [uint16 type LE][ASCII 名称][NUL]
static bool add_codec_info(WMVDecoderData* data, const uint8_t* codec_data, size_t codec_size) {
    if (!data || !codec_data || codec_size < 8) return false;

    uint16_t type = read_u16_le(codec_data);
    uint16_t name_len = read_u16_le(codec_data + 2);
    size_t name_start = 4;
    size_t desc_len_pos = name_start + name_len;
    if (desc_len_pos + 2 > codec_size) return false;

    size_t name_bytes = name_len;
    size_t blob_cap = name_bytes / 2 + 3; // type(2) + ASCII + NUL
    uint8_t* blob = (uint8_t*)DEC_MALLOC_CAT(blob_cap, MEM_CATEGORY_WMV_DECODER);
    if (!blob) return false;

    blob[0] = (uint8_t)(type & 0xFF);
    blob[1] = (uint8_t)(type >> 8);
    utf16le_to_ascii(codec_data + name_start, name_bytes, (char*)blob + 2, blob_cap - 2);

    // 追加到编解码器列表
    void* new_list = DEC_REALLOC_CAT(data->codec_list,
                                     (data->codec_count + 1) * sizeof(uint8_t*),
                                     MEM_CATEGORY_WMV_DECODER);
    if (!new_list) {
        DEC_FREE_CAT(blob);
        return false;
    }
    data->codec_list = (uint8_t**)new_list;
    data->codec_list[data->codec_count] = blob;
    data->codec_count++;

    LANG_PRINT("[WMV decoder] Added codec: type=%u, name=\"%s\"\n",
               "[WMV解码器] 添加编解码器: 类型=%u, 名称=\"%s\"\n",
               type, (const char*)blob + 2);

    return true;
}

// 创建WMV解码器
Decoder* wmv_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_WMV_DECODER);
    if (!decoder) {
        return NULL;
    }

    WMVDecoderData* data = (WMVDecoderData*)DEC_MALLOC_CAT(sizeof(WMVDecoderData), MEM_CATEGORY_WMV_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(WMVDecoderData));
    strncpy(data->protocol, "wmv", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';
    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;

    // 初始化状态
    data->state = WMV_STATE_INITIAL;
    data->streams = NULL;
    data->stream_count = 0;
    data->stream_capacity = 0;
    data->codec_list = NULL;
    data->codec_count = 0;
    data->video_stream_index = 0;
    data->audio_stream_index = 0;
    data->has_video = false;
    data->has_audio = false;
    data->parsing_complete = false;
    data->metadata_extracted = false;

    decoder->private_data = data;
    decoder->init = wmv_decoder_init;
    decoder->reset = wmv_decoder_reset;
    decoder->decode = wmv_decoder_decode;
    decoder->get_protocol = wmv_decoder_get_protocol;
    decoder->destroy = wmv_decoder_destroy;
    decoder->get_metadata = wmv_decoder_get_metadata;
    decoder->free_metadata = wmv_decoder_free_metadata;

    decoder->mem_category = MEM_CATEGORY_WMV_DECODER;
    return decoder;
}

// 初始化解码器
static bool wmv_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    WMVDecoderData* data = (WMVDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->objects_parsed = 0;
    data->parse_errors = 0;
    data->parsing_complete = false;
    data->metadata_extracted = false;
    data->state = WMV_STATE_INITIAL;
    data->object_data_received = 0;
    data->object_data_needed = 0;
    return true;
}

// 重置解码器
static void wmv_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    WMVDecoderData* data = (WMVDecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->objects_parsed = 0;
    data->parse_errors = 0;
    data->parsing_complete = false;
    data->metadata_extracted = false;
    data->state = WMV_STATE_INITIAL;
    data->object_data_received = 0;
    data->object_data_needed = 0;

    // 注意：这里不清除流和编解码器信息，因为它们可能在下次解析时重用
    // 如果需要完全重置，可以在destroy中释放这些资源
}

// ============================================================================
// ASF解析函数实现
// ============================================================================

// 解析ASF对象头
static bool parse_asf_object_header(WMVDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < sizeof(ASFObjectHeader)) {
        return false;
    }

    // 读取对象头
    memcpy(&data->current_object, buffer, sizeof(ASFObjectHeader));

    // 验证对象大小（必须至少为头大小）
    if (data->current_object.object_size < sizeof(ASFObjectHeader)) {
        LANG_PRINT("[WMV decoder] Error: Invalid ASF object size %llu\n",
                   "[WMV解码器] 错误：无效的ASF对象大小 %llu\n",
                   (unsigned long long)data->current_object.object_size);
        return false;
    }

    // 计算需要的数据字节数（减去已读取的头）
    data->object_data_needed = data->current_object.object_size - sizeof(ASFObjectHeader);
    data->object_data_received = 0;

    // 确定对象类型
    static const uint8_t header_guid[16] = ASF_GUID_HEADER_OBJECT;
    static const uint8_t data_guid[16] = ASF_GUID_DATA_OBJECT;
    static const uint8_t index_guid[16] = ASF_GUID_INDEX_OBJECT;

    if (compare_guid(data->current_object.guid, header_guid)) {
        data->is_header_object = true;
        data->is_data_object = false;
        data->state = WMV_STATE_HEADER_OBJECT_DATA;
        LANG_PRINT("[WMV decoder] Found Header Object, size: %llu bytes\n",
                   "[WMV解码器] 找到Header Object，大小: %llu 字节\n",
                   (unsigned long long)data->current_object.object_size);
    } else if (compare_guid(data->current_object.guid, data_guid)) {
        data->is_header_object = false;
        data->is_data_object = true;
        data->state = WMV_STATE_DATA_OBJECT_HEADER;
        LANG_PRINT("[WMV decoder] Found Data Object, size: %llu bytes\n",
                   "[WMV解码器] 找到Data Object，大小: %llu 字节\n",
                   (unsigned long long)data->current_object.object_size);
    } else if (compare_guid(data->current_object.guid, index_guid)) {
        data->is_header_object = false;
        data->is_data_object = false;
        data->state = WMV_STATE_INDEX_OBJECT_DATA;
        LANG_PRINT("[WMV decoder] Found Index Object, size: %llu bytes\n",
                   "[WMV解码器] 找到Index Object，大小: %llu 字节\n",
                   (unsigned long long)data->current_object.object_size);
    } else {
        // 未知对象类型，跳过
        LANG_PRINT_SIMPLE("[WMV decoder] Found unknown ASF object, GUID: ",
                          "[WMV解码器] 找到未知ASF对象，GUID: ");
        for (int i = 0; i < 16; i++) {
            LANG_PRINT("%02x ", "%02x ", data->current_object.guid[i]);
        }
        LANG_PRINT_SIMPLE("\n", "\n");
        data->is_header_object = false;
        data->is_data_object = false;
        data->state = WMV_STATE_OBJECT_HEADER; // 跳过此对象，继续下一个
        data->object_data_needed = 0; // 不需要处理数据
    }

    data->objects_parsed++;
    return true;
}

// 解析Header Object数据
static bool parse_header_object(WMVDecoderData* data, const uint8_t* buffer, size_t length) {
    // Header Object包含多个子对象，需要迭代解析
    size_t offset = 0;
    static const uint8_t file_props_guid[16] = ASF_GUID_FILE_PROPERTIES_OBJECT;
    static const uint8_t stream_props_guid[16] = ASF_GUID_STREAM_PROPERTIES_OBJECT;
    static const uint8_t codec_list_guid[16] = ASF_GUID_CODEC_LIST_OBJECT;

    while (offset + sizeof(ASFObjectHeader) <= length) {
        ASFObjectHeader sub_header;
        memcpy(&sub_header, buffer + offset, sizeof(ASFObjectHeader));

        size_t sub_object_size = sub_header.object_size;
        if (sub_object_size < sizeof(ASFObjectHeader) ||
            offset + sub_object_size > length) {
            LANG_PRINT_SIMPLE("[WMV decoder] Error: Invalid sub-object size in Header Object\n",
                              "[WMV解码器] 错误：Header Object中的子对象大小无效\n");
            break;
        }

        // 根据子对象类型调用相应的解析函数
        if (compare_guid(sub_header.guid, file_props_guid)) {
            if (!parse_file_properties_object(data, buffer + offset, sub_object_size)) {
                LANG_PRINT_SIMPLE("[WMV decoder] Error: Failed to parse File Properties Object\n",
                                  "[WMV解码器] 错误：解析File Properties Object失败\n");
                data->parse_errors++;
            }
        } else if (compare_guid(sub_header.guid, stream_props_guid)) {
            if (!parse_stream_properties_object(data, buffer + offset, sub_object_size)) {
                LANG_PRINT_SIMPLE("[WMV decoder] Error: Failed to parse Stream Properties Object\n",
                                  "[WMV解码器] 错误：解析Stream Properties Object失败\n");
                data->parse_errors++;
            }
        } else if (compare_guid(sub_header.guid, codec_list_guid)) {
            // 编解码器列表对象（可选）
            // 布局: 对象头(24) + Reserved GUID(16) + 条目数 DWORD(4) + 条目
            LANG_PRINT_SIMPLE("[WMV decoder] Found Codec List Object\n",
                              "[WMV解码器] 找到Codec List Object\n");
            size_t end = offset + sub_object_size;
            size_t count_pos = offset + sizeof(ASFObjectHeader) + 16;
            if (count_pos + 4 <= end) {
                uint32_t codec_count = read_u32_le(buffer + count_pos);
                size_t entry = count_pos + 4;
                for (uint32_t i = 0; i < codec_count; i++) {
                    // 逐字段读取并做边界检查
                    if (entry + 8 > end) break; // Type + 名称长度 + 至少2字节名称 + 描述长度
                    uint16_t name_len = read_u16_le(buffer + entry + 2);
                    size_t desc_len_pos = entry + 4 + name_len;
                    if (desc_len_pos + 2 > end) break;
                    uint16_t desc_len = read_u16_le(buffer + desc_len_pos);
                    size_t info_len_pos = desc_len_pos + 2 + desc_len;
                    if (info_len_pos + 2 > end) break;
                    uint16_t info_len = read_u16_le(buffer + info_len_pos);
                    size_t info_end = info_len_pos + 2 + info_len;
                    if (info_end > end) break;
                    add_codec_info(data, buffer + entry, info_end - entry);
                    entry = info_end;
                }
                LANG_PRINT("[WMV decoder] Codec List Object parsed: %u codecs\n",
                           "[WMV解码器] Codec List Object 解析完成: %u 个编解码器\n",
                           data->codec_count);
            }
        } else {
            LANG_PRINT_SIMPLE("[WMV decoder] Unknown sub-object type in Header Object\n",
                              "[WMV解码器] Header Object中的未知子对象类型\n");
        }

        offset += sub_object_size;
    }

    // Header Object解析完成
    data->state = WMV_STATE_OBJECT_HEADER;
    return true;
}

// 解析File Properties Object
static bool parse_file_properties_object(WMVDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < sizeof(ASFFilePropertiesObject)) {
        LANG_PRINT_SIMPLE("[WMV decoder] Error: File Properties Object data insufficient\n",
                          "[WMV解码器] 错误：File Properties Object数据不足\n");
        return false;
    }

    // 简化解析：只提取关键字段
    data->file_size = read_u64_le(buffer + offsetof(ASFFilePropertiesObject, file_size));
    data->data_packets = read_u64_le(buffer + offsetof(ASFFilePropertiesObject, data_packets));
    // play_duration是100纳秒间隔，转换为毫秒
    uint64_t play_duration = read_u64_le(buffer + offsetof(ASFFilePropertiesObject, play_duration));
    data->duration_ms = play_duration / 10000; // 100纳秒 -> 毫秒
    data->flags = read_u32_le(buffer + offsetof(ASFFilePropertiesObject, flags));
    data->max_bitrate = read_u32_le(buffer + offsetof(ASFFilePropertiesObject, max_bitrate));
    data->preroll_ms = read_u32_le(buffer + offsetof(ASFFilePropertiesObject, preroll));

    LANG_PRINT("[WMV decoder] File properties: size=%llu bytes, duration=%llu ms, packets=%llu\n",
               "[WMV解码器] 文件属性: 大小=%llu 字节, 时长=%llu 毫秒, 数据包=%llu\n",
               (unsigned long long)data->file_size,
               (unsigned long long)data->duration_ms,
               (unsigned long long)data->data_packets);

    return true;
}

// 解析Stream Properties Object
static bool parse_stream_properties_object(WMVDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < sizeof(ASFStreamPropertiesObject)) {
        LANG_PRINT_SIMPLE("[WMV decoder] Error: Stream Properties Object data insufficient\n",
                          "[WMV解码器] 错误：Stream Properties Object数据不足\n");
        return false;
    }

    // 添加新的流条目
    if (!add_stream(data, MEM_CATEGORY_WMV_DECODER)) {
        LANG_PRINT("[WMV解码器] 错误：无法添加流条目\n", 0);
        return false;
    }

    uint32_t stream_index = data->stream_count - 1;
    ASFStreamPropertiesObject* stream_props = (ASFStreamPropertiesObject*)buffer;

    // 复制流类型GUID
    memcpy(data->streams[stream_index].stream_type,
           stream_props->stream_type, 16);

    // 读取流标志
    data->streams[stream_index].flags = read_u16_le(buffer + offsetof(ASFStreamPropertiesObject, flags));

    // 流编号（从1开始）
    data->streams[stream_index].stream_number = stream_index + 1;

    // 确定流类型
    static const uint8_t video_guid[16] = ASF_GUID_VIDEO_STREAM;
    static const uint8_t audio_guid[16] = ASF_GUID_AUDIO_STREAM;

    // 类型特定数据的位置
    uint32_t type_specific_offset = sizeof(ASFStreamPropertiesObject);
    uint32_t type_specific_size = read_u32_le(buffer + offsetof(ASFStreamPropertiesObject, type_specific_data_size));

    if (type_specific_offset + type_specific_size > length) {
        LANG_PRINT("[WMV解码器] 错误：类型特定数据超出范围\n", 0);
        return false;
    }

    if (compare_guid(stream_props->stream_type, video_guid)) {
        // 视频流
        data->has_video = true;
        if (data->video_stream_index == 0) {
            data->video_stream_index = stream_index + 1; // 1-based索引
        }

        // 提取视频流信息
        if (!extract_video_stream_info(data,
                buffer + type_specific_offset,
                type_specific_size)) {
            LANG_PRINT("[WMV解码器] 错误：提取视频流信息失败\n", 0);
            return false;
        }

        LANG_PRINT("[WMV decoder] Found video stream #%u\n",
                   "[WMV解码器] 找到视频流 #%u\n", stream_index + 1);
    } else if (compare_guid(stream_props->stream_type, audio_guid)) {
        // 音频流
        data->has_audio = true;
        if (data->audio_stream_index == 0) {
            data->audio_stream_index = stream_index + 1; // 1-based索引
        }

        // 提取音频流信息
        if (!extract_audio_stream_info(data,
                buffer + type_specific_offset,
                type_specific_size)) {
            LANG_PRINT("[WMV解码器] 错误：提取音频流信息失败\n", 0);
            return false;
        }

        LANG_PRINT("[WMV decoder] Found audio stream #%u\n",
                   "[WMV解码器] 找到音频流 #%u\n", stream_index + 1);
    } else {
        LANG_PRINT("[WMV decoder] Found unknown stream type #%u\n",
                   "[WMV解码器] 找到未知类型流 #%u\n", stream_index + 1);
    }

    return true;
}

// 提取视频流信息
static bool extract_video_stream_info(WMVDecoderData* data, const uint8_t* format_data, size_t format_size) {
    if (format_size < sizeof(ASFVideoStreamFormatData)) {
        LANG_PRINT("[WMV解码器] 错误：视频格式数据不足\n", 0);
        return false;
    }

    uint32_t stream_index = data->stream_count - 1;

    // 读取视频参数
    data->streams[stream_index].video_width = read_u32_le(format_data + offsetof(ASFVideoStreamFormatData, width));
    data->streams[stream_index].video_height = read_u32_le(format_data + offsetof(ASFVideoStreamFormatData, height));

    // 格式数据大小
    uint32_t format_data_size = read_u32_le(format_data + offsetof(ASFVideoStreamFormatData, format_data_size));

    // 复制编解码器GUID（假设位于格式数据开始处）
    if (format_data_size >= 16) {
        memcpy(data->streams[stream_index].video_codec_guid,
               format_data + sizeof(ASFVideoStreamFormatData), 16);

        // 获取编解码器名称
        const char* codec_name = get_wmv_codec_name(data->streams[stream_index].video_codec_guid);
        strncpy(data->streams[stream_index].video_codec_name,
                codec_name,
                sizeof(data->streams[stream_index].video_codec_name) - 1);
        data->streams[stream_index].video_codec_name[sizeof(data->streams[stream_index].video_codec_name) - 1] = '\0';
    }

    // 估算帧率（需要更多信息，这里使用默认值）
    data->streams[stream_index].frame_rate_num = 30;
    data->streams[stream_index].frame_rate_den = 1;

    LANG_PRINT("[WMV decoder] Video stream info: %ux%u, codec: %s\n",
               "[WMV解码器] 视频流信息: %ux%u, 编解码器: %s\n",
               data->streams[stream_index].video_width,
               data->streams[stream_index].video_height,
               data->streams[stream_index].video_codec_name);

    return true;
}

// 提取音频流信息
static bool extract_audio_stream_info(WMVDecoderData* data, const uint8_t* format_data, size_t format_size) {
    if (format_size < sizeof(ASFAudioStreamFormatData)) {
        LANG_PRINT("[WMV解码器] 错误：音频格式数据不足\n", 0);
        return false;
    }

    uint32_t stream_index = data->stream_count - 1;

    // 读取音频参数
    data->streams[stream_index].audio_sample_rate =
        read_u32_le(format_data + offsetof(ASFAudioStreamFormatData, samples_per_second));
    data->streams[stream_index].audio_channels =
        read_u16_le(format_data + offsetof(ASFAudioStreamFormatData, channels));
    data->streams[stream_index].audio_bits_per_sample =
        read_u16_le(format_data + offsetof(ASFAudioStreamFormatData, bits_per_sample));

    // 编解码器ID（Format Tag）
    uint16_t codec_id = read_u16_le(format_data + offsetof(ASFAudioStreamFormatData, codec_id));

    // 根据 Format Tag 映射到对应的 WMA 编解码器 GUID
    static const uint8_t wma7_guid[16] = WMA_GUID_WMA7; // 0x0160
    static const uint8_t wma8_guid[16] = WMA_GUID_WMA8; // 0x0161
    static const uint8_t wma9_guid[16] = WMA_GUID_WMA9; // 0x0162/0x0163
    const uint8_t* wma_guid = wma9_guid;
    if (codec_id == 0x0160) {
        wma_guid = wma7_guid;
    } else if (codec_id == 0x0161) {
        wma_guid = wma8_guid;
    }
    memcpy(data->streams[stream_index].audio_codec_guid, wma_guid, 16);

    // 获取编解码器名称
    const char* codec_name = get_wma_codec_name(data->streams[stream_index].audio_codec_guid);
    strncpy(data->streams[stream_index].audio_codec_name,
            codec_name,
            sizeof(data->streams[stream_index].audio_codec_name) - 1);
    data->streams[stream_index].audio_codec_name[sizeof(data->streams[stream_index].audio_codec_name) - 1] = '\0';

    LANG_PRINT("[WMV decoder] Audio stream info: %u Hz, %u channels, %u bits, codec: %s\n",
               "[WMV解码器] 音频流信息: %u Hz, %u 声道, %u 位, 编解码器: %s\n",
               data->streams[stream_index].audio_sample_rate,
               data->streams[stream_index].audio_channels,
               data->streams[stream_index].audio_bits_per_sample,
               data->streams[stream_index].audio_codec_name);

    return true;
}

// 解析Data Object头
static bool parse_data_object_header(WMVDecoderData* data, const uint8_t* buffer, size_t length) {
    // Data Object头在ASF对象头之后有额外字段
    // 简化处理：跳过Data Object数据
    data->state = WMV_STATE_DATA_OBJECT_DATA;

    // 数据对象通常很大，我们不需要解析其内容，只需要知道它的存在
    LANG_PRINT("[WMV解码器] 进入Data Object数据解析状态\n", 0);

    return true;
}

// 解析Index Object
static bool parse_index_object(WMVDecoderData* data, const uint8_t* buffer, size_t length) {
    // Index Object包含索引信息，用于快速定位
    // 简化处理：跳过索引数据
    LANG_PRINT("[WMV decoder] Skipping Index Object data (%zu bytes)\n",
               "[WMV解码器] 跳过Index Object数据 (%zu 字节)\n", length);
    return true;
}

// ASF状态机处理
static bool process_asf_state_machine(WMVDecoderData* data, const uint8_t* buffer, size_t length, size_t* bytes_consumed) {
    size_t consumed = 0;
    bool continue_processing = true;

    while (consumed < length && continue_processing) {
        size_t remaining = length - consumed;

        switch (data->state) {
            case WMV_STATE_INITIAL:
                // 初始状态：开始解析第一个对象头
                data->state = WMV_STATE_OBJECT_HEADER;
                LANG_PRINT("[WMV解码器] 进入对象头解析状态\n", 0);
                break;

            case WMV_STATE_OBJECT_HEADER:
                // 解析ASF对象头
                if (remaining >= sizeof(ASFObjectHeader)) {
                    if (!parse_asf_object_header(data, buffer + consumed, sizeof(ASFObjectHeader))) {
                        LANG_PRINT("[WMV解码器] 错误：解析ASF对象头失败\n", 0);
                        data->parse_errors++;
                        return false;
                    }
                    consumed += sizeof(ASFObjectHeader);
                } else {
                    // 数据不足，等待更多数据
                    continue_processing = false;
                }
                break;

            case WMV_STATE_HEADER_OBJECT_DATA:
                // 解析Header Object数据
                if (remaining >= data->object_data_needed) {
                    if (!parse_header_object(data, buffer + consumed, data->object_data_needed)) {
                        LANG_PRINT("[WMV解码器] 错误：解析Header Object数据失败\n", 0);
                        data->parse_errors++;
                        return false;
                    }
                    consumed += data->object_data_needed;
                    data->object_data_received = 0;
                    data->object_data_needed = 0;
                    data->state = WMV_STATE_OBJECT_HEADER; // 返回对象头状态
                } else {
                    // 数据不足，等待更多数据
                    continue_processing = false;
                }
                break;

            case WMV_STATE_DATA_OBJECT_HEADER:
                // 解析Data Object头（简化处理）
                if (remaining >= 8) { // 最小需要一些数据
                    if (!parse_data_object_header(data, buffer + consumed, 8)) {
                        LANG_PRINT("[WMV解码器] 错误：解析Data Object头失败\n", 0);
                        data->parse_errors++;
                        return false;
                    }
                    consumed += 8;
                    data->object_data_needed -= 8;
                } else {
                    // 数据不足，等待更多数据
                    continue_processing = false;
                }
                break;

            case WMV_STATE_DATA_OBJECT_DATA:
                // 跳过Data Object数据
                if (remaining >= data->object_data_needed) {
                    LANG_PRINT("[WMV decoder] Skipping Data Object data (%llu bytes)\n",
                               "[WMV解码器] 跳过Data Object数据 (%llu 字节)\n",
                               (unsigned long long)data->object_data_needed);
                    consumed += data->object_data_needed;
                    data->object_data_received = 0;
                    data->object_data_needed = 0;
                    data->state = WMV_STATE_OBJECT_HEADER; // 返回对象头状态
                } else {
                    // 数据不足，等待更多数据
                    continue_processing = false;
                }
                break;

            case WMV_STATE_INDEX_OBJECT_DATA:
                // 解析Index Object数据
                if (remaining >= data->object_data_needed) {
                    if (!parse_index_object(data, buffer + consumed, data->object_data_needed)) {
                        LANG_PRINT("[WMV解码器] 错误：解析Index Object数据失败\n", 0);
                        data->parse_errors++;
                        return false;
                    }
                    consumed += data->object_data_needed;
                    data->object_data_received = 0;
                    data->object_data_needed = 0;
                    data->state = WMV_STATE_OBJECT_HEADER; // 返回对象头状态
                } else {
                    // 数据不足，等待更多数据
                    continue_processing = false;
                }
                break;

            case WMV_STATE_COMPLETE:
                // 解析完成
                data->parsing_complete = true;
                continue_processing = false;
                break;

            default:
                LANG_PRINT("[WMV decoder] Error: Unknown state %d\n",
                           "[WMV解码器] 错误：未知状态 %d\n", data->state);
                return false;
        }
    }

    *bytes_consumed = consumed;
    return true;
}

// ============================================================================
// 旧函数（保持兼容性）
// ============================================================================

// 解析WMV视频格式头
static bool parse_wmv_header(WMVDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 4) return false;

    // TODO: 实现具体的WMV视频格式头解析
    printf("[WMV解码器] 解析WMV视频格式头，数据长度: %zu\n", length);

    // 示例：检查魔数
    // if (memcmp(buffer, "wmv_signature", 4) != 0) {
    //     return false;
    // }

    return true;
}

// WMV解码函数
static size_t wmv_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) {
        return 0;
    }

    WMVDecoderData* wmv_data = (WMVDecoderData*)decoder->private_data;

    // 更新统计
    wmv_data->total_bytes += length;

    // 将新数据追加到内部缓冲区
    if (!expand_buffer(wmv_data, wmv_data->buffer_size + length, decoder->mem_category)) {
        return 0;
    }
    memcpy(wmv_data->buffer + wmv_data->buffer_size, data, length);
    wmv_data->buffer_size += length;

    // 处理缓冲区中的ASF数据
    size_t bytes_consumed = 0;
    if (!process_asf_state_machine(wmv_data, wmv_data->buffer, wmv_data->buffer_size, &bytes_consumed)) {
        LANG_PRINT_SIMPLE("[WMV decoder] Error: ASF state machine processing failed\n",
                          "[WMV解码器] 错误：ASF状态机处理失败\n");
        wmv_data->parse_errors++;
        return 0;
    }

    // 移除已消费的数据
    if (bytes_consumed > 0) {
        size_t remaining = wmv_data->buffer_size - bytes_consumed;
        if (remaining > 0) {
            memmove(wmv_data->buffer, wmv_data->buffer + bytes_consumed, remaining);
        }
        wmv_data->buffer_size = remaining;
    }

    // 如果解析完成或到达文件末尾，标记为完成
    if (is_final || wmv_data->parsing_complete) {
        wmv_data->parsing_complete = true;
        LANG_PRINT("[WMV decoder] Parsing complete, processed %zu bytes, parsed %u objects\n",
                   "[WMV解码器] 解析完成，已处理 %zu 字节，解析 %u 个对象\n",
                   wmv_data->total_bytes, wmv_data->objects_parsed);
    }

    // 对于WMV解码器，我们主要关注元数据提取，而不是实际解码输出
    // 因此输出缓冲区可以保持为空或返回一些状态信息
    size_t output_size = 0;

    // 如果调用者提供了输出缓冲区，可以返回一些信息
    if (output_buffer && output_capacity > 0) {
        // 返回简单的状态信息（可选）
        if (output_capacity >= 4) {
            // 前4个字节：已解析的对象数量
            output_buffer[0] = (wmv_data->objects_parsed >> 24) & 0xFF;
            output_buffer[1] = (wmv_data->objects_parsed >> 16) & 0xFF;
            output_buffer[2] = (wmv_data->objects_parsed >> 8) & 0xFF;
            output_buffer[3] = wmv_data->objects_parsed & 0xFF;
            output_size = 4;
        }
    }

    // 在流式处理中，如果没有更多数据且解析未完成，返回0表示需要更多数据
    if (!is_final && !wmv_data->parsing_complete) {
        return 0;
    }

    return output_size;
}

// 获取协议名称
static const char* wmv_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    WMVDecoderData* data = (WMVDecoderData*)decoder->private_data;
    return data->protocol;
}

// 获取元数据
static void* wmv_decoder_get_metadata(Decoder* decoder) {
    if (!decoder || !decoder->private_data) {
        return NULL;
    }

    WMVDecoderData* data = (WMVDecoderData*)decoder->private_data;

    // 检查是否已经提取过元数据
    if (data->metadata_extracted) {
        // 返回缓存的元数据（如果需要）
        // 目前每次调用都创建新的
    }

    // 分配元数据结构
    DecoderMetadata* metadata = (DecoderMetadata*)DEC_MALLOC(decoder, sizeof(DecoderMetadata));
    if (!metadata) {
        return NULL;
    }

    memset(metadata, 0, sizeof(DecoderMetadata));

    // 设置基本信息
    metadata->format_name = "WMV (ASF)";
    metadata->mime_type = "video/x-ms-wmv";

    // 设置视频参数（如果有视频流）
    if (data->has_video && data->video_stream_index > 0) {
        uint32_t stream_idx = data->video_stream_index - 1; // 转换为0-based索引
        if (stream_idx < data->stream_count) {
            metadata->has_video = true;
            metadata->video_width = data->streams[stream_idx].video_width;
            metadata->video_height = data->streams[stream_idx].video_height;
            metadata->frame_rate_num = data->streams[stream_idx].frame_rate_num;
            metadata->frame_rate_den = data->streams[stream_idx].frame_rate_den;
            metadata->video_stream_index = data->video_stream_index;

            // 设置编解码器名称
            if (strlen(data->streams[stream_idx].video_codec_name) > 0) {
                metadata->codec_name = data->streams[stream_idx].video_codec_name;
            } else {
                metadata->codec_name = "WMV";
            }
        }
    }

    // 设置音频参数（如果有音频流）
    if (data->has_audio && data->audio_stream_index > 0) {
        uint32_t stream_idx = data->audio_stream_index - 1; // 转换为0-based索引
        if (stream_idx < data->stream_count) {
            metadata->has_audio = true;
            metadata->audio_sample_rate = data->streams[stream_idx].audio_sample_rate;
            metadata->audio_channels = data->streams[stream_idx].audio_channels;
            metadata->audio_bits_per_sample = data->streams[stream_idx].audio_bits_per_sample;
            metadata->audio_stream_index = data->audio_stream_index;

            // 如果还没有设置编解码器名称，使用音频编解码器
            if (!metadata->codec_name || strlen(metadata->codec_name) == 0) {
                if (strlen(data->streams[stream_idx].audio_codec_name) > 0) {
                    metadata->codec_name = data->streams[stream_idx].audio_codec_name;
                } else {
                    metadata->codec_name = "WMA";
                }
            }
        }
    }

    // 设置容器参数
    metadata->duration_ms = data->duration_ms;
    metadata->file_size = data->file_size;
    metadata->stream_count = data->stream_count;
    metadata->parse_errors = data->parse_errors;
    metadata->is_complete = data->parsing_complete;

    // 计算比特率（如果可能）
    if (data->duration_ms > 0 && data->file_size > 0) {
        uint64_t bitrate = (data->file_size * 8 * 1000) / data->duration_ms;
        if (metadata->has_video) {
            metadata->video_bitrate = (uint32_t)bitrate; // 简化：总比特率作为视频比特率
        }
        if (metadata->has_audio) {
            metadata->audio_bitrate = (uint32_t)(bitrate / 2); // 简化：假设音频占一半
        }
    }

    // 设置最大比特率
    if (data->max_bitrate > 0) {
        if (metadata->has_video && !metadata->video_bitrate) {
            metadata->video_bitrate = data->max_bitrate;
        }
    }

    data->metadata_extracted = true;

    return metadata;
}

// 释放元数据
static void wmv_decoder_free_metadata(void* metadata) {
    if (!metadata) {
        return;
    }

    DecoderMetadata* meta = (DecoderMetadata*)metadata;

    // 注意：codec_name和format_name等字符串指针指向静态字符串或
    // WMVDecoderData内部的字符串，不需要释放

    DEC_FREE_CAT(meta);
}

// 销毁解码器
static void wmv_decoder_destroy(Decoder* decoder) {
    if (!decoder) {
        return;
    }

    if (decoder->private_data) {
        WMVDecoderData* data = (WMVDecoderData*)decoder->private_data;

        // 释放流数组
        if (data->streams) {
            // 释放每个流的格式数据
            for (uint32_t i = 0; i < data->stream_count; i++) {
                if (data->streams[i].format_data) {
                    DEC_FREE(decoder, data->streams[i].format_data);
                }
            }
            DEC_FREE(decoder, data->streams);
        }

        // 释放编解码器列表
        if (data->codec_list) {
            for (uint32_t i = 0; i < data->codec_count; i++) {
                if (data->codec_list[i]) {
                    DEC_FREE(decoder, data->codec_list[i]);
                }
            }
            DEC_FREE(decoder, data->codec_list);
        }

        // 释放缓冲区
        DEC_FREE(decoder, data->buffer);

        // 释放私有数据结构
        DEC_FREE(decoder, data);
    }

    DEC_FREE(decoder, decoder);
}
