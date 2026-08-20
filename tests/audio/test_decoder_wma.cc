#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/audio/decoder_wma.h"
#include "decoder.h"
}

TEST(WmaDecoderTest, CreateAndDestroy) {
    Decoder* decoder = wma_decoder_create();
    ASSERT_NE(decoder, nullptr);
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "wma");
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);
    decoder_destroy(decoder);
}

TEST(WmaDecoderTest, ASFHeaderParsing) {
    Decoder* decoder = wma_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // ASF 文件头 GUID
    uint8_t asf_header[] = {
        0x30, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11,
        0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, asf_header, sizeof(asf_header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}

TEST(WmaDecoderTest, InvalidHeader) {
    Decoder* decoder = wma_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t invalid_header[] = {0x00, 0x00, 0x00, 0x00};

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, invalid_header, sizeof(invalid_header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}

TEST(WmaDecoderTest, ResetFunctionality) {
    Decoder* decoder = wma_decoder_create();
    ASSERT_NE(decoder, nullptr);
    EXPECT_TRUE(decoder_init(decoder));

    uint8_t data[] = {0x30, 0x26, 0xB2, 0x75};
    uint8_t output[1024];
    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));

    decoder_reset(decoder);
    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));
    decoder_destroy(decoder);
}

TEST(WmaDecoderTest, MemoryManagement) {
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = wma_decoder_create();
        ASSERT_NE(decoder, nullptr);
        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

TEST(WmaDecoderTest, EdgeCases) {
    Decoder* decoder = wma_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, nullptr, 0, false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    result = decoder_decode(nullptr, output, 10, false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}
