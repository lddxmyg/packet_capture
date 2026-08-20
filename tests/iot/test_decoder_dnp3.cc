#include <gtest/gtest.h>
extern "C" {
#include "decoders/iot/decoder_dnp3.h"
#include "decoder.h"
}

TEST(Dnp3DecoderTest, CreateAndDestroy) {
    Decoder* d = dnp3_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "dnp3");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

TEST(Dnp3DecoderTest, ReadRequest) {
    Decoder* d = dnp3_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x05, 0x64,       /* Start bytes */
        0x08,             /* Length = 8 (ctrl+dest+src + 3 bytes user data) */
        0xC4,             /* Link Ctrl */
        0x01, 0x00,       /* Dest = 1 */
        0x03, 0x00,       /* Src = 3 */
        0x49, 0x21,       /* CRC (link header) */
        0xC0,             /* Transport: FIR=1 FIN=1 SEQ=0 */
        0xC1,             /* App Ctrl */
        0x01,             /* FC = Read */
        0x00, 0x00        /* CRC placeholder */
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_GT(n, 0u);

    decoder_destroy(d);
}

TEST(Dnp3DecoderTest, DirectOperateAnomaly) {
    Decoder* d = dnp3_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x05, 0x64,
        0x08, 0xC4,
        0x01, 0x00, 0x03, 0x00,
        0x49, 0x21,
        0xC0, 0xC2,
        0x05,             /* FC = Direct Operate */
        0x00, 0x00
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_GT(n, 0u);
    EXPECT_NE(strstr((char*)out, "[ANOMALY]"), nullptr);

    decoder_destroy(d);
}
