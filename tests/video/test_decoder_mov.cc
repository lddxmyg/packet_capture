#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/video/decoder_mov.h"
#include "decoder.h"
}

TEST(MovDecoderTest, CreateAndDestroy) {
    Decoder* decoder = mov_decoder_create();
    ASSERT_NE(decoder, nullptr);
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "mov");
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);
    decoder_destroy(decoder);
}

TEST(MovDecoderTest, FtypBoxParsing) {
    Decoder* decoder = mov_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // ftyp box
    uint8_t ftyp_box[] = {
        0x00, 0x00, 0x00, 0x14,  // box size (20 bytes)
        'f', 't', 'y', 'p',       // box type
        'q', 't', ' ', ' ',       // major brand
        0x00, 0x00, 0x00, 0x00,  // minor version
        'q', 't', ' ', ' '        // compatible brand
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, ftyp_box, sizeof(ftyp_box),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}

TEST(MovDecoderTest, InvalidBox) {
    Decoder* decoder = mov_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t invalid_data[] = {0x00, 0x00, 0x00, 0x00};

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, invalid_data, sizeof(invalid_data),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}

TEST(MovDecoderTest, ResetFunctionality) {
    Decoder* decoder = mov_decoder_create();
    ASSERT_NE(decoder, nullptr);
    EXPECT_TRUE(decoder_init(decoder));

    uint8_t data[] = {0x00, 0x00, 0x00, 0x14, 'f', 't', 'y', 'p'};
    uint8_t output[1024];
    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));

    decoder_reset(decoder);
    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));
    decoder_destroy(decoder);
}

TEST(MovDecoderTest, MemoryManagement) {
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = mov_decoder_create();
        ASSERT_NE(decoder, nullptr);
        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

TEST(MovDecoderTest, EdgeCases) {
    Decoder* decoder = mov_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, nullptr, 0, false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    result = decoder_decode(nullptr, output, 10, false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}
