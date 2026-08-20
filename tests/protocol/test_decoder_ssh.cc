#include <gtest/gtest.h>
extern "C" {
#include "decoders/protocol/decoder_ssh.h"
#include "decoder.h"
}

// 基础测试：创建和销毁
TEST(SshDecoderTest, CreateAndDestroy) {
    Decoder* d = ssh_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "ssh");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

// 测试：客户端版本字符串
TEST(SshDecoderTest, ClientVersionString) {
    Decoder* d = ssh_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t version[] = {
        'S', 'S', 'H', '-', '2', '.', '0', '-',
        'O', 'p', 'e', 'n', 'S', 'S', 'H', '_',
        '8', '.', '9', 0x0D, 0x0A
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, version, sizeof(version), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：服务端版本字符串
TEST(SshDecoderTest, ServerVersionString) {
    Decoder* d = ssh_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t version[] = {
        'S', 'S', 'H', '-', '2', '.', '0', '-',
        'O', 'p', 'e', 'n', 'S', 'S', 'H', '_',
        '9', '.', '0', 'p', '1', ' ',
        'U', 'b', 'u', 'n', 't', 'u', '-', '1',
        0x0D, 0x0A
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, version, sizeof(version), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：双方版本字符串
TEST(SshDecoderTest, BothVersionStrings) {
    Decoder* d = ssh_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t versions[] = {
        // 客户端版本: SSH-2.0-OpenSSH_8.9\r\n
        'S', 'S', 'H', '-', '2', '.', '0', '-',
        'O', 'p', 'e', 'n', 'S', 'S', 'H', '_',
        '8', '.', '9', 0x0D, 0x0A,
        // 服务端版本: SSH-2.0-OpenSSH_9.0p1 Ubuntu-1\r\n
        'S', 'S', 'H', '-', '2', '.', '0', '-',
        'O', 'p', 'e', 'n', 'S', 'S', 'H', '_',
        '9', '.', '0', 'p', '1', ' ',
        'U', 'b', 'u', 'n', 't', 'u', '-', '1',
        0x0D, 0x0A
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, versions, sizeof(versions), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：SSH_MSG_KEXINIT数据包
TEST(SshDecoderTest, KexInitPacket) {
    Decoder* d = ssh_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // Total payload: 1(padding_len) + 1(msg_type) + 16(cookie) + 40(10 empty name-lists, each uint32=0) + 1(first_kex) + 4(reserved) = 63 bytes
    // Padding to make (payload + padding) multiple of 8: need 2 bytes padding
    // packet_length = 63 + 2 = 65
    uint8_t packet[69]; // 4(packet_length) + 65(payload + padding)
    memset(packet, 0, sizeof(packet));
    // packet_length = 65 (big-endian)
    packet[0] = 0; packet[1] = 0; packet[2] = 0; packet[3] = 65;
    // padding_length = 2
    packet[4] = 2;
    // msg_type = 20 (SSH_MSG_KEXINIT)
    packet[5] = 20;
    // cookie (16 bytes of 0xCC)
    memset(packet + 6, 0xCC, 16);
    // 10 empty name-lists (each uint32 = 0) at offset 22, 40 bytes - already zeroed
    // first_kex_packet_follows = 0 at offset 62 - already zeroed
    // reserved uint32 = 0 at offset 63 - already zeroed
    // padding at offset 67 (2 bytes) - already zeroed

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, packet, sizeof(packet), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：SSH_MSG_DISCONNECT数据包
TEST(SshDecoderTest, DisconnectPacket) {
    Decoder* d = ssh_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // SSH_MSG_DISCONNECT: msg_type(1) + reason_code(4) + desc_len(4) + "error"(5) + lang_len(4) = 18 bytes payload
    // padding_length(1) + payload(18) = 19 bytes, pad to multiple of 8 = 24, padding = 5
    // packet_length = 19 + 5 = 24
    uint8_t packet[28]; // 4(packet_length) + 24
    memset(packet, 0, sizeof(packet));
    // packet_length = 24 (big-endian)
    packet[0] = 0; packet[1] = 0; packet[2] = 0; packet[3] = 24;
    // padding_length = 5
    packet[4] = 5;
    // msg_type = 1 (SSH_MSG_DISCONNECT)
    packet[5] = 1;
    // reason_code = 2 (SSH_DISCONNECT_PROTOCOL_ERROR, big-endian)
    packet[6] = 0; packet[7] = 0; packet[8] = 0; packet[9] = 2;
    // description_length = 5 (big-endian)
    packet[10] = 0; packet[11] = 0; packet[12] = 0; packet[13] = 5;
    // description = "error"
    packet[14] = 'e'; packet[15] = 'r'; packet[16] = 'r'; packet[17] = 'o'; packet[18] = 'r';
    // language_length = 0 (big-endian)
    packet[19] = 0; packet[20] = 0; packet[21] = 0; packet[22] = 0;
    // padding at offset 23 (5 bytes) - already zeroed

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, packet, sizeof(packet), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：SSH_MSG_SERVICE_REQUEST数据包
TEST(SshDecoderTest, ServiceRequest) {
    Decoder* d = ssh_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // SSH_MSG_SERVICE_REQUEST: msg_type(1) + service_name_len(4) + "ssh-userauth"(12) = 17 bytes payload
    // padding_length(1) + payload(17) = 18 bytes, pad to multiple of 8 = 24, padding = 6
    // packet_length = 18 + 6 = 24
    uint8_t packet[28]; // 4(packet_length) + 24
    memset(packet, 0, sizeof(packet));
    // packet_length = 24 (big-endian)
    packet[0] = 0; packet[1] = 0; packet[2] = 0; packet[3] = 24;
    // padding_length = 6
    packet[4] = 6;
    // msg_type = 5 (SSH_MSG_SERVICE_REQUEST)
    packet[5] = 5;
    // service_name_length = 12 (big-endian)
    packet[6] = 0; packet[7] = 0; packet[8] = 0; packet[9] = 12;
    // service_name = "ssh-userauth"
    packet[10] = 's'; packet[11] = 's'; packet[12] = 'h'; packet[13] = '-';
    packet[14] = 'u'; packet[15] = 's'; packet[16] = 'e'; packet[17] = 'r';
    packet[18] = 'a'; packet[19] = 'u'; packet[20] = 't'; packet[21] = 'h';
    // padding at offset 22 (6 bytes) - already zeroed

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, packet, sizeof(packet), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：流式解析
TEST(SshDecoderTest, StreamingParse) {
    Decoder* d = ssh_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t version[] = {
        'S', 'S', 'H', '-', '2', '.', '0', '-',
        'O', 'p', 'e', 'n', 'S', 'S', 'H', '_',
        '8', '.', '9', 0x0D, 0x0A
    };

    uint8_t out[2048] = {0};

    // 分段发送: 先发送 "SSH-2.0-"
    size_t n1 = d->decode(d, version, 8, false, out, sizeof(out));
    EXPECT_EQ(n1, 0u);

    // 再发送剩余部分 "OpenSSH_8.9\r\n"
    size_t n2 = d->decode(d, version + 8, sizeof(version) - 8, true, out, sizeof(out));
    EXPECT_EQ(n2, 0u);

    decoder_destroy(d);
}

// 测试：重置功能
TEST(SshDecoderTest, ResetDecoder) {
    Decoder* d = ssh_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 发送部分数据
    const uint8_t part[] = {'S', 'S', 'H', '-', '2', '.', '0', '-'};
    uint8_t out[2048] = {0};
    d->decode(d, part, sizeof(part), false, out, sizeof(out));

    // 重置
    d->reset(d);

    // 发送完整版本字符串
    const uint8_t version[] = {
        'S', 'S', 'H', '-', '2', '.', '0', '-',
        'O', 'p', 'e', 'n', 'S', 'S', 'H', '_',
        '8', '.', '9', 0x0D, 0x0A
    };
    size_t n = d->decode(d, version, sizeof(version), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
