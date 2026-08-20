#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/image/decoder_jpeg.h"
#include "decoder.h"
}

// 测试JPEG解码器创建和销毁
TEST(JpegDecoderTest, CreateAndDestroy) {
    Decoder* decoder = jpeg_decoder_create();
    ASSERT_NE(decoder, nullptr);

    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "jpeg");

    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);

    decoder_destroy(decoder);
}

// 测试JPEG SOI标记解析
TEST(JpegDecoderTest, SOIMarkerParsing) {
    Decoder* decoder = jpeg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // JPEG SOI (Start of Image) 标记
    uint8_t jpeg_soi[] = {0xFF, 0xD8};

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, jpeg_soi, sizeof(jpeg_soi),
                                   false, output, sizeof(output));

    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试JPEG文件头（SOI + APP0）
TEST(JpegDecoderTest, JFIFHeaderParsing) {
    Decoder* decoder = jpeg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // JPEG文件头：SOI + APP0 (JFIF)
    uint8_t jpeg_header[] = {
        0xFF, 0xD8,              // SOI
        0xFF, 0xE0,              // APP0
        0x00, 0x10,              // 长度 (16字节)
        'J', 'F', 'I', 'F', 0x00, // JFIF标识
        0x01, 0x01,              // 版本 1.1
        0x00,                    // 密度单位
        0x00, 0x01,              // X密度
        0x00, 0x01,              // Y密度
        0x00, 0x00               // 缩略图尺寸
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, jpeg_header, sizeof(jpeg_header),
                                   false, output, sizeof(output));

    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试无效JPEG标记
TEST(JpegDecoderTest, InvalidMarker) {
    Decoder* decoder = jpeg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 无效的JPEG标记
    uint8_t invalid_data[] = {0x00, 0x00, 0x00, 0x00};

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, invalid_data, sizeof(invalid_data),
                                   false, output, sizeof(output));

    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试完整JPEG结构
TEST(JpegDecoderTest, CompleteJpegStructure) {
    Decoder* decoder = jpeg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 简化的JPEG结构
    uint8_t jpeg_data[256];
    size_t offset = 0;

    // SOI
    jpeg_data[offset++] = 0xFF;
    jpeg_data[offset++] = 0xD8;

    // APP0
    jpeg_data[offset++] = 0xFF;
    jpeg_data[offset++] = 0xE0;
    jpeg_data[offset++] = 0x00;
    jpeg_data[offset++] = 0x10;
    memcpy(jpeg_data + offset, "JFIF\0", 5);
    offset += 5;
    jpeg_data[offset++] = 0x01;
    jpeg_data[offset++] = 0x01;
    jpeg_data[offset++] = 0x00;
    jpeg_data[offset++] = 0x00;
    jpeg_data[offset++] = 0x01;
    jpeg_data[offset++] = 0x00;
    jpeg_data[offset++] = 0x01;
    jpeg_data[offset++] = 0x00;
    jpeg_data[offset++] = 0x00;

    // EOI
    jpeg_data[offset++] = 0xFF;
    jpeg_data[offset++] = 0xD9;

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, jpeg_data, offset,
                                   true, output, sizeof(output));

    decoder_destroy(decoder);
}

// 测试流式处理
TEST(JpegDecoderTest, StreamingProcessing) {
    Decoder* decoder = jpeg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t jpeg_data[] = {
        0xFF, 0xD8,  // SOI
        0xFF, 0xE0,  // APP0
        0x00, 0x10,
        'J', 'F', 'I', 'F', 0x00,
        0x01, 0x01, 0x00,
        0x00, 0x01, 0x00, 0x01,
        0x00, 0x00
    };

    uint8_t output[1024];
    size_t chunk_size = 5;
    size_t offset = 0;

    while (offset < sizeof(jpeg_data)) {
        size_t current_chunk = (offset + chunk_size > sizeof(jpeg_data)) ?
                               (sizeof(jpeg_data) - offset) : chunk_size;
        bool is_final = (offset + current_chunk >= sizeof(jpeg_data));

        decoder_decode(decoder, jpeg_data + offset, current_chunk,
                      is_final, output, sizeof(output));

        offset += current_chunk;
    }

    decoder_destroy(decoder);
}

// 测试解码器重置
TEST(JpegDecoderTest, ResetFunctionality) {
    Decoder* decoder = jpeg_decoder_create();
    ASSERT_NE(decoder, nullptr);

    EXPECT_TRUE(decoder_init(decoder));

    uint8_t data[] = {0xFF, 0xD8};
    uint8_t output[1024];
    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));

    decoder_reset(decoder);

    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));

    decoder_destroy(decoder);
}

// 测试内存管理
TEST(JpegDecoderTest, MemoryManagement) {
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = jpeg_decoder_create();
        ASSERT_NE(decoder, nullptr);

        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

// 测试边界情况
TEST(JpegDecoderTest, EdgeCases) {
    Decoder* decoder = jpeg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t output[1024];

    size_t result = decoder_decode(decoder, nullptr, 0, false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    result = decoder_decode(nullptr, output, 10, false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}
