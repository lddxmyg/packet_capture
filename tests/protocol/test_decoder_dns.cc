#include <gtest/gtest.h>
extern "C" {
#include "decoders/protocol/decoder_dns.h"
#include "decoder.h"
}

// 基础测试：创建和销毁
TEST(DnsDecoderTest, CreateAndDestroy) {
    Decoder* d = dns_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "dns");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

// 测试：简单A记录查询
TEST(DnsDecoderTest, SimpleAQuery) {
    Decoder* d = dns_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // DNS查询: www.example.com A记录
    const uint8_t query[] = {
        0x12, 0x34,  // Transaction ID
        0x01, 0x00,  // Flags: 标准查询
        0x00, 0x01,  // Questions: 1
        0x00, 0x00,  // Answer RRs: 0
        0x00, 0x00,  // Authority RRs: 0
        0x00, 0x00,  // Additional RRs: 0
        // Question: www.example.com
        0x03, 'w', 'w', 'w',
        0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e',
        0x03, 'c', 'o', 'm',
        0x00,        // End of name
        0x00, 0x01,  // Type: A
        0x00, 0x01   // Class: IN
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, query, sizeof(query), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：A记录响应
TEST(DnsDecoderTest, ARecordResponse) {
    Decoder* d = dns_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // DNS响应: www.example.com -> 93.184.216.34
    const uint8_t response[] = {
        0x12, 0x34,  // Transaction ID
        0x81, 0x80,  // Flags: 标准响应, 无错误
        0x00, 0x01,  // Questions: 1
        0x00, 0x01,  // Answer RRs: 1
        0x00, 0x00,  // Authority RRs: 0
        0x00, 0x00,  // Additional RRs: 0
        // Question
        0x03, 'w', 'w', 'w',
        0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e',
        0x03, 'c', 'o', 'm',
        0x00,
        0x00, 0x01,  // Type: A
        0x00, 0x01,  // Class: IN
        // Answer
        0xC0, 0x0C,  // Name: 压缩指针指向问题中的域名
        0x00, 0x01,  // Type: A
        0x00, 0x01,  // Class: IN
        0x00, 0x00, 0x0E, 0x10,  // TTL: 3600秒
        0x00, 0x04,  // Data length: 4
        0x5D, 0xB8, 0xD8, 0x22   // IP: 93.184.216.34
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, response, sizeof(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：AAAA记录查询（IPv6）
TEST(DnsDecoderTest, AAAAQuery) {
    Decoder* d = dns_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t query[] = {
        0xAB, 0xCD,  // Transaction ID
        0x01, 0x00,  // Flags
        0x00, 0x01,  // Questions: 1
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        // Question: google.com
        0x06, 'g', 'o', 'o', 'g', 'l', 'e',
        0x03, 'c', 'o', 'm',
        0x00,
        0x00, 0x1C,  // Type: AAAA (IPv6)
        0x00, 0x01   // Class: IN
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, query, sizeof(query), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：CNAME记录响应
TEST(DnsDecoderTest, CNAMEResponse) {
    Decoder* d = dns_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t response[] = {
        0x56, 0x78,  // Transaction ID
        0x81, 0x80,  // Flags
        0x00, 0x01,  // Questions: 1
        0x00, 0x01,  // Answer RRs: 1
        0x00, 0x00, 0x00, 0x00,
        // Question: alias.example.com
        0x05, 'a', 'l', 'i', 'a', 's',
        0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e',
        0x03, 'c', 'o', 'm',
        0x00,
        0x00, 0x01,  // Type: A
        0x00, 0x01,  // Class: IN
        // Answer: CNAME
        0xC0, 0x0C,  // Name: 压缩指针
        0x00, 0x05,  // Type: CNAME
        0x00, 0x01,  // Class: IN
        0x00, 0x00, 0x0E, 0x10,  // TTL
        0x00, 0x0F,  // Data length: 15
        // CNAME: real.example.com
        0x04, 'r', 'e', 'a', 'l',
        0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e',
        0x03, 'c', 'o', 'm',
        0x00
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, response, sizeof(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：MX记录查询
TEST(DnsDecoderTest, MXQuery) {
    Decoder* d = dns_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t query[] = {
        0x11, 0x22,  // Transaction ID
        0x01, 0x00,  // Flags
        0x00, 0x01,  // Questions: 1
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        // Question: example.com
        0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e',
        0x03, 'c', 'o', 'm',
        0x00,
        0x00, 0x0F,  // Type: MX
        0x00, 0x01   // Class: IN
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, query, sizeof(query), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：PTR记录（反向DNS）
TEST(DnsDecoderTest, PTRQuery) {
    Decoder* d = dns_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t query[] = {
        0x33, 0x44,  // Transaction ID
        0x01, 0x00,  // Flags
        0x00, 0x01,  // Questions: 1
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        // Question: 34.216.184.93.in-addr.arpa
        0x02, '3', '4',
        0x03, '2', '1', '6',
        0x03, '1', '8', '4',
        0x02, '9', '3',
        0x07, 'i', 'n', '-', 'a', 'd', 'd', 'r',
        0x04, 'a', 'r', 'p', 'a',
        0x00,
        0x00, 0x0C,  // Type: PTR
        0x00, 0x01   // Class: IN
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, query, sizeof(query), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：TXT记录
TEST(DnsDecoderTest, TXTQuery) {
    Decoder* d = dns_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t query[] = {
        0x55, 0x66,  // Transaction ID
        0x01, 0x00,  // Flags
        0x00, 0x01,  // Questions: 1
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        // Question: example.com
        0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e',
        0x03, 'c', 'o', 'm',
        0x00,
        0x00, 0x10,  // Type: TXT
        0x00, 0x01   // Class: IN
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, query, sizeof(query), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：NS记录查询
TEST(DnsDecoderTest, NSQuery) {
    Decoder* d = dns_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t query[] = {
        0x77, 0x88,  // Transaction ID
        0x01, 0x00,  // Flags
        0x00, 0x01,  // Questions: 1
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        // Question: example.com
        0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e',
        0x03, 'c', 'o', 'm',
        0x00,
        0x00, 0x02,  // Type: NS
        0x00, 0x01   // Class: IN
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, query, sizeof(query), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：SOA记录查询
TEST(DnsDecoderTest, SOAQuery) {
    Decoder* d = dns_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t query[] = {
        0x99, 0xAA,  // Transaction ID
        0x01, 0x00,  // Flags
        0x00, 0x01,  // Questions: 1
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        // Question: example.com
        0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e',
        0x03, 'c', 'o', 'm',
        0x00,
        0x00, 0x06,  // Type: SOA
        0x00, 0x01   // Class: IN
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, query, sizeof(query), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：多个问题
TEST(DnsDecoderTest, MultipleQuestions) {
    Decoder* d = dns_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t query[] = {
        0xBB, 0xCC,  // Transaction ID
        0x01, 0x00,  // Flags
        0x00, 0x02,  // Questions: 2
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        // Question 1: example.com A
        0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e',
        0x03, 'c', 'o', 'm',
        0x00,
        0x00, 0x01,  // Type: A
        0x00, 0x01,  // Class: IN
        // Question 2: example.com AAAA
        0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e',
        0x03, 'c', 'o', 'm',
        0x00,
        0x00, 0x1C,  // Type: AAAA
        0x00, 0x01   // Class: IN
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, query, sizeof(query), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：多个应答记录
TEST(DnsDecoderTest, MultipleAnswers) {
    Decoder* d = dns_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t response[] = {
        0xDD, 0xEE,  // Transaction ID
        0x81, 0x80,  // Flags
        0x00, 0x01,  // Questions: 1
        0x00, 0x02,  // Answer RRs: 2
        0x00, 0x00, 0x00, 0x00,
        // Question
        0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e',
        0x03, 'c', 'o', 'm',
        0x00,
        0x00, 0x01,  // Type: A
        0x00, 0x01,  // Class: IN
        // Answer 1
        0xC0, 0x0C,  // Name: 压缩指针
        0x00, 0x01,  // Type: A
        0x00, 0x01,  // Class: IN
        0x00, 0x00, 0x0E, 0x10,  // TTL
        0x00, 0x04,  // Data length
        0xC0, 0xA8, 0x01, 0x01,  // IP: 192.168.1.1
        // Answer 2
        0xC0, 0x0C,  // Name: 压缩指针
        0x00, 0x01,  // Type: A
        0x00, 0x01,  // Class: IN
        0x00, 0x00, 0x0E, 0x10,  // TTL
        0x00, 0x04,  // Data length
        0xC0, 0xA8, 0x01, 0x02   // IP: 192.168.1.2
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, response, sizeof(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：NXDOMAIN错误响应
TEST(DnsDecoderTest, NXDOMAINResponse) {
    Decoder* d = dns_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t response[] = {
        0xFF, 0x00,  // Transaction ID
        0x81, 0x83,  // Flags: 响应, NXDOMAIN
        0x00, 0x01,  // Questions: 1
        0x00, 0x00,  // Answer RRs: 0
        0x00, 0x00, 0x00, 0x00,
        // Question
        0x0A, 'n', 'o', 'n', 'e', 'x', 'i', 's', 't', 'e', 'n',
        0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e',
        0x03, 'c', 'o', 'm',
        0x00,
        0x00, 0x01,  // Type: A
        0x00, 0x01   // Class: IN
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, response, sizeof(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：流式解析
TEST(DnsDecoderTest, StreamingParse) {
    Decoder* d = dns_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t query[] = {
        0x12, 0x34,  // Transaction ID
        0x01, 0x00,  // Flags
        0x00, 0x01,  // Questions: 1
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x03, 'w', 'w', 'w',
        0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e',
        0x03, 'c', 'o', 'm',
        0x00,
        0x00, 0x01,  // Type: A
        0x00, 0x01   // Class: IN
    };

    uint8_t out[2048] = {0};

    // 分段发送
    size_t n1 = d->decode(d, query, 12, false, out, sizeof(out));
    EXPECT_EQ(n1, 0u);

    size_t n2 = d->decode(d, query + 12, sizeof(query) - 12, true, out, sizeof(out));
    EXPECT_EQ(n2, 0u);

    decoder_destroy(d);
}

// 测试：重置功能
TEST(DnsDecoderTest, ResetDecoder) {
    Decoder* d = dns_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 发送部分数据
    const uint8_t part[] = {0x12, 0x34, 0x01, 0x00};
    uint8_t out[2048] = {0};
    d->decode(d, part, sizeof(part), false, out, sizeof(out));

    // 重置
    d->reset(d);

    // 发送完整查询
    const uint8_t query[] = {
        0x56, 0x78, 0x01, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e',
        0x03, 'c', 'o', 'm',
        0x00,
        0x00, 0x01, 0x00, 0x01
    };
    size_t n = d->decode(d, query, sizeof(query), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
