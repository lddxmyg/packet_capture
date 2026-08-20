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
static void* mkv_decoder_get_metadata(Decoder* decoder);
static void mkv_decoder_free_metadata(void* metadata);

// EBML VINT / 元素头辅助
static size_t vint_length(uint8_t first_byte);
static uint64_t read_ebml_id(const uint8_t* data, size_t* length);
static uint64_t read_ebml_size(const uint8_t* data, size_t* length, bool* unknown);
static int parse_ebml_element_header(MKVDecoderData* data, const uint8_t* buffer,
                                     size_t length, size_t* header_len);
static bool is_container_element(uint64_t id);

// 通用值/字符串读取
static uint64_t read_uint(const uint8_t* p, size_t len);
static double read_float(const uint8_t* p, size_t len);
static void copy_str(char* dst, size_t dst_size, const uint8_t* src, size_t len);

// 解析辅助
static void mkv_consume(MKVDecoderData* data, size_t n);
static bool track_ensure_capacity(MKVDecoderData* data);
static TrackEntry* cur_track(MKVDecoderData* data);
static void handle_leaf(MKVDecoderData* data, uint64_t id, const uint8_t* body, size_t len);
static void update_metadata_from_tracks(MKVDecoderData* data);
static void expand_buffer(MKVDecoderData* data, size_t needed_size, int mem_category);

// 创建MKV解码器
Decoder* mkv_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_MKV_DECODER);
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
    data->depth = 0;
    data->skip_remaining = 0;
    data->parsing_complete = false;
    data->parse_errors = 0;
    data->segment_info.timecode_scale = 1000000; // 默认 1ms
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
    decoder->get_metadata = mkv_decoder_get_metadata;
    decoder->free_metadata = mkv_decoder_free_metadata;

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
    data->depth = 0;
    data->skip_remaining = 0;
    data->parsing_complete = false;
    data->parse_errors = 0;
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
    memset(data->containers, 0, sizeof(data->containers));
    data->segment_info.timecode_scale = 1000000; // 默认 1ms

    return true;
}

// 重置解码器
static void mkv_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    MKVDecoderData* data = (MKVDecoderData*)decoder->private_data;

    // 不清除动态分配的内存，只重置状态
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->depth = 0;
    data->skip_remaining = 0;
    data->parsing_complete = false;
    data->parse_errors = 0;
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
    data->track_count = 0;
    data->cluster_count = 0;
    data->cue_count = 0;

    memset(&data->current_element, 0, sizeof(data->current_element));
    memset(data->containers, 0, sizeof(data->containers));
    memset(&data->ebml_header, 0, sizeof(data->ebml_header));
    memset(&data->segment_info, 0, sizeof(data->segment_info));
    data->segment_info.timecode_scale = 1000000;
}

// MKV解码函数 (流式: 追加缓冲区 + 偏移量 + 嵌套容器栈)
static size_t mkv_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    (void)output_buffer;
    (void)output_capacity;
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    MKVDecoderData* mkv_data = (MKVDecoderData*)decoder->private_data;
    mkv_data->total_bytes += length;

    // 追加到输入缓冲区
    expand_buffer(mkv_data, mkv_data->buffer_size + length, decoder->mem_category);
    if (!mkv_data->buffer) return 0;
    memcpy(mkv_data->buffer + mkv_data->buffer_size, data, length);
    mkv_data->buffer_size += length;

    size_t offset = 0;
    while (offset < mkv_data->buffer_size) {
        size_t avail = mkv_data->buffer_size - offset;
        const uint8_t* p = mkv_data->buffer + offset;

        // 正在跳过某元素的体 (未知元素 / Cluster 等大块数据)
        if (mkv_data->skip_remaining > 0) {
            size_t take = avail;
            if (take > mkv_data->skip_remaining) take = (size_t)mkv_data->skip_remaining;
            if (mkv_data->depth > 0 && !mkv_data->containers[mkv_data->depth - 1].size_unknown) {
                uint64_t top = mkv_data->containers[mkv_data->depth - 1].remaining;
                if ((uint64_t)take > top) take = (size_t)top;
            }
            mkv_consume(mkv_data, take);
            offset += take;
            if (mkv_data->skip_remaining != UINT64_MAX) {
                mkv_data->skip_remaining -= take;
            }
            // 未知大小: 一直跳, 直到所在容器耗尽或流结束
            if (mkv_data->skip_remaining == UINT64_MAX &&
                (mkv_data->depth == 0 || mkv_data->containers[mkv_data->depth - 1].remaining == 0)) {
                mkv_data->skip_remaining = 0;
            }
            if (mkv_data->skip_remaining > 0) break; // 需要更多字节
            continue;
        }

        // 解析元素头 (ID + Size)
        size_t hdr_len = 0;
        int hr = parse_ebml_element_header(mkv_data, p, avail, &hdr_len);
        if (hr < 0) { mkv_data->parse_errors++; break; } // 无效 VINT
        if (hr == 0) break;                               // 需要更多字节

        uint64_t id = mkv_data->current_element.id;
        uint64_t esize = mkv_data->current_element.size;

        // 元素不得超过所在容器边界
        if (mkv_data->depth > 0 && !mkv_data->containers[mkv_data->depth - 1].size_unknown) {
            uint64_t top = mkv_data->containers[mkv_data->depth - 1].remaining;
            uint64_t need = (uint64_t)hdr_len +
                            (mkv_data->current_element.size_unknown ? 0 : esize);
            if (need > top) { mkv_data->parse_errors++; break; }
        }

        // 容器元素: 压栈后继续解析其子元素
        if (is_container_element(id)) {
            if (id == EBML_ID_TRACK_ENTRY) {
                if (!track_ensure_capacity(mkv_data)) { mkv_data->parse_errors++; break; }
                mkv_data->track_count++; // 开启新轨道
                mkv_data->tracks[mkv_data->track_count - 1].track_number = mkv_data->track_count;
            }
            if (mkv_data->depth >= MKV_MAX_CONTAINER_DEPTH) { mkv_data->parse_errors++; break; }

            mkv_consume(mkv_data, hdr_len);
            offset += hdr_len;

            mkv_data->containers[mkv_data->depth].id = id;
            mkv_data->containers[mkv_data->depth].size_unknown =
                mkv_data->current_element.size_unknown;
            mkv_data->containers[mkv_data->depth].remaining =
                mkv_data->current_element.size_unknown ? UINT64_MAX : esize;
            mkv_data->depth++;
            mkv_data->element_count++;
            continue;
        }

        // 关心的叶子元素: 需要完整的体已在缓冲区
        if (esize <= MKV_MAX_LEAF_SIZE &&
            (!mkv_data->current_element.size_unknown) &&
            avail >= hdr_len + (size_t)esize) {
            handle_leaf(mkv_data, id, p + hdr_len, (size_t)esize);
            mkv_consume(mkv_data, hdr_len + (size_t)esize);
            offset += hdr_len + (size_t)esize;
            mkv_data->element_count++;
            continue;
        }

        // 未知/不关心的元素: 跳过其体
        mkv_consume(mkv_data, hdr_len);
        offset += hdr_len;
        mkv_data->skip_remaining = mkv_data->current_element.size_unknown
                                       ? UINT64_MAX
                                       : esize;
        mkv_data->element_count++;
        if (mkv_data->skip_remaining > 0) break; // 需要更多字节
    }

    // 压缩缓冲区: 丢弃已消费的字节
    if (offset > 0) {
        size_t remain = mkv_data->buffer_size - offset;
        if (remain > 0) memmove(mkv_data->buffer, mkv_data->buffer + offset, remain);
        mkv_data->buffer_size = remain;
    }

    if (is_final) {
        mkv_data->parsing_complete = true;
        mkv_data->skip_remaining = 0;
        mkv_data->depth = 0;
    }

    // 从轨道刷新全局元数据
    if (mkv_data->track_count > 0) update_metadata_from_tracks(mkv_data);

    return 0; // 元数据解码器, 不产生数据输出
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

// 获取MKV元数据
static void* mkv_decoder_get_metadata(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    MKVDecoderData* data = (MKVDecoderData*)decoder->private_data;

    DecoderMetadata* meta = (DecoderMetadata*)DEC_MALLOC(decoder, sizeof(DecoderMetadata));
    if (!meta) return NULL;
    memset(meta, 0, sizeof(DecoderMetadata));

    meta->format_name = "Matroska";
    meta->mime_type = "video/x-matroska";
    meta->stream_count = data->track_count;
    meta->parse_errors = data->parse_errors;
    meta->is_complete = data->parsing_complete;
    meta->file_size = data->total_bytes;

    if (data->segment_info.duration > 0.0) {
        meta->duration_ms = (uint64_t)(data->segment_info.duration * 1000.0);
    }

    if (data->video_track_index != 0xFFFFFFFF && data->tracks) {
        TrackEntry* t = &data->tracks[data->video_track_index];
        meta->has_video = true;
        meta->video_width = data->video_width;
        meta->video_height = data->video_height;
        meta->frame_rate_num = data->video_frame_rate_num;
        meta->frame_rate_den = data->video_frame_rate_den;
        meta->video_stream_index = data->video_track_index;
        if (t->codec_id[0]) meta->codec_name = t->codec_id;
    }

    if (data->audio_track_index != 0xFFFFFFFF && data->tracks) {
        TrackEntry* t = &data->tracks[data->audio_track_index];
        meta->has_audio = true;
        meta->audio_sample_rate = data->audio_sample_rate;
        meta->audio_channels = (uint16_t)data->audio_channels;
        meta->audio_bits_per_sample = (uint16_t)data->audio_bit_depth;
        meta->audio_stream_index = data->audio_track_index;
        if (!meta->codec_name && t->codec_id[0]) meta->codec_name = t->codec_id;
    }

    if (!meta->has_video && !meta->has_audio && meta->stream_count == 0) {
        meta->is_complete = data->parsing_complete;
    }

    return meta;
}

// 释放MKV元数据
static void mkv_decoder_free_metadata(void* metadata) {
    if (!metadata) return;
    DEC_FREE_CAT(metadata);
}

// ============================================================================
// EBML 解析辅助实现
// ============================================================================

// VINT 长度: 首个字节中第一个置位的位置 (1..8), 0 表示无效
static size_t vint_length(uint8_t first_byte) {
    size_t len = 1;
    uint8_t mask = 0x80;
    while ((first_byte & mask) == 0) {
        mask >>= 1;
        len++;
        if (mask == 0) return 0; // 前 8 位全为 0
    }
    return len;
}

// 读取元素 ID (保留标记位)
static uint64_t read_ebml_id(const uint8_t* data, size_t* length) {
    if (!data || !length) return 0;
    size_t len = vint_length(data[0]);
    if (len == 0) { *length = 0; return 0; }
    uint64_t id = 0;
    for (size_t i = 0; i < len; i++) id = (id << 8) | data[i];
    *length = len;
    return id;
}

// 读取元素大小 (剥离标记位); 全1表示未知, 通过 *unknown 返回
static uint64_t read_ebml_size(const uint8_t* data, size_t* length, bool* unknown) {
    if (!data || !length) return 0;
    size_t len = vint_length(data[0]);
    if (len == 0) { *length = 0; return 0; }
    uint8_t mask = 0x80;
    uint8_t first = data[0];
    while ((first & mask) == 0) mask >>= 1;
    uint64_t size = first & (mask - 1);
    for (size_t i = 1; i < len; i++) size = (size << 8) | data[i];
    if (unknown) *unknown = (size == ((1ULL << (len * 7)) - 1));
    *length = len;
    return size;
}

// 增量解析元素头; 返回 1=完成, 0=需要更多字节, -1=无效
static int parse_ebml_element_header(MKVDecoderData* data, const uint8_t* buffer,
                                     size_t length, size_t* header_len) {
    if (length < 1) return 0;
    size_t id_len = vint_length(buffer[0]);
    if (id_len == 0 || id_len > 4) return -1;
    if (length < id_len) return 0;         // 需要更多 ID 字节
    if (length < id_len + 1) return 0;     // 需要 size 的首字节
    size_t size_len = vint_length(buffer[id_len]);
    if (size_len == 0 || size_len > 8) return -1;
    if (length < id_len + size_len) return 0; // 需要更多 size 字节

    size_t il = id_len;
    uint64_t id = read_ebml_id(buffer, &il);
    bool unknown = false;
    size_t sl = size_len;
    uint64_t size = read_ebml_size(buffer + id_len, &sl, &unknown);

    data->current_element.id = id;
    data->current_element.size = size;
    data->current_element.size_unknown = unknown;
    data->current_element.id_length = id_len;
    data->current_element.size_length = size_len;
    memcpy(data->current_element.id_bytes, buffer, id_len);
    memcpy(data->current_element.size_bytes, buffer + id_len, size_len);

    if (header_len) *header_len = id_len + size_len;
    return 1;
}

// 是否为需要遍历的容器元素
static bool is_container_element(uint64_t id) {
    switch (id) {
        case EBML_ID_EBML:
        case EBML_ID_SEGMENT:
        case EBML_ID_INFO:
        case EBML_ID_TRACKS:
        case EBML_ID_TRACK_ENTRY:
        case EBML_ID_VIDEO:
        case EBML_ID_AUDIO:
            return true;
        default:
            return false;
    }
}

// 消费 n 字节: 递减所有打开的容器帧剩余字节, 耗尽则弹出
static void mkv_consume(MKVDecoderData* data, size_t n) {
    for (int i = 0; i < data->depth; i++) {
        if (data->containers[i].size_unknown) continue;
        if (data->containers[i].remaining > n) data->containers[i].remaining -= n;
        else data->containers[i].remaining = 0;
    }
    while (data->depth > 0 && data->containers[data->depth - 1].remaining == 0) {
        data->depth--;
        data->containers[data->depth].id = 0;
        data->containers[data->depth].remaining = 0;
        data->containers[data->depth].size_unknown = false;
    }
}

// 通用: 大端无符号整数
static uint64_t read_uint(const uint8_t* p, size_t len) {
    if (!p || len == 0 || len > 8) return 0;
    uint64_t v = 0;
    for (size_t i = 0; i < len; i++) v = (v << 8) | p[i];
    return v;
}

// 通用: EBML 大端浮点 (float 或 double)
static double read_float(const uint8_t* p, size_t len) {
    if (!p || (len != 4 && len != 8)) return 0.0;
    if (len == 4) {
        uint32_t bits = (uint32_t)read_uint(p, 4);
        float f;
        memcpy(&f, &bits, sizeof(f));
        return (double)f;
    }
    uint64_t bits = read_uint(p, 8);
    double d;
    memcpy(&d, &bits, sizeof(d));
    return d;
}

// 通用: 复制字符串并保证 NUL 结尾
static void copy_str(char* dst, size_t dst_size, const uint8_t* src, size_t len) {
    if (!dst || dst_size == 0) return;
    size_t n = len < dst_size - 1 ? len : dst_size - 1;
    if (n > 0) memcpy(dst, src, n);
    dst[n] = '\0';
}

// 轨道数组扩容
static bool track_ensure_capacity(MKVDecoderData* data) {
    if (data->track_capacity >= data->track_count + 1) return true;
    if (data->track_count >= MKV_MAX_TRACKS) return false;

    size_t new_cap = data->track_capacity ? data->track_capacity * 2 : 4;
    if (new_cap > MKV_MAX_TRACKS) new_cap = MKV_MAX_TRACKS;

    TrackEntry* nt = (TrackEntry*)DEC_REALLOC_CAT(
        data->tracks, new_cap * sizeof(TrackEntry), MEM_CATEGORY_MKV_DECODER);
    if (!nt) return false;
    data->tracks = nt;
    data->track_capacity = new_cap;
    return true;
}

// 当前轨道 (最近的 TrackEntry)
static TrackEntry* cur_track(MKVDecoderData* data) {
    if (data->track_count == 0 || !data->tracks) return NULL;
    return &data->tracks[data->track_count - 1];
}

// 处理关心的叶子元素
static void handle_leaf(MKVDecoderData* data, uint64_t id, const uint8_t* body, size_t len) {
    switch (id) {
        // ---- EBML 头 ----
        case EBML_ID_EBML_VERSION: data->ebml_header.ebml_version = read_uint(body, len); break;
        case EBML_ID_EBML_READ_VERSION: data->ebml_header.ebml_read_version = read_uint(body, len); break;
        case EBML_ID_EBML_MAX_ID_LENGTH: data->ebml_header.ebml_max_id_length = read_uint(body, len); break;
        case EBML_ID_EBML_MAX_SIZE_LENGTH: data->ebml_header.ebml_max_size_length = read_uint(body, len); break;
        case EBML_ID_DOC_TYPE: copy_str(data->ebml_header.doc_type, sizeof(data->ebml_header.doc_type), body, len); break;
        case EBML_ID_DOC_TYPE_VERSION: data->ebml_header.doc_type_version = read_uint(body, len); break;
        case EBML_ID_DOC_TYPE_READ_VERSION: data->ebml_header.doc_type_read_version = read_uint(body, len); break;

        // ---- Segment Info ----
        case EBML_ID_TIMECODE_SCALE: data->segment_info.timecode_scale = read_uint(body, len); break;
        case EBML_ID_DURATION: data->segment_info.duration = read_float(body, len); break;
        case EBML_ID_TITLE: copy_str(data->segment_info.title, sizeof(data->segment_info.title), body, len); break;
        case EBML_ID_MUXING_APP: copy_str(data->segment_info.muxing_app, sizeof(data->segment_info.muxing_app), body, len); break;
        case EBML_ID_WRITING_APP: copy_str(data->segment_info.writing_app, sizeof(data->segment_info.writing_app), body, len); break;

        // ---- TrackEntry 叶子 ----
        case EBML_ID_TRACK_NUMBER: if (cur_track(data)) cur_track(data)->track_number = read_uint(body, len); break;
        case EBML_ID_TRACK_UID:    if (cur_track(data)) cur_track(data)->track_uid = read_uint(body, len); break;
        case EBML_ID_TRACK_TYPE:   if (cur_track(data)) cur_track(data)->track_type = read_uint(body, len); break;
        case EBML_ID_CODEC_ID:     if (cur_track(data)) copy_str(cur_track(data)->codec_id, sizeof(cur_track(data)->codec_id), body, len); break;
        case EBML_ID_NAME:         if (cur_track(data)) copy_str(cur_track(data)->name, sizeof(cur_track(data)->name), body, len); break;
        case EBML_ID_LANGUAGE:     if (cur_track(data)) copy_str(cur_track(data)->language, sizeof(cur_track(data)->language), body, len); break;

        // ---- Video 叶子 ----
        case EBML_ID_PIXEL_WIDTH:  if (cur_track(data)) cur_track(data)->video_width = read_uint(body, len); break;
        case EBML_ID_PIXEL_HEIGHT: if (cur_track(data)) cur_track(data)->video_height = read_uint(body, len); break;
        case EBML_ID_DISPLAY_WIDTH: if (cur_track(data)) cur_track(data)->video_display_width = read_uint(body, len); break;
        case EBML_ID_DISPLAY_HEIGHT: if (cur_track(data)) cur_track(data)->video_display_height = read_uint(body, len); break;
        case EBML_ID_FRAME_RATE:   if (cur_track(data)) cur_track(data)->video_frame_rate = (uint64_t)(read_float(body, len) * 1000.0); break;
        case EBML_ID_STEREO_MODE:  if (cur_track(data)) cur_track(data)->video_stereo_mode = read_uint(body, len); break;

        // ---- Audio 叶子 ----
        case EBML_ID_CHANNELS:     if (cur_track(data)) cur_track(data)->audio_channels = read_uint(body, len); break;
        case EBML_ID_BIT_DEPTH:    if (cur_track(data)) cur_track(data)->audio_bit_depth = read_uint(body, len); break;
        case EBML_ID_SAMPLING_FREQUENCY: if (cur_track(data)) cur_track(data)->audio_sampling_frequency = (uint64_t)read_float(body, len); break;
        case EBML_ID_OUTPUT_SAMPLING_FREQ: if (cur_track(data)) cur_track(data)->audio_output_sampling_frequency = (uint64_t)read_float(body, len); break;

        default:
            break;
    }
}

// 从轨道数组刷新全局元数据
static void update_metadata_from_tracks(MKVDecoderData* data) {
    for (uint32_t i = 0; i < data->track_count; i++) {
        TrackEntry* track = &data->tracks[i];
        if (track->track_type == MKV_TRACK_TYPE_VIDEO && data->video_track_index == 0xFFFFFFFF) {
            data->video_track_index = i;
            data->video_width = (uint32_t)track->video_width;
            data->video_height = (uint32_t)track->video_height;
            if (track->video_frame_rate > 0) {
                data->video_frame_rate_num = (uint32_t)track->video_frame_rate;
                data->video_frame_rate_den = 1000;
            }
        } else if (track->track_type == MKV_TRACK_TYPE_AUDIO && data->audio_track_index == 0xFFFFFFFF) {
            data->audio_track_index = i;
            data->audio_channels = (uint32_t)track->audio_channels;
            data->audio_sample_rate = (uint32_t)track->audio_sampling_frequency;
            data->audio_bit_depth = (uint32_t)track->audio_bit_depth;
        }
    }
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
