#include "decoders/image/decoder_png.h"
#include "memory_stats_helper.h"
#include "language_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// 内部函数声明
static bool png_decoder_init(Decoder* decoder);
static void png_decoder_reset(Decoder* decoder);
static size_t png_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity);
static const char* png_decoder_get_protocol(Decoder* decoder);
static void png_decoder_destroy(Decoder* decoder);
static bool parse_png_signature(PngDecoderData* data, const uint8_t* buffer, size_t length);
static bool parse_png_chunk(PngDecoderData* data, const uint8_t* chunk, size_t length);
static bool parse_png_ihdr(PngDecoderData* data, const uint8_t* chunk_data, uint32_t chunk_length);
static bool parse_png_plte(PngDecoderData* data, const uint8_t* chunk_data, uint32_t chunk_length);
static bool parse_png_phys(PngDecoderData* data, const uint8_t* chunk_data, uint32_t chunk_length);
static bool parse_png_trns(PngDecoderData* data, const uint8_t* chunk_data, uint32_t chunk_length);
static uint32_t swap_uint32(uint32_t value);
static void expand_buffer(PngDecoderData* data, size_t needed_size, int mem_category);

// 大端转换
static uint32_t swap_uint32(uint32_t value) {
    return ((value >> 24) & 0xFF) | ((value >> 8) & 0xFF00) |
           ((value << 8) & 0xFF0000) | ((value << 24) & 0xFF000000);
}

// 扩展缓冲区
static void expand_buffer(PngDecoderData* data, size_t needed_size, int mem_category) {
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

// 创建PNG解码器
Decoder* png_decoder_create(void) {
    Decoder* decoder = (Decoder*)DEC_CALLOC_CAT(1, sizeof(Decoder), MEM_CATEGORY_PNG_DECODER);
    if (!decoder) {
        return NULL;
    }

    PngDecoderData* data = (PngDecoderData*)DEC_MALLOC_CAT(sizeof(PngDecoderData), MEM_CATEGORY_PNG_DECODER);
    if (!data) {
        DEC_FREE_CAT(decoder);
        return NULL;
    }

    memset(data, 0, sizeof(PngDecoderData));
    strncpy(data->protocol, "png", sizeof(data->protocol) - 1);
    data->protocol[sizeof(data->protocol) - 1] = '\0';

    data->buffer = NULL;
    data->buffer_size = 0;
    data->buffer_capacity = 0;

    data->width = 0;
    data->height = 0;
    data->bit_depth = 0;
    data->color_type = 0;
    data->compression = 0;
    data->filter = 0;
    data->interlace = 0;
    data->has_alpha = 0;
    data->is_indexed = 0;

    data->palette_size = 0;
    data->chunk_count = 0;
    data->idat_count = 0;
    data->total_idat_size = 0;

    data->seen_ihdr = 0;
    data->seen_iend = 0;
    data->in_idat = 0;
    data->crc_errors = 0;

    decoder->private_data = data;
    decoder->init = png_decoder_init;
    decoder->reset = png_decoder_reset;
    decoder->decode = png_decoder_decode;
    decoder->get_protocol = png_decoder_get_protocol;
    decoder->destroy = png_decoder_destroy;

    decoder->mem_category = MEM_CATEGORY_PNG_DECODER;
    return decoder;
}

// 初始化解码器
static bool png_decoder_init(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return false;
    PngDecoderData* data = (PngDecoderData*)decoder->private_data;
    data->total_bytes = 0;
    data->buffer_size = 0;
    data->chunk_count = 0;
    data->idat_count = 0;
    data->total_idat_size = 0;
    data->seen_ihdr = 0;
    data->seen_iend = 0;
    data->in_idat = 0;
    data->crc_errors = 0;
    return true;
}

// 重置解码器
static void png_decoder_reset(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return;
    PngDecoderData* data = (PngDecoderData*)decoder->private_data;
    data->buffer_size = 0;
    data->total_bytes = 0;
    data->chunk_count = 0;
    data->idat_count = 0;
    data->total_idat_size = 0;
    data->seen_ihdr = 0;
    data->seen_iend = 0;
    data->in_idat = 0;
    data->crc_errors = 0;
    memset(data->signature, 0, sizeof(data->signature));
    memset(&data->ihdr, 0, sizeof(data->ihdr));
    memset(&data->phys, 0, sizeof(data->phys));
    memset(&data->gama, 0, sizeof(data->gama));
    memset(&data->chrm, 0, sizeof(data->chrm));
    memset(&data->srgb, 0, sizeof(data->srgb));
    memset(data->palette, 0, sizeof(data->palette));
}

// 解析PNG签名
static bool parse_png_signature(PngDecoderData* data, const uint8_t* buffer, size_t length) {
    if (length < PNG_SIGNATURE_SIZE) return false;

    if (memcmp(buffer, PNG_SIGNATURE, PNG_SIGNATURE_SIZE) != 0) {
        return false;
    }

    memcpy(data->signature, buffer, PNG_SIGNATURE_SIZE);
    LANG_PRINT_SIMPLE("[PNG decoder] PNG file signature detected\n", "[PNG解码器] 检测到PNG文件签名\n");
    return true;
}

// 解析IHDR块
static bool parse_png_ihdr(PngDecoderData* data, const uint8_t* chunk_data, uint32_t chunk_length) {
    if (chunk_length < sizeof(PngIhdrChunk)) return false;

    memcpy(&data->ihdr, chunk_data, sizeof(PngIhdrChunk));

    // 大端转换
    data->width = swap_uint32(data->ihdr.width);
    data->height = swap_uint32(data->ihdr.height);
    data->bit_depth = data->ihdr.bit_depth;
    data->color_type = data->ihdr.color_type;
    data->compression = data->ihdr.compression;
    data->filter = data->ihdr.filter;
    data->interlace = data->ihdr.interlace;

    // 设置标志
    data->has_alpha = (data->color_type == PNG_COLOR_TYPE_GRAY_ALPHA ||
                       data->color_type == PNG_COLOR_TYPE_RGB_ALPHA);
    data->is_indexed = (data->color_type == PNG_COLOR_TYPE_PALETTE);

    data->seen_ihdr = 1;

    LANG_PRINT("[PNG decoder] Image dimensions: %dx%d, Bit depth: %d\n", "[PNG解码器] 图像尺寸: %dx%d, 位深度: %d\n", data->width, data->height, data->bit_depth);
    LANG_PRINT("[PNG decoder] Color type: %d, Compression: %d, Filter: %d, Interlace: %d\n",
               "[PNG解码器] 颜色类型: %d, 压缩: %d, 滤波: %d, 隔行: %d\n",
               data->color_type, data->compression, data->filter, data->interlace);

    // 验证参数
    switch (data->color_type) {
        case PNG_COLOR_TYPE_GRAY:
            LANG_PRINT_SIMPLE("[PNG decoder] Color type: Grayscale\n", "[PNG解码器] 颜色类型: 灰度\n");
            break;
        case PNG_COLOR_TYPE_RGB:
            LANG_PRINT_SIMPLE("[PNG decoder] Color type: RGB\n", "[PNG解码器] 颜色类型: RGB\n");
            break;
        case PNG_COLOR_TYPE_PALETTE:
            LANG_PRINT_SIMPLE("[PNG decoder] Color type: Palette\n", "[PNG解码器] 颜色类型: 调色板\n");
            break;
        case PNG_COLOR_TYPE_GRAY_ALPHA:
            LANG_PRINT_SIMPLE("[PNG decoder] Color type: Grayscale+Alpha\n", "[PNG解码器] 颜色类型: 灰度+Alpha\n");
            break;
        case PNG_COLOR_TYPE_RGB_ALPHA:
            LANG_PRINT_SIMPLE("[PNG decoder] Color type: RGB+Alpha\n", "[PNG解码器] 颜色类型: RGB+Alpha\n");
            break;
    }

    return true;
}

// 解析PLTE块
static bool parse_png_plte(PngDecoderData* data, const uint8_t* chunk_data, uint32_t chunk_length) {
    uint32_t palette_entries = chunk_length / 3;
    if (palette_entries > 256) palette_entries = 256;

    data->palette_size = palette_entries;

    for (uint32_t i = 0; i < palette_entries; i++) {
        data->palette[i].red = chunk_data[i * 3];
        data->palette[i].green = chunk_data[i * 3 + 1];
        data->palette[i].blue = chunk_data[i * 3 + 2];
    }

    LANG_PRINT("[PNG decoder] PLTE chunk, entries: %u\n", "[PNG解码器] 调色板块，条目数: %u\n", palette_entries);
    return true;
}

// 解析pHYs块
static bool parse_png_phys(PngDecoderData* data, const uint8_t* chunk_data, uint32_t chunk_length) {
    if (chunk_length < sizeof(PngPhysChunk)) return false;

    memcpy(&data->phys, chunk_data, sizeof(PngPhysChunk));

    uint32_t x_ppm = swap_uint32(data->phys.x_pixels_per_unit);
    uint32_t y_ppm = swap_uint32(data->phys.y_pixels_per_unit);

    if (is_english_mode()) {
        printf("[PNG decoder] Physical dimensions: %dx%d %s\n",
               x_ppm, y_ppm, data->phys.unit == 1 ? "pixels per meter" : "unknown unit");
    } else {
        printf("[PNG解码器] 物理尺寸: %dx%d %s\n",
               x_ppm, y_ppm, data->phys.unit == 1 ? "像素/米" : "未知单位");
    }

    return true;
}

// 解析tRNS块
static bool parse_png_trns(PngDecoderData* data, const uint8_t* chunk_data, uint32_t chunk_length) {
    if (data->is_indexed) {
        // 对于调色板图像，tRNS包含alpha值
        LANG_PRINT("[PNG decoder] Palette transparency, entries: %u\n", "[PNG解码器] 调色板透明度，条目数: %u\n", chunk_length);
    } else if (data->color_type == PNG_COLOR_TYPE_GRAY) {
        // 对于Grayscale图像
        if (chunk_length >= 2) {
            uint16_t gray = (chunk_data[0] << 8) | chunk_data[1];
            LANG_PRINT("[PNG decoder] Grayscale transparency: %u\n", "[PNG解码器] Grayscale透明度: %u\n", gray);
        }
    } else if (data->color_type == PNG_COLOR_TYPE_RGB) {
        // 对于RGB图像
        if (chunk_length >= 6) {
            uint16_t red = (chunk_data[0] << 8) | chunk_data[1];
            uint16_t green = (chunk_data[2] << 8) | chunk_data[3];
            uint16_t blue = (chunk_data[4] << 8) | chunk_data[5];
            LANG_PRINT("[PNG decoder] RGB transparency: R=%u, G=%u, B=%u\n", "[PNG解码器] RGB透明度: R=%u, G=%u, B=%u\n", red, green, blue);
        }
    }

    return true;
}

// 解析PNG块
static bool parse_png_chunk(PngDecoderData* data, const uint8_t* chunk, size_t length) {
    if (length < sizeof(PngChunkHeader)) return false;

    PngChunkHeader header;
    memcpy(&header, chunk, sizeof(PngChunkHeader));

    uint32_t chunk_length = swap_uint32(header.length);
    size_t chunk_total_size = sizeof(PngChunkHeader) + chunk_length + 4; // +4 for CRC

    if (length < chunk_total_size) {
        return false; // 块不完整
    }

    data->chunk_count++;

    const uint8_t* chunk_data = chunk + sizeof(PngChunkHeader);
    const uint8_t* chunk_crc = chunk + sizeof(PngChunkHeader) + chunk_length;

    LANG_PRINT("[PNG decoder] Chunk %u: %c%c%c%c, length: %u\n",
               "[PNG解码器] 块 %u: %c%c%c%c, 长度: %u\n",
               data->chunk_count, header.type[0], header.type[1],
               header.type[2], header.type[3], chunk_length);

    // 根据块类型处理
    if (memcmp(header.type, PNG_CHUNK_IHDR, 4) == 0) {
        parse_png_ihdr(data, chunk_data, chunk_length);
    } else if (memcmp(header.type, PNG_CHUNK_PLTE, 4) == 0) {
        parse_png_plte(data, chunk_data, chunk_length);
    } else if (memcmp(header.type, PNG_CHUNK_IDAT, 4) == 0) {
        data->idat_count++;
        data->total_idat_size += chunk_length;
        data->in_idat = 1;
        LANG_PRINT("[PNG decoder] IDAT chunk %u, data size: %u, total: %u\n",
                   "[PNG解码器] IDAT块 %u, 数据大小: %u, 累计: %u\n",
                   data->idat_count, chunk_length, data->total_idat_size);
    } else if (memcmp(header.type, PNG_CHUNK_IEND, 4) == 0) {
        data->seen_iend = 1;
        data->in_idat = 0;
        LANG_PRINT_SIMPLE("[PNG decoder] Image end chunk\n", "[PNG解码器] 图像结束块\n");
    } else if (memcmp(header.type, PNG_CHUNK_tRNS, 4) == 0) {
        parse_png_trns(data, chunk_data, chunk_length);
    } else if (memcmp(header.type, PNG_CHUNK_pHYs, 4) == 0) {
        parse_png_phys(data, chunk_data, chunk_length);
    } else if (memcmp(header.type, PNG_CHUNK_gAMA, 4) == 0) {
        if (chunk_length >= 4) {
            memcpy(&data->gama, chunk_data, 4);
            uint32_t gamma = swap_uint32(data->gama.gamma);
            LANG_PRINT("[PNG decoder] Gamma value: %.5f\n", "[PNG解码器] 伽马值: %.5f\n", gamma / 100000.0);
        }
    } else if (memcmp(header.type, PNG_CHUNK_sRGB, 4) == 0) {
        if (chunk_length >= 1) {
            data->srgb.rendering_intent = chunk_data[0];
            if (data->srgb.rendering_intent < 4) {
                if (is_english_mode()) {
                    const char* intents[] = {"Perceptual", "Relative colorimetric", "Saturation", "Absolute colorimetric"};
                    printf("[PNG decoder] sRGB rendering intent: %s\n", intents[data->srgb.rendering_intent]);
                } else {
                    const char* intents[] = {"感知", "相对比色", "饱和度", "绝对比色"};
                    printf("[PNG解码器] sRGB渲染意图: %s\n", intents[data->srgb.rendering_intent]);
                }
            }
        }
    } else {
        LANG_PRINT("[PNG decoder] Unknown chunk type: %c%c%c%c\n",
                   "[PNG解码器] 未知块类型: %c%c%c%c\n",
                   header.type[0], header.type[1], header.type[2], header.type[3]);
    }

    return true;
}

// PNG解码函数
static size_t png_decoder_decode(Decoder* decoder, const uint8_t* data, size_t length,
                                   bool is_final, uint8_t* output_buffer, size_t output_capacity) {
    if (!decoder || !decoder->private_data || !data || length == 0) return 0;

    PngDecoderData* png_data = (PngDecoderData*)decoder->private_data;

    // 更新统计
    png_data->total_bytes += length;

    // 扩展缓冲区并存储数据
    expand_buffer(png_data, png_data->buffer_size + length, decoder->mem_category);
    if (png_data->buffer_capacity < png_data->buffer_size + length) {
        return 0;
    }

    memcpy(png_data->buffer + png_data->buffer_size, data, length);
    png_data->buffer_size += length;

    // 如果是第一次接收数据，检查PNG签名
    if (png_data->total_bytes == length && !png_data->seen_ihdr) {
        if (png_data->buffer_size >= PNG_SIGNATURE_SIZE) {
            if (!parse_png_signature(png_data, png_data->buffer, PNG_SIGNATURE_SIZE)) {
                LANG_PRINT_SIMPLE("[PNG decoder] Error: Invalid PNG file signature\n", "[PNG解码器] 错误：无效的PNG文件签名\n");
                return 0;
            }
            // 移除签名
            size_t remaining = png_data->buffer_size - PNG_SIGNATURE_SIZE;
            if (remaining > 0) {
                memmove(png_data->buffer, png_data->buffer + PNG_SIGNATURE_SIZE, remaining);
            }
            png_data->buffer_size = remaining;
        }
    }

    // 解析块
    size_t offset = 0;
    while (offset < png_data->buffer_size) {
        // 需要至少8字节来读取块头
        if (offset + 8 > png_data->buffer_size) {
            break;
        }

        // 读取块长度
        uint32_t chunk_length;
        memcpy(&chunk_length, png_data->buffer + offset, 4);
        chunk_length = swap_uint32(chunk_length);

        // 检查块是否完整
        size_t chunk_total_size = 12 + chunk_length; // 长度(4) + 类型(4) + 数据 + CRC(4)
        if (offset + chunk_total_size > png_data->buffer_size) {
            break;
        }

        // 解析块
        if (!parse_png_chunk(png_data, png_data->buffer + offset, chunk_total_size)) {
            break;
        }

        offset += chunk_total_size;
    }

    // 移除已处理的数据
    if (offset > 0) {
        size_t remaining = png_data->buffer_size - offset;
        if (remaining > 0) {
            memmove(png_data->buffer, png_data->buffer + offset, remaining);
        }
        png_data->buffer_size = remaining;
    }

    LANG_PRINT("[PNG decoder] Processed %zu bytes, total %zu bytes, chunks: %u, IDAT chunks: %u, total IDAT size: %u, is_final: %d\n",
               "[PNG解码器] 处理 %zu 字节，累计 %zu 字节，块数: %u，IDAT块: %u，总IDAT大小: %u，是否结束: %d\n",
               length, png_data->total_bytes, png_data->chunk_count,
               png_data->idat_count, png_data->total_idat_size, is_final);

    // 如果看到IEND块或is_final为true，返回解码数据
    if (is_final && png_data->seen_iend && png_data->width > 0 && png_data->height > 0) {
        // 模拟解码：生成简单的图像
        size_t image_size = png_data->width * png_data->height;
        if (png_data->has_alpha) {
            image_size *= 4; // RGBA
        } else if (!png_data->is_indexed) {
            image_size *= 3; // RGB
        }

        if (output_capacity >= image_size) {
            for (size_t i = 0; i < image_size && i < output_capacity; i++) {
                output_buffer[i] = (uint8_t)(i % 256); // 简单的测试模式
            }
            LANG_PRINT("[PNG decoder] Decoding completed, image dimensions: %dx%d, output size: %zu\n",
                       "[PNG解码器] 完成解码，图像尺寸: %dx%d，输出大小: %zu\n",
                       png_data->width, png_data->height, image_size);
            return image_size;
        }
    }

    return 0; // 流式处理中，等待更多数据
}

// 获取协议名称
static const char* png_decoder_get_protocol(Decoder* decoder) {
    if (!decoder || !decoder->private_data) return NULL;
    PngDecoderData* data = (PngDecoderData*)decoder->private_data;
    return data->protocol;
}

// 销毁解码器
static void png_decoder_destroy(Decoder* decoder) {
    if (!decoder) return;

    if (decoder->private_data) {
        PngDecoderData* data = (PngDecoderData*)decoder->private_data;
        DEC_FREE(decoder, data->buffer);
        DEC_FREE(decoder, data);
    }
    DEC_FREE(decoder, decoder);
}
