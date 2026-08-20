#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/video/decoder_webm.h"
#include "decoder.h"
}

TEST(WebmDecoderTest, CreateAndDestroy) {
    Decoder* decoder = webm_decoder_create();
    ASSERT_NE(decoder, nullptr);
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "webm");
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);
    decoder_destroy(decoder);
}

TEST(WebmDecoderTest, EBMLHeaderParsing) {
    Decoder* decoder = webm_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // EBML Header
    uint8_t ebml_header[] = {
        0x1A, 0x45, 0xDF, 0xA3  // EBML ID
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, ebml_header, sizeof(ebml_header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}

TEST(WebmDecoderTest, InvalidHeader) {
    Decoder* decoder = webm_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t invalid_data[] = {0x00, 0x00, 0x00, 0x00};

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, invalid_data, sizeof(invalid_data),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}

TEST(WebmDecoderTest, ResetFunctionality) {
    Decoder* decoder = webm_decoder_create();
    ASSERT_NE(decoder, nullptr);
    EXPECT_TRUE(decoder_init(decoder));

    uint8_t data[] = {0x1A, 0x45, 0xDF, 0xA3};
    uint8_t output[1024];
    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));

    decoder_reset(decoder);
    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));
    decoder_destroy(decoder);
}

TEST(WebmDecoderTest, MemoryManagement) {
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = webm_decoder_create();
        ASSERT_NE(decoder, nullptr);
        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

TEST(WebmDecoderTest, EdgeCases) {
    Decoder* decoder = webm_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, nullptr, 0, false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    result = decoder_decode(nullptr, output, 10, false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}
