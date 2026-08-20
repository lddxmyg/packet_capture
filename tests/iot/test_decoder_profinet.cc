#include <gtest/gtest.h>
extern "C" {
#include "decoders/iot/decoder_profinet.h"
#include "decoder.h"
}

TEST(ProfinetDecoderTest, CreateAndDestroy) {
    Decoder* d = profinet_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "profinet");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

TEST(ProfinetDecoderTest, DcpIdentify) {
    Decoder* d = profinet_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0xFE, 0xFE,       /* FrameID: DCP Identify Multicast */
        0x05,             /* ServiceID: Identify */
        0x00,             /* ServiceType: Request */
        0x00,0x00,0x00,0x01, /* XID */
        0x00, 0x02,       /* Response Delay */
        0x00, 0x00        /* Data Length = 0 */
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
