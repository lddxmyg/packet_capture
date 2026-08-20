#include "decoders/image/decoder_jpeg.h"
#include "memory_stats_helper.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool jpeg_decoder_init(Decoder* decoder);
static void jpeg_decoder_reset(Decoder* decoder);
static size_t jpeg_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* jpeg_decoder_get_protocol(Decoder* decoder);
static void jpeg_decoder_destroy(Decoder* decoder);
static bool parse_jpeg_segment(JpegDecoderData* data, const uint8_t* segment, size_t length);
static bool parse_jpeg_sof(JpegDecoderData* data, const uint8_t* segment, size_t length);
static bool parse_jpeg_dqt(JpegDecoderData* data, const uint8_t* segment, size_t length);
static bool parse_jpeg_dht(JpegDecoderData* data, const uint8_t* segment, size_t length);
static bool parse_jpeg_sos(JpegDecoderData* data, const uint8_t* segment, size_t length);
static bool parse_jpeg_app0(JpegDecoderData* data, const uint8_t* segment, size_t length);
static bool parse_jpeg_dri(JpegDecoderData* data, const uint8_t* segment, size_t length);
static void expand_buffer(JpegDecoderData* data, size_t needed_size, int mem_category);

// 创建JPEG解码器
Decoder* jpeg_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_JPEG_DECODER);
    if (!decoder) {
        return NULL;
    }

    JpegDecoderData* data = (JpegDecoderData*)DEC_MALLOC_CAT(sizeof(JpegDecoderData), MEM_CATEGORY_JPEG_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(JpegDecoderData));
    strncpy(data->protocol, "jpeg", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';

    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;

    data->width = 0;
    data->height = 0;
    data->precision = 0;
    data->color_space = 0;
    data->has_thumbnail = 0;
    data->is_progressive = 0;

    data->num_quant_tables = 0;
    data->num_huffman_tables = 0;
    data->num_components = 0;

    data->current_marker = 0;
    data->in_scan_data = 0;
    data->restart_count = 0;
    data->segment_count = 0;
    data->scan_data_bytes = 0;

    decoder->private_data = data;
    decoder->init = jpeg_decoder_init;
    decoder->reset = jpeg_decoder_reset;
    decoder->decode = jpeg_decoder_decode;
    decoder->get_protocol = jpeg_decoder_get_protocol;
    decoder->destroy = jpeg_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_JPEG_DECODER;
    return decoder;
}

// 初始化解码器
static bool jpeg_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    JpegDecoderData* data = (JpegDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->segment_count = 0;
    data->scan_data_bytes = 0;
    data->in_scan_data = 0;
    data->current_marker = 0;
    return true;
}

// 重置解码器
static void jpeg_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    JpegDecoderData* data = (JpegDecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->segment_count = 0;
    data->scan_data_bytes = 0;
    data->in_scan_data = 0;
    data->current_marker = 0;
    memset(&data->soi_marker, 0, sizeof(data->soi_marker));
    memset(&data->app0_segment, 0, sizeof(data->app0_segment));
    memset(&data->frame_header, 0, sizeof(data->frame_header));
    memset(&data->scan_header, 0, sizeof(data->scan_header));
    memset(&data->dri_segment, 0, sizeof(data->dri_segment));
    memset(data->dqt_header, 0, sizeof(data->dqt_header));
    memset(data->dht_header, 0, sizeof(data->dht_header));
    memset(data->components, 0, sizeof(data->components));
}

// 扩展缓冲区
static void expand_buffer(JpegDecoderData* data, size_t needed_size, int mem_category) {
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

// 解析APP0段 (JFIF)
static bool parse_jpeg_app0(JpegDecoderData* data, const uint8_t* segment, size_t length) {
    if (length < sizeof(JpegApp0Segment)) return false;

    memcpy(&data->app0_segment, segment, sizeof(JpegApp0Segment));

    // 检查标识符
    if (memcmp(data->app0_segment.identifier, "JFIF\0", 5) != 0) {
        printf("[JPEG解码器] APP0段不是JFIF格式\n");
        return false;
    }

    data->has_thumbnail = (data->app0_segment.thumbnail_width > 0 &&
                           data->app0_segment.thumbnail_height > 0);

    printf("[JPEG解码器] JFIF版本: %d.%d\n",
           data->app0_segment.version_major, data->app0_segment.version_minor);
    printf("[JPEG解码器] 密度: %dx%d, 单位: %d\n",
           data->app0_segment.x_density, data->app0_segment.y_density,
           data->app0_segment.density_units);
    printf("[JPEG解码器] 缩略图: %dx%d\n",
           data->app0_segment.thumbnail_width, data->app0_segment.thumbnail_height);

    return true;
}

// 解析帧头 (SOF)
static bool parse_jpeg_sof(JpegDecoderData* data, const uint8_t* segment, size_t length) {
    if (length < sizeof(JpegFrameHeader)) return false;

    memcpy(&data->frame_header, segment, sizeof(JpegFrameHeader));

    data->width = data->frame_header.width;
    data->height = data->frame_header.height;
    data->precision = data->frame_header.precision;
    data->num_components = data->frame_header.num_components;

    // 判断颜色空间
    switch (data->num_components) {
        case 1:
            data->color_space = 1; // 灰度
            break;
        case 3:
            data->color_space = 3; // YCbCr或RGB
            break;
        case 4:
            data->color_space = 4; // CMYK
            break;
        default:
            data->color_space = 0;
            break;
    }

    // 判断是否渐进式
    uint8_t sof_type = data->frame_header.marker_sof;
    data->is_progressive = (sof_type == JPEG_MARKER_SOF2);

    // 解析分量描述
    size_t offset = sizeof(JpegFrameHeader);
    for (uint8_t i = 0; i < data->num_components && i < 4 && offset + 3 <= length; i++) {
        memcpy(&data->components[i], segment + offset, 3);
        offset += 3;
    }

    printf("[JPEG解码器] 图像尺寸: %dx%d, 精度: %d位\n", data->width, data->height, data->precision);
    printf("[JPEG解码器] 分量数: %d, 颜色空间: %d\n", data->num_components, data->color_space);
    printf("[JPEG解码器] 类型: %s\n", data->is_progressive ? "渐进式" : "基线");

    return true;
}

// 解析量化表 (DQT)
static bool parse_jpeg_dqt(JpegDecoderData* data, const uint8_t* segment, size_t length) {
    if (length < sizeof(JpegDqtHeader)) return false;

    if (data->num_quant_tables >= 4) {
        printf("[JPEG解码器] 量化表数量超过限制\n");
        return false;
    }

    memcpy(&data->dqt_header[data->num_quant_tables], segment, sizeof(JpegDqtHeader));
    data->num_quant_tables++;

    uint8_t table_info = data->dqt_header[data->num_quant_tables-1].table_info;
    uint8_t precision = (table_info >> 4) & 0x0F;
    uint8_t table_id = table_info & 0x0F;

    printf("[JPEG解码器] 量化表ID: %d, 精度: %d位\n", table_id, precision ? 16 : 8);

    return true;
}

// 解析霍夫曼表 (DHT)
static bool parse_jpeg_dht(JpegDecoderData* data, const uint8_t* segment, size_t length) {
    if (length < sizeof(JpegDhtHeader)) return false;

    if (data->num_huffman_tables >= 8) {
        printf("[JPEG解码器] 霍夫曼表数量超过限制\n");
        return false;
    }

    memcpy(&data->dht_header[data->num_huffman_tables], segment, sizeof(JpegDhtHeader));
    data->num_huffman_tables++;

    uint8_t table_info = data->dht_header[data->num_huffman_tables-1].table_info;
    uint8_t table_class = (table_info >> 4) & 0x0F; // 0=DC, 1=AC
    uint8_t table_id = table_info & 0x0F;

    printf("[JPEG解码器] 霍夫曼表ID: %d, 类型: %s\n",
           table_id, table_class == 0 ? "DC" : "AC");

    return true;
}

// 解析扫描头 (SOS)
static bool parse_jpeg_sos(JpegDecoderData* data, const uint8_t* segment, size_t length) {
    if (length < sizeof(JpegScanHeader)) return false;

    memcpy(&data->scan_header, segment, sizeof(JpegScanHeader));
    data->in_scan_data = 1; // 进入扫描数据阶段

    printf("[JPEG解码器] 扫描开始, 分量数: %d\n", data->scan_header.num_components);

    return true;
}

// 解析差分复位间隔 (DRI)
static bool parse_jpeg_dri(JpegDecoderData* data, const uint8_t* segment, size_t length) {
    if (length < sizeof(JpegDriSegment)) return false;

    memcpy(&data->dri_segment, segment, sizeof(JpegDriSegment));

    printf("[JPEG解码器] 复位间隔: %d\n", data->dri_segment.restart_interval);

    return true;
}

// 解析JPEG段
static bool parse_jpeg_segment(JpegDecoderData* data, const uint8_t* segment, size_t length) {
    if (length < 2) return false;

    if (segment[0] != 0xFF) {
        // 不是标记，可能是扫描数据
        return true;
    }

    uint8_t marker = segment[1];
    data->current_marker = marker;
    data->segment_count++;

    printf("[JPEG解码器] 段 %u: 标记 0xFF%02X\n", data->segment_count, marker);

    switch (marker) {
        case JPEG_MARKER_SOI:
            // SOI标记
            if (length >= sizeof(JpegSoiMarker)) {
                memcpy(&data->soi_marker, segment, sizeof(JpegSoiMarker));
                printf("[JPEG解码器] 图像开始\n");
            }
            break;

        case JPEG_MARKER_APP0:
            parse_jpeg_app0(data, segment, length);
            break;

        case JPEG_MARKER_SOF0:
        case JPEG_MARKER_SOF1:
        case JPEG_MARKER_SOF2:
        case JPEG_MARKER_SOF3:
            parse_jpeg_sof(data, segment, length);
            break;

        case JPEG_MARKER_DQT:
            parse_jpeg_dqt(data, segment, length);
            break;

        case JPEG_MARKER_DHT:
            parse_jpeg_dht(data, segment, length);
            break;

        case JPEG_MARKER_SOS:
            parse_jpeg_sos(data, segment, length);
            break;

        case JPEG_MARKER_DRI:
            parse_jpeg_dri(data, segment, length);
            break;

        case JPEG_MARKER_COM:
            printf("[JPEG解码器] 注释段\n");
            break;

        case JPEG_MARKER_EOI:
            printf("[JPEG解码器] 图像结束\n");
            data->in_scan_data = 0;
            break;

        default:
            if (marker >= JPEG_MARKER_APP0 && marker <= JPEG_MARKER_APP15) {
                printf("[JPEG解码器] APP%d段\n", marker - JPEG_MARKER_APP0);
            } else if (marker >= 0xD0 && marker <= 0xD7) {
                printf("[JPEG解码器] RST%d标记\n", marker - 0xD0);
            } else {
                printf("[JPEG解码器] 未知标记: 0xFF%02X\n", marker);
            }
            break;
    }

    return true;
}

// JPEG解码函数
static size_t jpeg_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    JpegDecoderData* jpeg_data = (JpegDecoderData*)decoder->private_data;

    // 更新统计
    jpeg_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(jpeg_data, jpeg_data->buffer_size + length, decoder->mem_category);
    if (jpeg_data->buffer_capacity < jpeg_data->buffer_size + length) {
        return 0;
    }

    memcpy(jpeg_data->buffer + jpeg_data->buffer_size, data, length);
    jpeg_data->buffer_size += length;

    // 解析缓冲区中的数据
    size_t offset = 0;
    while (offset < jpeg_data->buffer_size) {
        // 如果在扫描数据中，查找下一个标记
        if (jpeg_data->in_scan_data) {
            // 扫描数据：查找0xFF标记（可能转义为0xFF00）
            if (offset + 1 < jpeg_data->buffer_size && jpeg_data->buffer[offset] == 0xFF) {
                uint8_t marker = jpeg_data->buffer[offset + 1];
                if (marker == 0x00) {
                    // 转义的0xFF
                    offset += 2;
                    jpeg_data->scan_data_bytes += 2;
                    continue;
                } else if (marker != 0xFF) {
                    // 新标记开始
                    jpeg_data->in_scan_data = 0;
                    continue;
                }
            }
            // 扫描数据
            offset++;
            jpeg_data->scan_data_bytes++;
        } else {
            // 查找标记开始
            if (offset + 1 < jpeg_data->buffer_size && jpeg_data->buffer[offset] == 0xFF) {
                uint8_t marker = jpeg_data->buffer[offset + 1];

                if (marker == 0x00) {
                    // 转义的0xFF
                    offset += 2;
                    continue;
                }

                // 计算段长度
                size_t segment_length = 2; // 标记本身

                // 对于有长度的段，获取长度字段
                if (marker != JPEG_MARKER_SOI && marker != JPEG_MARKER_EOI &&
                    marker != JPEG_MARKER_RST0 && marker <= JPEG_MARKER_RST7) {
                    if (offset + 3 < jpeg_data->buffer_size) {
                        uint16_t length_field = (jpeg_data->buffer[offset + 2] << 8) |
                                               jpeg_data->buffer[offset + 3];
                        segment_length = 2 + length_field;
                    } else {
                        // 长度字段不完整，等待更多数据
                        break;
                    }
                }

                // 检查段是否完整
                if (offset + segment_length > jpeg_data->buffer_size) {
                    break;
                }

                // 解析段
                parse_jpeg_segment(jpeg_data, jpeg_data->buffer + offset, segment_length);
                offset += segment_length;
            } else {
                // 非标记数据
                offset++;
            }
        }
    }

    // 移除已处理的数据
    if (offset > 0) {
        size_t remaining = jpeg_data->buffer_size - offset;
        if (remaining > 0) {
            memmove(jpeg_data->buffer, jpeg_data->buffer + offset, remaining);
        }
        jpeg_data->buffer_size = remaining;
    }

    printf("[JPEG解码器] 处理 %zu 字节，累计 %zu 字节，段数: %u，扫描数据: %u 字节，是否结束: %d\n",
           length, jpeg_data->total_bytes, jpeg_data->segment_count,
           jpeg_data->scan_data_bytes, is_final);

    // 模拟解码输出：如果图像完整，返回解码数据
    if (is_final && jpeg_data->width > 0 && jpeg_data->height > 0) {
        // 模拟解码：生成简单的灰度图像
        size_t image_size = jpeg_data->width * jpeg_data->height;
        if (output_capacity >= image_size) {
            for (size_t i = 0; i < image_size && i < output_capacity; i++) {
                output_buffer[i] = (uint8_t)(i % 256); // 简单的测试模式
            }
            printf("[JPEG解码器] 完成解码，图像尺寸: %dx%d，输出大小: %zu\n",
                   jpeg_data->width, jpeg_data->height, image_size);
            return image_size;
        }
    }

    return 0; // 流式处理中，等待更多数据
}

// 获取协议名称
static const char* jpeg_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    JpegDecoderData* data = (JpegDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void jpeg_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        JpegDecoderData* data = (JpegDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}
