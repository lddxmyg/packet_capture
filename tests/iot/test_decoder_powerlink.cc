#include <gtest/gtest.h>
extern "C" {
#include "decoders/iot/decoder_powerlink.h"
#include "decoder.h"
}

TEST(PowerlinkDecoderTest, CreateAndDestroy) {
    Decoder* d = powerlink_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "powerlink");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

TEST(PowerlinkDecoderTest, SoCBroadcastAnomaly) {
    Decoder* d = powerlink_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x01,             /* SoC */
        0xFF,             /* Destination = broadcast */
        0x01,             /* Source = 1 (MN) */
        0x00,             /* Flags */
        0x00, 0x10, 0x00, 0x00  /* Net time */
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
