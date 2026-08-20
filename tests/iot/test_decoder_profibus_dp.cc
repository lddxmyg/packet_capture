#include <gtest/gtest.h>
extern "C" {
#include "decoders/iot/decoder_profibus_dp.h"
#include "decoder.h"
}

TEST(ProfibusDecoderTest, CreateAndDestroy) {
    Decoder* d = profibus_dp_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "profibus_dp");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

TEST(ProfibusDecoderTest, SD1ShortFrame) {
    Decoder* d = profibus_dp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t da = 0x02, sa = 0x01, fc = 0x49;
    uint8_t fcs = (da + sa + fc) & 0xFF;
    const uint8_t pkt[] = { 0x10, da, sa, fc, fcs, 0x16 };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

TEST(ProfibusDecoderTest, SD1BadFcsAnomaly) {
    Decoder* d = profibus_dp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = { 0x10, 0x02, 0x01, 0x49, 0xFF, 0x16 };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

TEST(ProfibusDecoderTest, SCShortAcknowledgement) {
    Decoder* d = profibus_dp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = { 0xE5 };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

TEST(ProfibusDecoderTest, SD4TokenFrame) {
    Decoder* d = profibus_dp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = { 0xDC, 0x02, 0x01 };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
