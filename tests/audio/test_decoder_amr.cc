#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/audio/decoder_amr.h"
#include "decoder.h"
}

TEST(AmrDecoderTest, CreateAndDestroy) {
    Decoder* decoder = amr_decoder_create();
    ASSERT_NE(decoder, nullptr);
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "amr");
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);
    decoder_destroy(decoder);
}

TEST(AmrDecoderTest, AMRHeaderParsing) {
    Decoder* decoder = amr_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // AMR-NB 文件头
    const char* amr_header = "#!AMR\n";

    uint8_t output[1024];
    size_t result = decoder_decode(decoder,
                                   reinterpret_cast<const uint8_t*>(amr_header),
                                   strlen(amr_header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}

TEST(AmrDecoderTest, AMRWBHeaderParsing) {
    Decoder* decoder = amr_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // AMR-WB 文件头
    const char* amr_wb_header = "#!AMR-WB\n";

    uint8_t output[1024];
    size_t result = decoder_decode(decoder,
                                   reinterpret_cast<const uint8_t*>(amr_wb_header),
                                   strlen(amr_wb_header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}

TEST(AmrDecoderTest, InvalidHeader) {
    Decoder* decoder = amr_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    const char* invalid_header = "#!INVALID\n";

    uint8_t output[1024];
    size_t result = decoder_decode(decoder,
                                   reinterpret_cast<const uint8_t*>(invalid_header),
                                   strlen(invalid_header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}

TEST(AmrDecoderTest, ResetFunctionality) {
    Decoder* decoder = amr_decoder_create();
    ASSERT_NE(decoder, nullptr);
    EXPECT_TRUE(decoder_init(decoder));

    const char* data = "#!AMR\n";
    uint8_t output[1024];
    decoder_decode(decoder, reinterpret_cast<const uint8_t*>(data),
                  strlen(data), false, output, sizeof(output));

    decoder_reset(decoder);
    decoder_decode(decoder, reinterpret_cast<const uint8_t*>(data),
                  strlen(data), false, output, sizeof(output));
    decoder_destroy(decoder);
}

TEST(AmrDecoderTest, MemoryManagement) {
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = amr_decoder_create();
        ASSERT_NE(decoder, nullptr);
        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

TEST(AmrDecoderTest, EdgeCases) {
    Decoder* decoder = amr_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, nullptr, 0, false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    result = decoder_decode(nullptr, output, 10, false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}
