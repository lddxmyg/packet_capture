#include <gtest/gtest.h>
extern "C" {
#include "decoders/protocol/decoder_telnet.h"
#include "decoder.h"
}

// 基础测试：创建和销毁
TEST(TelnetDecoderTest, CreateAndDestroy) {
    Decoder* d = telnet_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "telnet");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

// 测试：纯文本数据（无IAC命令）
TEST(TelnetDecoderTest, PlainData) {
    Decoder* d = telnet_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t data[] = {
        'H', 'e', 'l', 'l', 'o', ' ', 'W', 'o', 'r', 'l', 'd'
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, data, sizeof(data), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：IAC WILL ECHO
TEST(TelnetDecoderTest, WillEcho) {
    Decoder* d = telnet_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t data[] = {
        0xFF, 0xFB, 0x01  // IAC WILL ECHO
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, data, sizeof(data), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：IAC DO SGA
TEST(TelnetDecoderTest, DoSGA) {
    Decoder* d = telnet_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t data[] = {
        0xFF, 0xFD, 0x03  // IAC DO SGA
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, data, sizeof(data), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：IAC WONT ECHO
TEST(TelnetDecoderTest, WontEcho) {
    Decoder* d = telnet_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t data[] = {
        0xFF, 0xFC, 0x01  // IAC WONT ECHO
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, data, sizeof(data), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：IAC DONT SGA
TEST(TelnetDecoderTest, DontSGA) {
    Decoder* d = telnet_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t data[] = {
        0xFF, 0xFE, 0x03  // IAC DONT SGA
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, data, sizeof(data), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：IAC NOP
TEST(TelnetDecoderTest, NopCommand) {
    Decoder* d = telnet_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t data[] = {
        0xFF, 0xF1  // IAC NOP
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, data, sizeof(data), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：子协商 - 终端类型
TEST(TelnetDecoderTest, SubnegotiationTerminalType) {
    Decoder* d = telnet_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // IAC SB TERMINAL_TYPE IS "xterm" IAC SE
    const uint8_t data[] = {
        0xFF, 0xFA, 0x18, 0x00,          // IAC SB TERMINAL_TYPE IS
        'x', 't', 'e', 'r', 'm',        // "xterm"
        0xFF, 0xF0                        // IAC SE
    };

    uint8_t out[2048] = {0};
    size_t n2 = d->decode(d, data, sizeof(data), true, out, sizeof(out));
    EXPECT_EQ(n2, 0u);

    decoder_destroy(d);
}

// 测试：子协商 - NAWS（窗口大小）
TEST(TelnetDecoderTest, SubnegotiationNAWS) {
    Decoder* d = telnet_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // IAC SB NAWS width(80) height(24) IAC SE
    const uint8_t data[] = {
        0xFF, 0xFA, 0x1F,               // IAC SB NAWS
        0x00, 0x50,                      // Width: 80
        0x00, 0x18,                      // Height: 24
        0xFF, 0xF0                       // IAC SE
    };

    uint8_t out[2048] = {0};
    size_t n3 = d->decode(d, data, sizeof(data), true, out, sizeof(out));
    EXPECT_EQ(n3, 0u);

    decoder_destroy(d);
}

// 测试：混合数据和命令
TEST(TelnetDecoderTest, MixedDataAndCommands) {
    Decoder* d = telnet_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t data[] = {
        'H', 'i',                        // 纯文本
        0xFF, 0xFB, 0x01,               // IAC WILL ECHO
        ' ', 'W', 'o', 'r', 'l', 'd',  // 纯文本
        0xFF, 0xFD, 0x03                // IAC DO SGA
    };

    uint8_t out[2048] = {0};
    size_t n4 = d->decode(d, data, sizeof(data), true, out, sizeof(out));
    EXPECT_EQ(n4, 0u);

    decoder_destroy(d);
}

// 测试：转义的IAC（IAC IAC）
TEST(TelnetDecoderTest, EscapedIAC) {
    Decoder* d = telnet_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t data[] = {
        0xFF, 0xFF  // IAC IAC（转义的0xFF数据）
    };

    uint8_t out[2048] = {0};
    size_t n5 = d->decode(d, data, sizeof(data), true, out, sizeof(out));
    EXPECT_EQ(n5, 0u);

    decoder_destroy(d);
}

// 测试：多个连续命令
TEST(TelnetDecoderTest, MultipleCommands) {
    Decoder* d = telnet_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t data[] = {
        0xFF, 0xFB, 0x01,  // IAC WILL ECHO
        0xFF, 0xFD, 0x03,  // IAC DO SGA
        0xFF, 0xFB, 0x1F   // IAC WILL NAWS
    };

    uint8_t out[2048] = {0};
    size_t n6 = d->decode(d, data, sizeof(data), true, out, sizeof(out));
    EXPECT_EQ(n6, 0u);

    decoder_destroy(d);
}

// 测试：流式解析
TEST(TelnetDecoderTest, StreamingParse) {
    Decoder* d = telnet_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t data[] = {
        'H', 'e', 'l', 'l', 'o',       // 纯文本
        0xFF, 0xFB, 0x01,               // IAC WILL ECHO
        ' ', 'W', 'o', 'r', 'l', 'd'   // 纯文本
    };

    uint8_t out[2048] = {0};

    // 分段发送
    size_t n7 = d->decode(d, data, 5, false, out, sizeof(out));
    EXPECT_EQ(n7, 0u);

    size_t n8 = d->decode(d, data + 5, sizeof(data) - 5, true, out, sizeof(out));
    EXPECT_EQ(n8, 0u);

    decoder_destroy(d);
}

// 测试：重置功能
TEST(TelnetDecoderTest, ResetDecoder) {
    Decoder* d = telnet_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 发送部分数据
    const uint8_t part[] = {0xFF, 0xFB};
    uint8_t out[2048] = {0};
    d->decode(d, part, sizeof(part), false, out, sizeof(out));

    // 重置
    d->reset(d);

    // 发送完整命令
    const uint8_t data[] = {
        0xFF, 0xFD, 0x03,               // IAC DO SGA
        'H', 'e', 'l', 'l', 'o'        // 纯文本
    };
    size_t n9 = d->decode(d, data, sizeof(data), true, out, sizeof(out));
    EXPECT_EQ(n9, 0u);

    decoder_destroy(d);
}
