#include <gtest/gtest.h>
extern "C" {
#include "decoders/iot/decoder_canopen.h"
#include "decoder.h"
}

TEST(CanopenDecoderTest, CreateAndDestroy) {
    Decoder* d = canopen_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "canopen");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

TEST(CanopenDecoderTest, NmtStartRemoteNode) {
    Decoder* d = canopen_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x00, 0x00, 0x00, 0x00, /* COB-ID = 0x000 (NMT) */
        0x02,                   /* DLC = 2 */
        0x01, 0x05              /* Start Remote Node, Node 5 */
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

TEST(CanopenDecoderTest, NmtResetApplicationAnomaly) {
    Decoder* d = canopen_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x00, 0x00, 0x00, 0x00, /* COB-ID = 0x000 (NMT) */
        0x02,                   /* DLC = 2 */
        0x81, 0x00              /* Reset Application, all nodes */
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
