#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/image/decoder_webp.h"
#include "decoder.h"
}

TEST(WebpDecoderTest, CreateAndDestroy) {
    Decoder* decoder = webp_decoder_create();
    ASSERT_NE(decoder, nullptr);
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "webp");
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);
    decoder_destroy(decoder);
}

TEST(WebpDecoderTest, RIFFHeaderParsing) {
    Decoder* decoder = webp_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t webp_header[] = {
        'R', 'I', 'F', 'F',      // RIFF
        0x00, 0x00, 0x00, 0x00,  // 文件大小
        'W', 'E', 'B', 'P'       // WEBP
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, webp_header, sizeof(webp_header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}

TEST(WebpDecoderTest, InvalidSignature) {
    Decoder* decoder = webp_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t invalid_header[] = {'X', 'Y', 'Z', 'W'};

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, invalid_header, sizeof(invalid_header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}

TEST(WebpDecoderTest, StreamingProcessing) {
    Decoder* decoder = webp_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t webp_data[] = {
        'R', 'I', 'F', 'F',
        0x20, 0x00, 0x00, 0x00,
        'W', 'E', 'B', 'P'
    };

    uint8_t output[1024];
    size_t chunk_size = 4;
    size_t offset = 0;

    while (offset < sizeof(webp_data)) {
        size_t current_chunk = (offset + chunk_size > sizeof(webp_data)) ?
                               (sizeof(webp_data) - offset) : chunk_size;
        bool is_final = (offset + current_chunk >= sizeof(webp_data));

        decoder_decode(decoder, webp_data + offset, current_chunk,
                      is_final, output, sizeof(output));
        offset += current_chunk;
    }

    decoder_destroy(decoder);
}

TEST(WebpDecoderTest, ResetFunctionality) {
    Decoder* decoder = webp_decoder_create();
    ASSERT_NE(decoder, nullptr);
    EXPECT_TRUE(decoder_init(decoder));

    uint8_t data[] = {'R', 'I', 'F', 'F'};
    uint8_t output[1024];
    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));

    decoder_reset(decoder);
    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));
    decoder_destroy(decoder);
}

TEST(WebpDecoderTest, MemoryManagement) {
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = webp_decoder_create();
        ASSERT_NE(decoder, nullptr);
        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

TEST(WebpDecoderTest, EdgeCases) {
    Decoder* decoder = webp_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, nullptr, 0, false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    result = decoder_decode(nullptr, output, 10, false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}
