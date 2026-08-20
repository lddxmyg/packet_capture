#include <gtest/gtest.h>
extern "C" {
#include "decoders/iot/decoder_cc_link.h"
#include "decoder.h"
}

TEST(CcLinkDecoderTest, CreateAndDestroy) {
    Decoder* d = cc_link_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "cc_link");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

TEST(CcLinkDecoderTest, CyclicRequest) {
    Decoder* d = cc_link_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        'C','C','L','K',  /* Magic */
        0x01,             /* Protocol Version */
        0x01,             /* Frame type: Cyclic Request */
        0x00, 0x00,       /* Sequence number (BE) */
        0x00, 0x04,       /* Payload length = 4 (BE) */
        0x00,             /* Station type */
        0x00,             /* Station number */
        0x01, 0x02, 0x03, 0x04  /* Payload data */
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
