#include <gtest/gtest.h>
extern "C" {
#include "decoders/protocol/decoder_tftp.h"
#include "decoder.h"
}

// 基础测试：创建和销毁
TEST(TftpDecoderTest, CreateAndDestroy) {
    Decoder* d = tftp_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "tftp");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

// 测试：读请求 (RRQ)
TEST(TftpDecoderTest, ReadRequest) {
    Decoder* d = tftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // TFTP RRQ: opcode(0x0001) + "test.txt\0" + "octet\0"
    const uint8_t rrq[] = {
        0x00, 0x01,  // Opcode: RRQ
        't', 'e', 's', 't', '.', 't', 'x', 't', 0x00,  // Filename
        'o', 'c', 't', 'e', 't', 0x00                    // Mode
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, rrq, sizeof(rrq), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：写请求 (WRQ)
TEST(TftpDecoderTest, WriteRequest) {
    Decoder* d = tftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // TFTP WRQ: opcode(0x0002) + "upload.bin\0" + "octet\0"
    const uint8_t wrq[] = {
        0x00, 0x02,  // Opcode: WRQ
        'u', 'p', 'l', 'o', 'a', 'd', '.', 'b', 'i', 'n', 0x00,  // Filename
        'o', 'c', 't', 'e', 't', 0x00                              // Mode
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, wrq, sizeof(wrq), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：数据包 (DATA)
TEST(TftpDecoderTest, DataPacket) {
    Decoder* d = tftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // TFTP DATA: opcode(0x0003) + block(0x0001) + "Hello TFTP"
    const uint8_t data[] = {
        0x00, 0x03,  // Opcode: DATA
        0x00, 0x01,  // Block #: 1
        'H', 'e', 'l', 'l', 'o', ' ', 'T', 'F', 'T', 'P'  // Data
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, data, sizeof(data), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：确认包 (ACK)
TEST(TftpDecoderTest, AckPacket) {
    Decoder* d = tftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // TFTP ACK: opcode(0x0004) + block(0x0001)
    const uint8_t ack[] = {
        0x00, 0x04,  // Opcode: ACK
        0x00, 0x01   // Block #: 1
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, ack, sizeof(ack), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：错误包 (ERROR)
TEST(TftpDecoderTest, ErrorPacket) {
    Decoder* d = tftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // TFTP ERROR: opcode(0x0005) + error_code(0x0001) + "File not found\0"
    const uint8_t error[] = {
        0x00, 0x05,  // Opcode: ERROR
        0x00, 0x01,  // Error code: 1 (File not found)
        'F', 'i', 'l', 'e', ' ', 'n', 'o', 't', ' ',
        'f', 'o', 'u', 'n', 'd', 0x00  // Error message
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, error, sizeof(error), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：选项确认包 (OACK)
TEST(TftpDecoderTest, OackPacket) {
    Decoder* d = tftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // TFTP OACK: opcode(0x0006) + "blksize\0" + "1024\0"
    const uint8_t oack[] = {
        0x00, 0x06,  // Opcode: OACK
        'b', 'l', 'k', 's', 'i', 'z', 'e', 0x00,  // Option name
        '1', '0', '2', '4', 0x00                    // Option value
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, oack, sizeof(oack), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：带选项的读请求
TEST(TftpDecoderTest, ReadRequestWithOptions) {
    Decoder* d = tftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // TFTP RRQ with blksize option: opcode + "file.dat\0" + "octet\0" + "blksize\0" + "512\0"
    const uint8_t rrq_opts[] = {
        0x00, 0x01,  // Opcode: RRQ
        'f', 'i', 'l', 'e', '.', 'd', 'a', 't', 0x00,  // Filename
        'o', 'c', 't', 'e', 't', 0x00,                  // Mode
        'b', 'l', 'k', 's', 'i', 'z', 'e', 0x00,       // Option: blksize
        '5', '1', '2', 0x00                              // Value: 512
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, rrq_opts, sizeof(rrq_opts), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：流式解析
TEST(TftpDecoderTest, StreamingParse) {
    Decoder* d = tftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // TFTP RRQ: opcode(0x0001) + "test.txt\0" + "octet\0"
    const uint8_t rrq[] = {
        0x00, 0x01,  // Opcode: RRQ
        't', 'e', 's', 't', '.', 't', 'x', 't', 0x00,  // Filename
        'o', 'c', 't', 'e', 't', 0x00                    // Mode
    };

    uint8_t out[2048] = {0};

    // 分段发送
    size_t n1 = d->decode(d, rrq, 6, false, out, sizeof(out));
    EXPECT_EQ(n1, 0u);

    size_t n2 = d->decode(d, rrq + 6, sizeof(rrq) - 6, true, out, sizeof(out));
    EXPECT_EQ(n2, 0u);

    decoder_destroy(d);
}

// 测试：重置功能
TEST(TftpDecoderTest, ResetDecoder) {
    Decoder* d = tftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 发送部分数据
    const uint8_t part[] = {0x00, 0x01, 't', 'e'};
    uint8_t out[2048] = {0};
    d->decode(d, part, sizeof(part), false, out, sizeof(out));

    // 重置
    d->reset(d);

    // 发送完整读请求
    const uint8_t rrq[] = {
        0x00, 0x01,  // Opcode: RRQ
        'n', 'e', 'w', '.', 't', 'x', 't', 0x00,  // Filename
        'o', 'c', 't', 'e', 't', 0x00              // Mode
    };
    size_t n = d->decode(d, rrq, sizeof(rrq), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
