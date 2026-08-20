#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/image/decoder_bmp.h"
#include "decoder.h"
}

TEST(BmpDecoderTest, CreateAndDestroy) {
    Decoder* decoder = bmp_decoder_create();
    ASSERT_NE(decoder, nullptr);

    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "bmp");

    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);
    decoder_destroy(decoder);
}

TEST(BmpDecoderTest, BMPHeaderParsing) {
    Decoder* decoder = bmp_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // BMP文件头
    uint8_t bmp_header[] = {
        'B', 'M',                // 签名
        0x36, 0x00, 0x00, 0x00,  // 文件大小
        0x00, 0x00,              // 保留
        0x00, 0x00,              // 保留
        0x36, 0x00, 0x00, 0x00   // 数据偏移
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, bmp_header, sizeof(bmp_header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

TEST(BmpDecoderTest, InvalidSignature) {
    Decoder* decoder = bmp_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t invalid_header[] = {'X', 'Y', 0x00, 0x00};

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, invalid_header, sizeof(invalid_header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

TEST(BmpDecoderTest, StreamingProcessing) {
    Decoder* decoder = bmp_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t bmp_data[] = {
        'B', 'M',
        0x36, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00,
        0x36, 0x00, 0x00, 0x00
    };

    uint8_t output[1024];
    size_t chunk_size = 4;
    size_t offset = 0;

    while (offset < sizeof(bmp_data)) {
        size_t current_chunk = (offset + chunk_size > sizeof(bmp_data)) ?
                               (sizeof(bmp_data) - offset) : chunk_size;
        bool is_final = (offset + current_chunk >= sizeof(bmp_data));

        decoder_decode(decoder, bmp_data + offset, current_chunk,
                      is_final, output, sizeof(output));
        offset += current_chunk;
    }

    decoder_destroy(decoder);
}

TEST(BmpDecoderTest, ResetFunctionality) {
    Decoder* decoder = bmp_decoder_create();
    ASSERT_NE(decoder, nullptr);

    EXPECT_TRUE(decoder_init(decoder));

    uint8_t data[] = {'B', 'M', 0x00, 0x00};
    uint8_t output[1024];
    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));

    decoder_reset(decoder);
    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));

    decoder_destroy(decoder);
}

TEST(BmpDecoderTest, MemoryManagement) {
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = bmp_decoder_create();
        ASSERT_NE(decoder, nullptr);
        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

TEST(BmpDecoderTest, EdgeCases) {
    Decoder* decoder = bmp_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t output[1024];

    size_t result = decoder_decode(decoder, nullptr, 0, false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    result = decoder_decode(nullptr, output, 10, false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}
