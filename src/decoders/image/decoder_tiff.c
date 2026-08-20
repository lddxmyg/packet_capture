#include "decoders/image/decoder_tiff.h"
#include "memory_stats_helper.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool tiff_decoder_init(Decoder* decoder);
static void tiff_decoder_reset(Decoder* decoder);
static size_t tiff_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* tiff_decoder_get_protocol(Decoder* decoder);
static void tiff_decoder_destroy(Decoder* decoder);

static bool parse_tiff_header(TIFFDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_tiff_ifd(TIFFDecoderData* data, const uint8_t* buffer, size_t length, uint32_t ifd_offset, int mem_category);
static bool process_ifd_entry(TIFFDecoderData* data, const TiffIfdEntry* entry, const uint8_t* buffer, size_t length, int mem_category);
static bool update_metadata_from_ifd(TIFFDecoderData* data);

static uint16_t read_uint16(TIFFDecoderData* data, const uint8_t* ptr);
static uint32_t read_uint32(TIFFDecoderData* data, const uint8_t* ptr);
static int16_t read_int16(TIFFDecoderData* data, const uint8_t* ptr);
static int32_t read_int32(TIFFDecoderData* data, const uint8_t* ptr);
static uint32_t read_rational_numerator(TIFFDecoderData* data, const uint8_t* ptr);
static uint32_t read_rational_denominator(TIFFDecoderData* data, const uint8_t* ptr);

static void expand_buffer(TIFFDecoderData* data, size_t needed_size, int mem_category);
static void free_decoder_data(TIFFDecoderData* data);

// 字节顺序敏感的读取函数
static uint16_t read_uint16(TIFFDecoderData* data, const uint8_t* ptr) {
    if (data->is_little_endian) {
        return ptr[0] | (ptr[1] << 8);
    } else {
        return (ptr[0] << 8) | ptr[1];
    }
}

static uint32_t read_uint32(TIFFDecoderData* data, const uint8_t* ptr) {
    if (data->is_little_endian) {
        return ptr[0] | (ptr[1] << 8) | (ptr[2] << 16) | (ptr[3] << 24);
    } else {
        return (ptr[0] << 24) | (ptr[1] << 16) | (ptr[2] << 8) | ptr[3];
    }
}

static int16_t read_int16(TIFFDecoderData* data, const uint8_t* ptr) {
    return (int16_t)read_uint16(data, ptr);
}

static int32_t read_int32(TIFFDecoderData* data, const uint8_t* ptr) {
    return (int32_t)read_uint32(data, ptr);
}

static uint32_t read_rational_numerator(TIFFDecoderData* data, const uint8_t* ptr) {
    return read_uint32(data, ptr);
}

static uint32_t read_rational_denominator(TIFFDecoderData* data, const uint8_t* ptr) {
    return read_uint32(data, ptr + 4);
}

// 扩展缓冲区
static void expand_buffer(TIFFDecoderData* data, size_t needed_size, int mem_category) {
    if (data->buffer_capacity >= needed_size) return;

    size_t new_capacity = data->buffer_capacity * 2;
    if (new_capacity < needed_size) {
        new_capacity = needed_size + 4096;
    }

    uint8_t* new_buffer = (uint8_t*)DEC_REALLOC_CAT(data->buffer, new_capacity, mem_category);
    if (new_buffer) {
        data->buffer = new_buffer;
        data->buffer_capacity = new_capacity;
    }
}

// 释放解码器数据中的动态分配内存
static void free_decoder_data(TIFFDecoderData* data) {
    if (!data) return;

    DEC_FREE_CAT(data->strip_offsets);
    DEC_FREE_CAT(data->strip_byte_counts);
    DEC_FREE_CAT(data->image_description);
    DEC_FREE_CAT(data->software);
    DEC_FREE_CAT(data->date_time);
    DEC_FREE_CAT(data->artist);
    DEC_FREE_CAT(data->host_computer);
    DEC_FREE_CAT(data->make);
    DEC_FREE_CAT(data->model);

    // 注意：data->buffer在destroy函数中释放
}

// 创建TIFF解码器
Decoder* tiff_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_TIFF_DECODER);
    if (!decoder) {
        return NULL;
    }

    TIFFDecoderData* data = (TIFFDecoderData*)DEC_MALLOC_CAT(sizeof(TIFFDecoderData), MEM_CATEGORY_TIFF_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(TIFFDecoderData));
    strncpy(data->protocol, "tiff", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';

    // 初始化默认值
    data->is_little_endian = 1;  // 默认假设小端
    data->header_parsed = 0;
    data->ifd_parsed = 0;
    data->metadata_updated = 0;
    data->current_ifd_offset = 0;

    data->width = 0;
    data->height = 0;
    data->bits_per_sample = 8;      // 默认8位
    data->samples_per_pixel = 1;    // 默认灰度
    data->compression = TIFF_COMPRESSION_NONE;
    data->photometric = TIFF_PHOTOMETRIC_BLACK_IS_ZERO;
    data->rows_per_strip = 0xFFFFFFFF;  // 默认所有行在一个条带
    data->strip_count = 0;
    data->strip_offsets = NULL;
    data->strip_byte_counts = NULL;

    data->x_resolution.numerator = 72;
    data->x_resolution.denominator = 1;
    data->y_resolution.numerator = 72;
    data->y_resolution.denominator = 1;
    data->resolution_unit = TIFF_RESUNIT_INCH;

    data->image_description = NULL;
    data->software = NULL;
    data->date_time = NULL;
    data->artist = NULL;
    data->host_computer = NULL;
    data->make = NULL;
    data->model = NULL;

    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;
    data->total_bytes = 0;

    data->ifd_count = 0;
    data->tag_count = 0;
    data->errors = 0;

    decoder->private_data = data;
    decoder->init = tiff_decoder_init;
    decoder->reset = tiff_decoder_reset;
    decoder->decode = tiff_decoder_decode;
    decoder->get_protocol = tiff_decoder_get_protocol;
    decoder->destroy = tiff_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_TIFF_DECODER;
    return decoder;
}

// 初始化解码器
static bool tiff_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    TIFFDecoderData* data = (TIFFDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->header_parsed = 0;
    data->ifd_parsed = 0;
    data->metadata_updated = 0;
    data->current_ifd_offset = 0;
    data->ifd_count = 0;
    data->tag_count = 0;
    data->errors = 0;
    return true;
}

// 重置解码器
static void tiff_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    TIFFDecoderData* data = (TIFFDecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->header_parsed = 0;
    data->ifd_parsed = 0;
    data->metadata_updated = 0;
    data->current_ifd_offset = 0;
    data->ifd_count = 0;
    data->tag_count = 0;
    data->errors = 0;
}

// 解析TIFF头部
static bool parse_tiff_header(TIFFDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < 8) return false;

    // 读取字节顺序
    uint16_t byte_order = buffer[0] | (buffer[1] << 8);

    if (byte_order == TIFF_BYTE_ORDER_LITTLE_ENDIAN) {
        data->is_little_endian = 1;
        data->header.byte_order = byte_order;
    } else if (byte_order == TIFF_BYTE_ORDER_BIG_ENDIAN) {
        data->is_little_endian = 0;
        data->header.byte_order = byte_order;
    } else {
        return false;  // 无效的字节顺序
    }

    // 读取魔数
    data->header.magic = read_uint16(data, buffer + 2);
    if (data->header.magic != TIFF_MAGIC_NUMBER) {
        return false;  // 无效的TIFF魔数
    }

    // 读取第一个IFD偏移量
    data->header.ifd_offset = read_uint32(data, buffer + 4);
    data->current_ifd_offset = data->header.ifd_offset;

    data->header_parsed = 1;
    return true;
}

// 解析IFD条目
static bool process_ifd_entry(TIFFDecoderData* data, const TiffIfdEntry* entry, const uint8_t* buffer, size_t length, int mem_category) {
    if (!data || !entry) return false;

    data->tag_count++;

    // 根据标签ID处理
    switch (entry->tag) {
        case TIFF_TAG_IMAGE_WIDTH:
            if (entry->type == TIFF_DATA_TYPE_SHORT || entry->type == TIFF_DATA_TYPE_LONG) {
                if (entry->count == 1) {
                    if (entry->type == TIFF_DATA_TYPE_SHORT) {
                        data->width = read_uint16(data, (uint8_t*)&entry->value_offset);
                    } else { // LONG
                        data->width = entry->value_offset;  // 值直接存储在偏移量字段中
                    }
                }
            }
            break;

        case TIFF_TAG_IMAGE_LENGTH:
            if (entry->type == TIFF_DATA_TYPE_SHORT || entry->type == TIFF_DATA_TYPE_LONG) {
                if (entry->count == 1) {
                    if (entry->type == TIFF_DATA_TYPE_SHORT) {
                        data->height = read_uint16(data, (uint8_t*)&entry->value_offset);
                    } else { // LONG
                        data->height = entry->value_offset;
                    }
                }
            }
            break;

        case TIFF_TAG_BITS_PER_SAMPLE:
            if (entry->type == TIFF_DATA_TYPE_SHORT) {
                if (entry->count >= 1) {
                    // 通常第一个值适用于所有样本
                    if (entry->count == 1) {
                        data->bits_per_sample = read_uint16(data, (uint8_t*)&entry->value_offset);
                    } else {
                        // 多个值，需要从数据区域读取
                        uint32_t offset = entry->value_offset;
                        if (offset + 2 <= length) {
                            data->bits_per_sample = read_uint16(data, buffer + offset);
                        }
                    }
                }
            }
            break;

        case TIFF_TAG_SAMPLES_PER_PIXEL:
            if (entry->type == TIFF_DATA_TYPE_SHORT) {
                if (entry->count == 1) {
                    data->samples_per_pixel = read_uint16(data, (uint8_t*)&entry->value_offset);
                }
            }
            break;

        case TIFF_TAG_COMPRESSION:
            if (entry->type == TIFF_DATA_TYPE_SHORT) {
                if (entry->count == 1) {
                    data->compression = read_uint16(data, (uint8_t*)&entry->value_offset);
                }
            }
            break;

        case TIFF_TAG_PHOTOMETRIC_INTERPRETATION:
            if (entry->type == TIFF_DATA_TYPE_SHORT) {
                if (entry->count == 1) {
                    data->photometric = read_uint16(data, (uint8_t*)&entry->value_offset);
                }
            }
            break;

        case TIFF_TAG_STRIP_OFFSETS:
            if (entry->type == TIFF_DATA_TYPE_LONG) {
                data->strip_count = entry->count;
                if (data->strip_count > 0) {
                    // 分配内存
                    DEC_FREE_CAT(data->strip_offsets);
                    data->strip_offsets = (uint32_t*)DEC_MALLOC_CAT(data->strip_count * sizeof(uint32_t), mem_category);
                    if (!data->strip_offsets) {
                        data->strip_count = 0;
                        break;
                    }

                    if (entry->count == 1) {
                        // 单个值直接存储在偏移量字段中
                        data->strip_offsets[0] = entry->value_offset;
                    } else {
                        // 多个值，需要从数据区域读取
                        uint32_t offset = entry->value_offset;
                        for (uint32_t i = 0; i < data->strip_count && offset + i * 4 + 4 <= length; i++) {
                            data->strip_offsets[i] = read_uint32(data, buffer + offset + i * 4);
                        }
                    }
                }
            }
            break;

        case TIFF_TAG_STRIP_BYTE_COUNTS:
            if (entry->type == TIFF_DATA_TYPE_LONG) {
                if (data->strip_count == entry->count) {
                    // 分配内存
                    DEC_FREE_CAT(data->strip_byte_counts);
                    data->strip_byte_counts = (uint32_t*)DEC_MALLOC_CAT(data->strip_count * sizeof(uint32_t), mem_category);
                    if (!data->strip_byte_counts) {
                        break;
                    }

                    if (entry->count == 1) {
                        // 单个值直接存储在偏移量字段中
                        data->strip_byte_counts[0] = entry->value_offset;
                    } else {
                        // 多个值，需要从数据区域读取
                        uint32_t offset = entry->value_offset;
                        for (uint32_t i = 0; i < data->strip_count && offset + i * 4 + 4 <= length; i++) {
                            data->strip_byte_counts[i] = read_uint32(data, buffer + offset + i * 4);
                        }
                    }
                }
            }
            break;

        case TIFF_TAG_ROWS_PER_STRIP:
            if (entry->type == TIFF_DATA_TYPE_LONG || entry->type == TIFF_DATA_TYPE_SHORT) {
                if (entry->count == 1) {
                    if (entry->type == TIFF_DATA_TYPE_SHORT) {
                        data->rows_per_strip = read_uint16(data, (uint8_t*)&entry->value_offset);
                    } else { // LONG
                        data->rows_per_strip = entry->value_offset;
                    }
                }
            }
            break;

        case TIFF_TAG_X_RESOLUTION:
            if (entry->type == TIFF_DATA_TYPE_RATIONAL) {
                if (entry->count == 1) {
                    uint32_t offset = entry->value_offset;
                    if (offset + 8 <= length) {
                        data->x_resolution.numerator = read_rational_numerator(data, buffer + offset);
                        data->x_resolution.denominator = read_rational_denominator(data, buffer + offset);
                    }
                }
            }
            break;

        case TIFF_TAG_Y_RESOLUTION:
            if (entry->type == TIFF_DATA_TYPE_RATIONAL) {
                if (entry->count == 1) {
                    uint32_t offset = entry->value_offset;
                    if (offset + 8 <= length) {
                        data->y_resolution.numerator = read_rational_numerator(data, buffer + offset);
                        data->y_resolution.denominator = read_rational_denominator(data, buffer + offset);
                    }
                }
            }
            break;

        case TIFF_TAG_RESOLUTION_UNIT:
            if (entry->type == TIFF_DATA_TYPE_SHORT) {
                if (entry->count == 1) {
                    data->resolution_unit = read_uint16(data, (uint8_t*)&entry->value_offset);
                }
            }
            break;

        case TIFF_TAG_IMAGE_DESCRIPTION:
            if (entry->type == TIFF_DATA_TYPE_ASCII && entry->count > 0) {
                uint32_t offset = entry->value_offset;
                if (offset + entry->count <= length) {
                    DEC_FREE_CAT(data->image_description);
                    data->image_description = (char*)DEC_MALLOC_CAT(entry->count + 1, mem_category);
                    if (data->image_description) {
                        memcpy(data->image_description, buffer + offset, entry->count);
                        data->image_description[entry->count] = '\0';
                    }
                }
            }
            break;

        case TIFF_TAG_SOFTWARE:
            if (entry->type == TIFF_DATA_TYPE_ASCII && entry->count > 0) {
                uint32_t offset = entry->value_offset;
                if (offset + entry->count <= length) {
                    DEC_FREE_CAT(data->software);
                    data->software = (char*)DEC_MALLOC_CAT(entry->count + 1, mem_category);
                    if (data->software) {
                        memcpy(data->software, buffer + offset, entry->count);
                        data->software[entry->count] = '\0';
                    }
                }
            }
            break;

        case TIFF_TAG_DATE_TIME:
            if (entry->type == TIFF_DATA_TYPE_ASCII && entry->count == 20) {  // 格式: "YYYY:MM:DD HH:MM:SS"
                uint32_t offset = entry->value_offset;
                if (offset + 20 <= length) {
                    DEC_FREE_CAT(data->date_time);
                    data->date_time = (char*)DEC_MALLOC_CAT(21, mem_category);
                    if (data->date_time) {
                        memcpy(data->date_time, buffer + offset, 20);
                        data->date_time[20] = '\0';
                    }
                }
            }
            break;

        // 其他文本标签类似处理...

        default:
            // 未知标签，跳过
            break;
    }

    return true;
}

// 解析IFD
static bool parse_tiff_ifd(TIFFDecoderData* data, const uint8_t* buffer, size_t length, uint32_t ifd_offset, int mem_category) {
    if (ifd_offset + 2 > length) return false;

    // 读取条目数量
    uint16_t entry_count = read_uint16(data, buffer + ifd_offset);
    ifd_offset += 2;

    // 检查是否有足够空间存储所有条目
    if (ifd_offset + entry_count * 12 > length) {
        return false;
    }

    // 处理每个条目
    for (uint16_t i = 0; i < entry_count; i++) {
        uint32_t entry_offset = ifd_offset + i * 12;
        TiffIfdEntry entry;

        entry.tag = read_uint16(data, buffer + entry_offset);
        entry.type = read_uint16(data, buffer + entry_offset + 2);
        entry.count = read_uint32(data, buffer + entry_offset + 4);
        entry.value_offset = read_uint32(data, buffer + entry_offset + 8);

        if (!process_ifd_entry(data, &entry, buffer, length, mem_category)) {
            data->errors++;
        }
    }

    // 读取下一个IFD偏移量
    uint32_t next_ifd_offset_offset = ifd_offset + entry_count * 12;
    if (next_ifd_offset_offset + 4 <= length) {
        uint32_t next_ifd_offset = read_uint32(data, buffer + next_ifd_offset_offset);
        data->current_ifd_offset = next_ifd_offset;
    } else {
        data->current_ifd_offset = 0;  // 没有更多IFD
    }

    data->ifd_count++;
    return true;
}

// 更新元数据（在解析IFD后调用）
static bool update_metadata_from_ifd(TIFFDecoderData* data) {
    if (!data) return false;

    // 这里可以添加一些元数据验证和后期处理逻辑
    // 例如：验证必需的标签是否存在，计算缺失的值等

    data->metadata_updated = 1;
    return true;
}

// TIFF解码函数
static size_t tiff_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    TIFFDecoderData* tiff_data = (TIFFDecoderData*)decoder->private_data;

    // 更新统计
    tiff_data->total_bytes += length;

    // 扩展缓冲区以存储新数据
    size_t needed_size = tiff_data->buffer_size + length;
    expand_buffer(tiff_data, needed_size, decoder->mem_category);
    if (!tiff_data->buffer) {
        return 0;
    }

    // 将新数据复制到缓冲区
    memcpy(tiff_data->buffer + tiff_data->buffer_size, data, length);
    tiff_data->buffer_size += length;

    // 如果头部尚未解析，尝试解析
    if (!tiff_data->header_parsed && tiff_data->buffer_size >= 8) {
        if (!parse_tiff_header(tiff_data, tiff_data->buffer, tiff_data->buffer_size)) {
            printf("[TIFF解码器] 错误：无效的TIFF文件头部\n");
            return 0;
        }
        printf("[TIFF解码器] TIFF头部解析成功，IFD偏移量: %u\n", tiff_data->header.ifd_offset);
    }

    // 如果头部已解析但IFD尚未解析，尝试解析IFD
    if (tiff_data->header_parsed && !tiff_data->ifd_parsed) {
        if (tiff_data->current_ifd_offset > 0 && tiff_data->current_ifd_offset < tiff_data->buffer_size) {
            if (!parse_tiff_ifd(tiff_data, tiff_data->buffer, tiff_data->buffer_size, tiff_data->current_ifd_offset, decoder->mem_category)) {
                printf("[TIFF解码器] 警告：IFD解析失败\n");
                tiff_data->errors++;
            } else {
                printf("[TIFF解码器] IFD解析成功，处理了 %u 个标签\n", tiff_data->tag_count);
                tiff_data->ifd_parsed = 1;

                // 更新元数据
                update_metadata_from_ifd(tiff_data);

                // 打印一些元数据信息
                printf("[TIFF解码器] 图像尺寸: %ux%u, 位深度: %u, 采样数: %u\n",
                       tiff_data->width, tiff_data->height,
                       tiff_data->bits_per_sample, tiff_data->samples_per_pixel);
            }
        }
    }

    // 如果是最终块，准备输出（这里只是示例，实际TIFF解码需要解压缩等操作）
    if (is_final && output_buffer && output_capacity > 0) {
        // 示例：如果缓冲区中有数据，复制到输出（实际应解码图像数据）
        size_t output_size = tiff_data->buffer_size > output_capacity ? output_capacity : tiff_data->buffer_size;
        memcpy(output_buffer, tiff_data->buffer, output_size);

        printf("[TIFF解码器] 完成解码，总字节数: %zu, 错误数: %u\n",
               tiff_data->total_bytes, tiff_data->errors);
        return output_size;
    }

    return 0;  // 流式处理中，等待更多数据或最终块
}

// 获取协议名称
static const char* tiff_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    TIFFDecoderData* data = (TIFFDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void tiff_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        TIFFDecoderData* data = (TIFFDecoderData*)decoder->private_data;

        // 释放所有动态分配的内存
        free_decoder_data(data);

        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}