#include <gtest/gtest.h>
extern "C" {
#include "decoders/iot/decoder_opcua.h"
#include "decoder.h"
}

TEST(OpcuaDecoderTest, CreateAndDestroy) {
    Decoder* d = opcua_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "opcua");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

TEST(OpcuaDecoderTest, HelloMessage) {
    Decoder* d = opcua_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        'H','E','L','F',
        0x24, 0x00, 0x00, 0x00,   /* MessageSize = 36 */
        0x00, 0x00, 0x00, 0x00,   /* Protocol Version */
        0x00, 0x00, 0x01, 0x00,   /* Recv Buffer */
        0x00, 0x00, 0x01, 0x00,   /* Send Buffer */
        0x00, 0x00, 0x00, 0x00,   /* Max Message */
        0x00, 0x00, 0x00, 0x00,   /* Max Chunk */
        0x04, 0x00, 0x00, 0x00,   /* URL length = 4 */
        't','e','s','t'           /* URL */
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

TEST(OpcuaDecoderTest, ErrorMessageAnomaly) {
    Decoder* d = opcua_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        'E','R','R','F',
        0x10, 0x00, 0x00, 0x00,   /* MessageSize = 16 */
        0x01, 0x00, 0x00, 0x80,   /* Error code */
        0xFF, 0xFF, 0xFF, 0xFF    /* Reason = null string */
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
