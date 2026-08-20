#include <gtest/gtest.h>
extern "C" {
#include "decoders/iot/decoder_devicenet.h"
#include "decoder.h"
}

TEST(DevicenetDecoderTest, CreateAndDestroy) {
    Decoder* d = devicenet_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "devicenet");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

TEST(DevicenetDecoderTest, ExplicitMessage) {
    Decoder* d = devicenet_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0xC5, 0x07, 0x00, 0x00, /* CAN ID = 0x07C5 (4-byte LE) */
        0x06,             /* DLC = 6 */
        0x0E,             /* Service = Get Attribute Single */
        0x01, 0x00,       /* Class ID = 1 */
        0x01, 0x00,       /* Instance ID = 1 */
        0x01              /* Attribute ID = 1 */
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
