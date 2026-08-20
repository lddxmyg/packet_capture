#include <gtest/gtest.h>
extern "C" {
#include "decoders/iot/decoder_ethernet_ip.h"
#include "decoder.h"
}

TEST(EthernetIpDecoderTest, CreateAndDestroy) {
    Decoder* d = ethernet_ip_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "ethernet_ip");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

TEST(EthernetIpDecoderTest, RegisterSession) {
    Decoder* d = ethernet_ip_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x65, 0x00,                     /* Command: Register Session */
        0x04, 0x00,                     /* Length: 4 */
        0x00,0x00,0x00,0x00,           /* Session Handle */
        0x00,0x00,0x00,0x00,           /* Status */
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, /* Sender Context */
        0x00,0x00,0x00,0x00,           /* Options */
        0x01, 0x00,                     /* Protocol Version */
        0x00, 0x00                      /* Options */
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
