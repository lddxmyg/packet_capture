#include <gtest/gtest.h>
extern "C" {
#include "protocol_dispatcher.h"
#include "packet_capture.h"
#include "decoders/protocol/decoder_dns.h"
}

// ============================================================
// packet_parse_ethernet 测试
// ============================================================

// 构建一个最小的 Ethernet + IPv4 + UDP + DNS 帧
static void build_eth_udp_frame(uint8_t* buf, size_t* len,
                                uint32_t src_ip, uint16_t src_port,
                                uint32_t dst_ip, uint16_t dst_port,
                                const uint8_t* payload, size_t payload_len) {
    size_t offset = 0;

    // Ethernet header (14 bytes)
    memset(buf + offset, 0xAA, 6);  // dst mac
    offset += 6;
    memset(buf + offset, 0xBB, 6);  // src mac
    offset += 6;
    buf[offset++] = 0x08;  // EtherType = IPv4
    buf[offset++] = 0x00;

    // IPv4 header (20 bytes, no options)
    size_t ip_start = offset;
    buf[offset++] = 0x45;  // version=4, ihl=5
    buf[offset++] = 0x00;  // tos
    uint16_t total_len = (uint16_t)(20 + 8 + payload_len);
    buf[offset++] = (uint8_t)(total_len >> 8);
    buf[offset++] = (uint8_t)(total_len & 0xFF);
    buf[offset++] = 0x00; buf[offset++] = 0x00;  // identification
    buf[offset++] = 0x00; buf[offset++] = 0x00;  // flags+offset
    buf[offset++] = 0x40;  // ttl=64
    buf[offset++] = 17;    // protocol=UDP
    buf[offset++] = 0x00; buf[offset++] = 0x00;  // checksum (skip)
    // src_ip (network byte order)
    buf[offset++] = (uint8_t)(src_ip >> 24);
    buf[offset++] = (uint8_t)(src_ip >> 16);
    buf[offset++] = (uint8_t)(src_ip >> 8);
    buf[offset++] = (uint8_t)(src_ip);
    // dst_ip
    buf[offset++] = (uint8_t)(dst_ip >> 24);
    buf[offset++] = (uint8_t)(dst_ip >> 16);
    buf[offset++] = (uint8_t)(dst_ip >> 8);
    buf[offset++] = (uint8_t)(dst_ip);

    // UDP header (8 bytes)
    buf[offset++] = (uint8_t)(src_port >> 8);
    buf[offset++] = (uint8_t)(src_port & 0xFF);
    buf[offset++] = (uint8_t)(dst_port >> 8);
    buf[offset++] = (uint8_t)(dst_port & 0xFF);
    uint16_t udp_len = (uint16_t)(8 + payload_len);
    buf[offset++] = (uint8_t)(udp_len >> 8);
    buf[offset++] = (uint8_t)(udp_len & 0xFF);
    buf[offset++] = 0x00; buf[offset++] = 0x00;  // checksum

    // Payload
    if (payload && payload_len > 0) {
        memcpy(buf + offset, payload, payload_len);
        offset += payload_len;
    }

    *len = offset;
}

TEST(PacketParseTest, ParseUdpFrame) {
    // DNS查询 payload
    uint8_t dns_payload[] = {
        0x12, 0x34, 0x01, 0x00, 0x00, 0x01, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x03, 'w', 'w', 'w',
        0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e',
        0x03, 'c', 'o', 'm', 0x00, 0x00, 0x01, 0x00, 0x01
    };

    uint8_t frame[512];
    size_t frame_len;
    build_eth_udp_frame(frame, &frame_len,
                        0x0A000001, 12345,
                        0x0A000002, 53,
                        dns_payload, sizeof(dns_payload));

    CapturedPacket pkt;
    ASSERT_TRUE(packet_parse_ethernet(frame, frame_len, &pkt));

    EXPECT_EQ(pkt.src_ip, 0x0A000001u);
    EXPECT_EQ(pkt.dst_ip, 0x0A000002u);
    EXPECT_EQ(pkt.src_port, 12345u);
    EXPECT_EQ(pkt.dst_port, 53u);
    EXPECT_EQ(pkt.ip_protocol, 17u);  // UDP
    EXPECT_EQ(pkt.payload_length, sizeof(dns_payload));
    EXPECT_EQ(memcmp(pkt.payload, dns_payload, sizeof(dns_payload)), 0);
}

TEST(PacketParseTest, RejectTooShort) {
    uint8_t buf[10] = {0};
    CapturedPacket pkt;
    EXPECT_FALSE(packet_parse_ethernet(buf, sizeof(buf), &pkt));
}

TEST(PacketParseTest, RejectNonIp) {
    uint8_t frame[64];
    memset(frame, 0, sizeof(frame));
    // EtherType = ARP (0x0806)
    frame[12] = 0x08;
    frame[13] = 0x06;

    CapturedPacket pkt;
    EXPECT_FALSE(packet_parse_ethernet(frame, sizeof(frame), &pkt));
}

// ============================================================
// TCP帧解析测试
// ============================================================

static void build_eth_tcp_frame(uint8_t* buf, size_t* len,
                                uint32_t src_ip, uint16_t src_port,
                                uint32_t dst_ip, uint16_t dst_port,
                                const uint8_t* payload, size_t payload_len) {
    size_t offset = 0;

    // Ethernet header
    memset(buf + offset, 0xAA, 6); offset += 6;
    memset(buf + offset, 0xBB, 6); offset += 6;
    buf[offset++] = 0x08; buf[offset++] = 0x00;

    // IPv4 header (20 bytes)
    buf[offset++] = 0x45;  // ver=4, ihl=5
    buf[offset++] = 0x00;
    uint16_t total_len = (uint16_t)(20 + 20 + payload_len);
    buf[offset++] = (uint8_t)(total_len >> 8);
    buf[offset++] = (uint8_t)(total_len & 0xFF);
    buf[offset++] = 0x00; buf[offset++] = 0x00;
    buf[offset++] = 0x00; buf[offset++] = 0x00;
    buf[offset++] = 0x40;  // ttl
    buf[offset++] = 6;     // protocol=TCP
    buf[offset++] = 0x00; buf[offset++] = 0x00;
    buf[offset++] = (uint8_t)(src_ip >> 24);
    buf[offset++] = (uint8_t)(src_ip >> 16);
    buf[offset++] = (uint8_t)(src_ip >> 8);
    buf[offset++] = (uint8_t)(src_ip);
    buf[offset++] = (uint8_t)(dst_ip >> 24);
    buf[offset++] = (uint8_t)(dst_ip >> 16);
    buf[offset++] = (uint8_t)(dst_ip >> 8);
    buf[offset++] = (uint8_t)(dst_ip);

    // TCP header (20 bytes, data_offset=5)
    buf[offset++] = (uint8_t)(src_port >> 8);
    buf[offset++] = (uint8_t)(src_port & 0xFF);
    buf[offset++] = (uint8_t)(dst_port >> 8);
    buf[offset++] = (uint8_t)(dst_port & 0xFF);
    buf[offset++] = 0x00; buf[offset++] = 0x00;
    buf[offset++] = 0x00; buf[offset++] = 0x01;  // seq
    buf[offset++] = 0x00; buf[offset++] = 0x00;
    buf[offset++] = 0x00; buf[offset++] = 0x00;  // ack
    buf[offset++] = 0x50;  // data_offset=5 (20 bytes)
    buf[offset++] = 0x18;  // flags: PSH+ACK
    buf[offset++] = 0xFF; buf[offset++] = 0xFF;  // window
    buf[offset++] = 0x00; buf[offset++] = 0x00;  // checksum
    buf[offset++] = 0x00; buf[offset++] = 0x00;  // urgent

    if (payload && payload_len > 0) {
        memcpy(buf + offset, payload, payload_len);
        offset += payload_len;
    }

    *len = offset;
}

TEST(PacketParseTest, ParseTcpFrame) {
    uint8_t http_data[] = "GET / HTTP/1.1\r\nHost: example.com\r\n\r\n";

    uint8_t frame[512];
    size_t frame_len;
    build_eth_tcp_frame(frame, &frame_len,
                        0xC0A80001, 54321,
                        0xC0A80002, 80,
                        http_data, sizeof(http_data) - 1);

    CapturedPacket pkt;
    ASSERT_TRUE(packet_parse_ethernet(frame, frame_len, &pkt));

    EXPECT_EQ(pkt.src_ip, 0xC0A80001u);
    EXPECT_EQ(pkt.dst_ip, 0xC0A80002u);
    EXPECT_EQ(pkt.src_port, 54321u);
    EXPECT_EQ(pkt.dst_port, 80u);
    EXPECT_EQ(pkt.ip_protocol, 6u);  // TCP
    EXPECT_EQ(pkt.payload_length, sizeof(http_data) - 1);
}

// ============================================================
// ProtocolDispatcher 测试
// ============================================================

TEST(ProtocolDispatcherTest, CreateAndDestroy) {
    ProtocolDispatcher* disp = protocol_dispatcher_create();
    ASSERT_NE(disp, nullptr);
    protocol_dispatcher_destroy(disp);
}

TEST(ProtocolDispatcherTest, RegisterAndLookup) {
    ProtocolDispatcher* disp = protocol_dispatcher_create();
    ASSERT_NE(disp, nullptr);

    EXPECT_TRUE(protocol_dispatcher_register(
        disp, 53, "dns", dns_decoder_create, dns_get_transaction_id));

    EXPECT_STREQ(protocol_dispatcher_lookup(disp, 53), "dns");
    EXPECT_EQ(protocol_dispatcher_lookup(disp, 9999), nullptr);

    protocol_dispatcher_destroy(disp);
}

TEST(ProtocolDispatcherTest, DispatchDnsPacket) {
    ProtocolDispatcher* disp = protocol_dispatcher_create();
    ASSERT_NE(disp, nullptr);

    EXPECT_TRUE(protocol_dispatcher_register(
        disp, 53, "dns", dns_decoder_create, dns_get_transaction_id));

    // 构造CapturedPacket (模拟已解析的包)
    uint8_t dns_query[] = {
        0x12, 0x34, 0x01, 0x00, 0x00, 0x01, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x03, 'w', 'w', 'w',
        0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e',
        0x03, 'c', 'o', 'm', 0x00, 0x00, 0x01, 0x00, 0x01
    };

    CapturedPacket pkt = {};
    pkt.src_ip = 0x0A000001;
    pkt.dst_ip = 0x0A000002;
    pkt.src_port = 12345;
    pkt.dst_port = 53;
    pkt.ip_protocol = 17;
    pkt.payload = dns_query;
    pkt.payload_length = sizeof(dns_query);

    const char* proto = protocol_dispatcher_dispatch(disp, &pkt);
    EXPECT_STREQ(proto, "dns");

    // 验证会话已创建
    SessionManager* mgr = protocol_dispatcher_get_session_manager(disp);
    EXPECT_EQ(session_manager_session_count(mgr), 1u);

    protocol_dispatcher_destroy(disp);
}

TEST(ProtocolDispatcherTest, DispatchBySourcePort) {
    // 响应包: src_port=53, dst_port=随机
    ProtocolDispatcher* disp = protocol_dispatcher_create();
    ASSERT_NE(disp, nullptr);

    EXPECT_TRUE(protocol_dispatcher_register(
        disp, 53, "dns", dns_decoder_create, dns_get_transaction_id));

    uint8_t dns_resp[] = {
        0x12, 0x34, 0x81, 0x80, 0x00, 0x01, 0x00, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x03, 'w', 'w', 'w',
        0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e',
        0x03, 'c', 'o', 'm', 0x00, 0x00, 0x01, 0x00, 0x01,
        0xC0, 0x0C, 0x00, 0x01, 0x00, 0x01,
        0x00, 0x00, 0x0E, 0x10, 0x00, 0x04,
        0x5D, 0xB8, 0xD8, 0x22
    };

    CapturedPacket pkt = {};
    pkt.src_ip = 0x0A000002;
    pkt.dst_ip = 0x0A000001;
    pkt.src_port = 53;       // 源端口是知名端口
    pkt.dst_port = 12345;
    pkt.ip_protocol = 17;
    pkt.payload = dns_resp;
    pkt.payload_length = sizeof(dns_resp);

    const char* proto = protocol_dispatcher_dispatch(disp, &pkt);
    EXPECT_STREQ(proto, "dns");

    protocol_dispatcher_destroy(disp);
}

TEST(ProtocolDispatcherTest, UnknownPortReturnsNull) {
    ProtocolDispatcher* disp = protocol_dispatcher_create();
    ASSERT_NE(disp, nullptr);

    uint8_t data[] = {0x01, 0x02, 0x03};
    CapturedPacket pkt = {};
    pkt.src_ip = 0x0A000001;
    pkt.dst_ip = 0x0A000002;
    pkt.src_port = 55555;
    pkt.dst_port = 44444;
    pkt.ip_protocol = 6;
    pkt.payload = data;
    pkt.payload_length = sizeof(data);

    EXPECT_EQ(protocol_dispatcher_dispatch(disp, &pkt), nullptr);

    protocol_dispatcher_destroy(disp);
}

TEST(ProtocolDispatcherTest, RegisterDefaultsAndLookup) {
    ProtocolDispatcher* disp = protocol_dispatcher_create();
    ASSERT_NE(disp, nullptr);

    protocol_dispatcher_register_defaults(disp);

    EXPECT_STREQ(protocol_dispatcher_lookup(disp, 53), "dns");
    EXPECT_STREQ(protocol_dispatcher_lookup(disp, 80), "http");
    EXPECT_STREQ(protocol_dispatcher_lookup(disp, 22), "ssh");
    EXPECT_EQ(protocol_dispatcher_lookup(disp, 443), nullptr); // TLS decoder removed; 443 no longer mapped
    EXPECT_STREQ(protocol_dispatcher_lookup(disp, 21), "ftp");
    EXPECT_STREQ(protocol_dispatcher_lookup(disp, 25), "smtp");
    EXPECT_STREQ(protocol_dispatcher_lookup(disp, 110), "pop3");
    EXPECT_STREQ(protocol_dispatcher_lookup(disp, 143), "imap");
    EXPECT_STREQ(protocol_dispatcher_lookup(disp, 161), "snmp");
    EXPECT_STREQ(protocol_dispatcher_lookup(disp, 445), "smb");
    EXPECT_STREQ(protocol_dispatcher_lookup(disp, 23), "telnet");
    EXPECT_STREQ(protocol_dispatcher_lookup(disp, 69), "tftp");
    EXPECT_STREQ(protocol_dispatcher_lookup(disp, 67), "dhcp");

    protocol_dispatcher_destroy(disp);
}
