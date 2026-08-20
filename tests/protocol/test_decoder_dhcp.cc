#include <gtest/gtest.h>
extern "C" {
#include "decoders/protocol/decoder_dhcp.h"
#include "decoder.h"
}

// 辅助函数：构建最小DHCP数据包
static size_t build_dhcp_packet(uint8_t* buf, uint8_t op, uint32_t xid, uint8_t msg_type) {
    memset(buf, 0, 300);
    size_t offset = 0;
    buf[offset++] = op;        // op
    buf[offset++] = 1;         // htype (Ethernet)
    buf[offset++] = 6;         // hlen
    buf[offset++] = 0;         // hops
    // xid (big-endian)
    buf[offset++] = (xid >> 24) & 0xFF;
    buf[offset++] = (xid >> 16) & 0xFF;
    buf[offset++] = (xid >> 8) & 0xFF;
    buf[offset++] = xid & 0xFF;
    // secs, flags (4 bytes zeros)
    offset += 4;
    // ciaddr, yiaddr, siaddr, giaddr (16 bytes zeros)
    offset += 16;
    // chaddr (16 bytes, set MAC)
    buf[offset] = 0x00; buf[offset+1] = 0x11; buf[offset+2] = 0x22;
    buf[offset+3] = 0x33; buf[offset+4] = 0x44; buf[offset+5] = 0x55;
    offset += 16;
    // sname (64 bytes zeros)
    offset += 64;
    // file (128 bytes zeros)
    offset += 128;
    // magic cookie
    buf[offset++] = 0x63; buf[offset++] = 0x82; buf[offset++] = 0x53; buf[offset++] = 0x63;
    // Option 53: DHCP Message Type
    buf[offset++] = 53; buf[offset++] = 1; buf[offset++] = msg_type;
    // Option 255: End
    buf[offset++] = 255;
    return offset;
}

// 基础测试：创建和销毁
TEST(DhcpDecoderTest, CreateAndDestroy) {
    Decoder* d = dhcp_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "dhcp");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

// 测试：DHCP DISCOVER消息
TEST(DhcpDecoderTest, DiscoverMessage) {
    Decoder* d = dhcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t pkt[512];
    size_t len = build_dhcp_packet(pkt, 1, 0x12345678, 1);

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, len, true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：DHCP OFFER消息
TEST(DhcpDecoderTest, OfferMessage) {
    Decoder* d = dhcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t pkt[512];
    size_t len = build_dhcp_packet(pkt, 2, 0x12345678, 2);

    // 设置yiaddr为192.168.1.100
    pkt[16] = 192; pkt[17] = 168; pkt[18] = 1; pkt[19] = 100;

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, len, true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：DHCP REQUEST消息
TEST(DhcpDecoderTest, RequestMessage) {
    Decoder* d = dhcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t pkt[512];
    memset(pkt, 0, sizeof(pkt));
    size_t offset = 0;
    pkt[offset++] = 1;    // op: BOOTREQUEST
    pkt[offset++] = 1;    // htype
    pkt[offset++] = 6;    // hlen
    pkt[offset++] = 0;    // hops
    // xid
    pkt[offset++] = 0x00; pkt[offset++] = 0xAA;
    pkt[offset++] = 0xBB; pkt[offset++] = 0xCC;
    // secs, flags
    offset += 4;
    // ciaddr, yiaddr, siaddr, giaddr
    offset += 16;
    // chaddr
    pkt[offset] = 0x00; pkt[offset+1] = 0x11; pkt[offset+2] = 0x22;
    pkt[offset+3] = 0x33; pkt[offset+4] = 0x44; pkt[offset+5] = 0x55;
    offset += 16;
    // sname + file
    offset += 64 + 128;
    // magic cookie
    pkt[offset++] = 0x63; pkt[offset++] = 0x82;
    pkt[offset++] = 0x53; pkt[offset++] = 0x63;
    // Option 53: DHCP Message Type = REQUEST (3)
    pkt[offset++] = 53; pkt[offset++] = 1; pkt[offset++] = 3;
    // Option 50: Requested IP Address = 192.168.1.100
    pkt[offset++] = 50; pkt[offset++] = 4;
    pkt[offset++] = 192; pkt[offset++] = 168;
    pkt[offset++] = 1;   pkt[offset++] = 100;
    // Option 255: End
    pkt[offset++] = 255;

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, offset, true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：DHCP ACK消息
TEST(DhcpDecoderTest, AckMessage) {
    Decoder* d = dhcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t pkt[512];
    memset(pkt, 0, sizeof(pkt));
    size_t offset = 0;
    pkt[offset++] = 2;    // op: BOOTREPLY
    pkt[offset++] = 1;    // htype
    pkt[offset++] = 6;    // hlen
    pkt[offset++] = 0;    // hops
    // xid
    pkt[offset++] = 0x12; pkt[offset++] = 0x34;
    pkt[offset++] = 0x56; pkt[offset++] = 0x78;
    // secs, flags
    offset += 4;
    // ciaddr
    offset += 4;
    // yiaddr = 192.168.1.100
    pkt[offset++] = 192; pkt[offset++] = 168;
    pkt[offset++] = 1;   pkt[offset++] = 100;
    // siaddr, giaddr
    offset += 8;
    // chaddr
    pkt[offset] = 0x00; pkt[offset+1] = 0x11; pkt[offset+2] = 0x22;
    pkt[offset+3] = 0x33; pkt[offset+4] = 0x44; pkt[offset+5] = 0x55;
    offset += 16;
    // sname + file
    offset += 64 + 128;
    // magic cookie
    pkt[offset++] = 0x63; pkt[offset++] = 0x82;
    pkt[offset++] = 0x53; pkt[offset++] = 0x63;
    // Option 53: DHCP Message Type = ACK (5)
    pkt[offset++] = 53; pkt[offset++] = 1; pkt[offset++] = 5;
    // Option 51: IP Address Lease Time = 86400 (0x00015180)
    pkt[offset++] = 51; pkt[offset++] = 4;
    pkt[offset++] = 0x00; pkt[offset++] = 0x01;
    pkt[offset++] = 0x51; pkt[offset++] = 0x80;
    // Option 1: Subnet Mask = 255.255.255.0
    pkt[offset++] = 1; pkt[offset++] = 4;
    pkt[offset++] = 255; pkt[offset++] = 255;
    pkt[offset++] = 255; pkt[offset++] = 0;
    // Option 3: Router = 192.168.1.1
    pkt[offset++] = 3; pkt[offset++] = 4;
    pkt[offset++] = 192; pkt[offset++] = 168;
    pkt[offset++] = 1;   pkt[offset++] = 1;
    // Option 255: End
    pkt[offset++] = 255;

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, offset, true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：DHCP NAK消息
TEST(DhcpDecoderTest, NakMessage) {
    Decoder* d = dhcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t pkt[512];
    size_t len = build_dhcp_packet(pkt, 2, 0xDEADBEEF, 6);

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, len, true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：DHCP RELEASE消息
TEST(DhcpDecoderTest, ReleaseMessage) {
    Decoder* d = dhcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t pkt[512];
    size_t len = build_dhcp_packet(pkt, 1, 0xCAFEBABE, 7);

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, len, true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：带子网掩码、路由器和DNS选项
TEST(DhcpDecoderTest, WithSubnetAndRouter) {
    Decoder* d = dhcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t pkt[512];
    memset(pkt, 0, sizeof(pkt));
    size_t offset = 0;
    pkt[offset++] = 2;    // op: BOOTREPLY
    pkt[offset++] = 1;    // htype
    pkt[offset++] = 6;    // hlen
    pkt[offset++] = 0;    // hops
    // xid
    pkt[offset++] = 0xAA; pkt[offset++] = 0xBB;
    pkt[offset++] = 0xCC; pkt[offset++] = 0xDD;
    // secs, flags
    offset += 4;
    // ciaddr, yiaddr, siaddr, giaddr
    offset += 16;
    // chaddr
    pkt[offset] = 0x00; pkt[offset+1] = 0x11; pkt[offset+2] = 0x22;
    pkt[offset+3] = 0x33; pkt[offset+4] = 0x44; pkt[offset+5] = 0x55;
    offset += 16;
    // sname + file
    offset += 64 + 128;
    // magic cookie
    pkt[offset++] = 0x63; pkt[offset++] = 0x82;
    pkt[offset++] = 0x53; pkt[offset++] = 0x63;
    // Option 53: DHCP Message Type = OFFER (2)
    pkt[offset++] = 53; pkt[offset++] = 1; pkt[offset++] = 2;
    // Option 1: Subnet Mask = 255.255.255.0
    pkt[offset++] = 1; pkt[offset++] = 4;
    pkt[offset++] = 255; pkt[offset++] = 255;
    pkt[offset++] = 255; pkt[offset++] = 0;
    // Option 3: Router = 10.0.0.1
    pkt[offset++] = 3; pkt[offset++] = 4;
    pkt[offset++] = 10;  pkt[offset++] = 0;
    pkt[offset++] = 0;   pkt[offset++] = 1;
    // Option 6: DNS Server = 8.8.8.8
    pkt[offset++] = 6; pkt[offset++] = 4;
    pkt[offset++] = 8;   pkt[offset++] = 8;
    pkt[offset++] = 8;   pkt[offset++] = 8;
    // Option 255: End
    pkt[offset++] = 255;

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, offset, true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：流式解析
TEST(DhcpDecoderTest, StreamingParse) {
    Decoder* d = dhcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t pkt[512];
    size_t len = build_dhcp_packet(pkt, 1, 0x11223344, 1);

    uint8_t out[2048] = {0};

    // 分段发送：前半部分
    size_t half = len / 2;
    size_t n1 = d->decode(d, pkt, half, false, out, sizeof(out));
    EXPECT_EQ(n1, 0u);

    // 分段发送：后半部分
    size_t n2 = d->decode(d, pkt + half, len - half, true, out, sizeof(out));
    EXPECT_EQ(n2, 0u);

    decoder_destroy(d);
}

// 测试：重置功能
TEST(DhcpDecoderTest, ResetDecoder) {
    Decoder* d = dhcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 发送部分数据
    const uint8_t part[] = {0x01, 0x01, 0x06, 0x00, 0x12, 0x34, 0x56, 0x78};
    uint8_t out[2048] = {0};
    d->decode(d, part, sizeof(part), false, out, sizeof(out));

    // 重置
    d->reset(d);

    // 发送完整DHCP DISCOVER
    uint8_t pkt[512];
    size_t len = build_dhcp_packet(pkt, 1, 0x87654321, 1);
    size_t n = d->decode(d, pkt, len, true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
