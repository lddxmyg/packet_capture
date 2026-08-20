#include <gtest/gtest.h>
extern "C" {
#include "decoders/iot/decoder_ethercat.h"
#include "decoder.h"
}

TEST(EthercatDecoderTest, CreateAndDestroy) {
    Decoder* d = ethercat_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "ethercat");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

TEST(EthercatDecoderTest, SingleDatagram) {
    Decoder* d = ethercat_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x0E, 0x10,       /* Header LE: ec_len=14, type=1 */
        0x0A, 0x00,       /* Cmd=LRD, Idx=0 */
        0x01, 0x00,       /* ADP */
        0x00, 0x00,       /* ADO */
        0x02, 0x00,       /* Len=2, M=0 */
        0x00, 0x00,       /* IRQ */
        0xAA, 0xBB,       /* Data */
        0x01, 0x00        /* WKC = 1 */
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
