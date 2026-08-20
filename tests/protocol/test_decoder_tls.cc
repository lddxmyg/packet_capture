#include <gtest/gtest.h>
extern "C" {
#include "decoders/protocol/decoder_tls.h"
#include "decoder.h"
}

// 基础测试：创建和销毁
TEST(TlsDecoderTest, CreateAndDestroy) {
    Decoder* d = tls_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "tls");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

// 测试：TLS 1.2 ClientHello
TEST(TlsDecoderTest, ClientHello) {
    Decoder* d = tls_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t client_hello[] = {
        0x16, 0x03, 0x01, 0x00, 0x2D,  // record header (45 bytes payload)
        0x01, 0x00, 0x00, 0x29,         // handshake header (41 bytes)
        0x03, 0x03,                      // version TLS 1.2
        // 32 bytes random
        0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA,
        0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA,
        0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA,
        0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA,
        0x00,                            // session_id_len=0
        0x00, 0x04,                      // cipher_suites_len=4
        0x00, 0x2F, 0x00, 0x35,         // TLS_RSA_WITH_AES_128_CBC_SHA, TLS_RSA_WITH_AES_256_CBC_SHA
        0x01, 0x00                       // compression_len=1, null compression
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, client_hello, sizeof(client_hello), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：TLS 1.2 ServerHello
TEST(TlsDecoderTest, ServerHello) {
    Decoder* d = tls_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t server_hello[] = {
        0x16, 0x03, 0x03, 0x00, 0x2A,  // record header (42 bytes)
        0x02, 0x00, 0x00, 0x26,         // handshake header (38 bytes)
        0x03, 0x03,                      // version TLS 1.2
        // 32 bytes random
        0xBB, 0xBB, 0xBB, 0xBB, 0xBB, 0xBB, 0xBB, 0xBB,
        0xBB, 0xBB, 0xBB, 0xBB, 0xBB, 0xBB, 0xBB, 0xBB,
        0xBB, 0xBB, 0xBB, 0xBB, 0xBB, 0xBB, 0xBB, 0xBB,
        0xBB, 0xBB, 0xBB, 0xBB, 0xBB, 0xBB, 0xBB, 0xBB,
        0x00,                            // session_id_len=0
        0x00, 0x2F,                      // cipher_suite: TLS_RSA_WITH_AES_128_CBC_SHA
        0x00                             // compression: null
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, server_hello, sizeof(server_hello), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：ChangeCipherSpec
TEST(TlsDecoderTest, ChangeCipherSpec) {
    Decoder* d = tls_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t ccs[] = {
        0x14, 0x03, 0x03, 0x00, 0x01,  // record header
        0x01                             // change cipher spec
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, ccs, sizeof(ccs), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：TLS fatal handshake_failure Alert
TEST(TlsDecoderTest, Alert) {
    Decoder* d = tls_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t alert[] = {
        0x15, 0x03, 0x03, 0x00, 0x02,  // record header
        0x02, 0x28                       // fatal(2), handshake_failure(40)
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, alert, sizeof(alert), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：ApplicationData
TEST(TlsDecoderTest, ApplicationData) {
    Decoder* d = tls_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t app_data[] = {
        0x17, 0x03, 0x03, 0x00, 0x05,  // record header
        0x48, 0x65, 0x6C, 0x6C, 0x6F   // "Hello" (encrypted in real TLS)
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, app_data, sizeof(app_data), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：流式解析
TEST(TlsDecoderTest, StreamingParse) {
    Decoder* d = tls_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t client_hello[] = {
        0x16, 0x03, 0x01, 0x00, 0x2D,  // record header (45 bytes payload)
        0x01, 0x00, 0x00, 0x29,         // handshake header (41 bytes)
        0x03, 0x03,                      // version TLS 1.2
        // 32 bytes random
        0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA,
        0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA,
        0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA,
        0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA,
        0x00,                            // session_id_len=0
        0x00, 0x04,                      // cipher_suites_len=4
        0x00, 0x2F, 0x00, 0x35,         // TLS_RSA_WITH_AES_128_CBC_SHA, TLS_RSA_WITH_AES_256_CBC_SHA
        0x01, 0x00                       // compression_len=1, null compression
    };

    uint8_t out[2048] = {0};

    // 分段发送：先发送record header + handshake header
    size_t n1 = d->decode(d, client_hello, 9, false, out, sizeof(out));
    EXPECT_EQ(n1, 0u);

    // 发送剩余数据
    size_t n2 = d->decode(d, client_hello + 9, sizeof(client_hello) - 9, true, out, sizeof(out));
    EXPECT_EQ(n2, 0u);

    decoder_destroy(d);
}

// 测试：重置功能
TEST(TlsDecoderTest, ResetDecoder) {
    Decoder* d = tls_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 发送部分数据
    const uint8_t part[] = {0x16, 0x03, 0x01, 0x00};
    uint8_t out[2048] = {0};
    d->decode(d, part, sizeof(part), false, out, sizeof(out));

    // 重置
    d->reset(d);

    // 发送完整的ChangeCipherSpec记录
    const uint8_t ccs[] = {
        0x14, 0x03, 0x03, 0x00, 0x01,  // record header
        0x01                             // change cipher spec
    };
    size_t n = d->decode(d, ccs, sizeof(ccs), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
