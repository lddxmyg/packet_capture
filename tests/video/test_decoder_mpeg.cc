#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/video/decoder_mpeg.h"
#include "decoder.h"
}

TEST(MpegDecoderTest, CreateAndDestroy) {
    Decoder* decoder = mpeg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "mpeg");
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);
    decoder_destroy(decoder);
}

TEST(MpegDecoderTest, PackHeaderParsing) {
    Decoder* decoder = mpeg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // MPEG Pack Header
    uint8_t pack_header[] = {
        0x00, 0x00, 0x01, 0xBA  // Pack start code
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, pack_header, sizeof(pack_header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}

TEST(MpegDecoderTest, InvalidStartCode) {
    Decoder* decoder = mpeg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t invalid_data[] = {0xFF, 0xFF, 0xFF, 0xFF};

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, invalid_data, sizeof(invalid_data),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}

TEST(MpegDecoderTest, ResetFunctionality) {
    Decoder* decoder = mpeg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    EXPECT_TRUE(decoder_init(decoder));

    uint8_t data[] = {0x00, 0x00, 0x01, 0xBA};
    uint8_t output[1024];
    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));

    decoder_reset(decoder);
    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));
    decoder_destroy(decoder);
}

TEST(MpegDecoderTest, MemoryManagement) {
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = mpeg_decoder_create();
        ASSERT_NE(decoder, nullptr);
        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

TEST(MpegDecoderTest, EdgeCases) {
    Decoder* decoder = mpeg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, nullptr, 0, false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    result = decoder_decode(nullptr, output, 10, false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}
