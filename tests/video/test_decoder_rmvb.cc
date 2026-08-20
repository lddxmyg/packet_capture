#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/video/decoder_rmvb.h"
#include "decoder.h"
}

TEST(RmvbDecoderTest, CreateAndDestroy) {
    Decoder* decoder = rmvb_decoder_create();
    ASSERT_NE(decoder, nullptr);
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "rmvb");
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);
    decoder_destroy(decoder);
}

TEST(RmvbDecoderTest, RMFHeaderParsing) {
    Decoder* decoder = rmvb_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // RealMedia File Header
    uint8_t rmf_header[] = {
        '.', 'R', 'M', 'F',      // Signature
        0x00, 0x00, 0x00, 0x12,  // Size
        0x00, 0x00               // Version
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, rmf_header, sizeof(rmf_header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}

TEST(RmvbDecoderTest, InvalidSignature) {
    Decoder* decoder = rmvb_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t invalid_data[] = {'X', 'Y', 'Z', 'W'};

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, invalid_data, sizeof(invalid_data),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}

TEST(RmvbDecoderTest, ResetFunctionality) {
    Decoder* decoder = rmvb_decoder_create();
    ASSERT_NE(decoder, nullptr);
    EXPECT_TRUE(decoder_init(decoder));

    uint8_t data[] = {'.', 'R', 'M', 'F'};
    uint8_t output[1024];
    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));

    decoder_reset(decoder);
    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));
    decoder_destroy(decoder);
}

TEST(RmvbDecoderTest, MemoryManagement) {
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = rmvb_decoder_create();
        ASSERT_NE(decoder, nullptr);
        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

TEST(RmvbDecoderTest, EdgeCases) {
    Decoder* decoder = rmvb_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, nullptr, 0, false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    result = decoder_decode(nullptr, output, 10, false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}
