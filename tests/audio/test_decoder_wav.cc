#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/audio/decoder_wav.h"
#include "decoder.h"
}

TEST(WavDecoderTest, CreateAndDestroy) {
    Decoder* decoder = wav_decoder_create();
    ASSERT_NE(decoder, nullptr);
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "wav");
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);
    decoder_destroy(decoder);
}

TEST(WavDecoderTest, RIFFHeaderParsing) {
    Decoder* decoder = wav_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t wav_header[] = {
        'R', 'I', 'F', 'F',      // RIFF
        0x24, 0x00, 0x00, 0x00,  // 文件大小
        'W', 'A', 'V', 'E'       // WAVE
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, wav_header, sizeof(wav_header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}

TEST(WavDecoderTest, InvalidSignature) {
    Decoder* decoder = wav_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t invalid_header[] = {'X', 'Y', 'Z', 'W'};

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, invalid_header, sizeof(invalid_header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}

TEST(WavDecoderTest, ResetFunctionality) {
    Decoder* decoder = wav_decoder_create();
    ASSERT_NE(decoder, nullptr);
    EXPECT_TRUE(decoder_init(decoder));

    uint8_t data[] = {'R', 'I', 'F', 'F'};
    uint8_t output[1024];
    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));

    decoder_reset(decoder);
    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));
    decoder_destroy(decoder);
}

TEST(WavDecoderTest, MemoryManagement) {
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = wav_decoder_create();
        ASSERT_NE(decoder, nullptr);
        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

TEST(WavDecoderTest, EdgeCases) {
    Decoder* decoder = wav_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, nullptr, 0, false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    result = decoder_decode(nullptr, output, 10, false, output, sizeof(output));
    EXPECT_EQ(result, 0);
    decoder_destroy(decoder);
}
