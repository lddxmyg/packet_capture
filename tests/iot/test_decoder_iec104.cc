#include <gtest/gtest.h>
extern "C" {
#include "decoders/iot/decoder_iec104.h"
#include "decoder.h"
}

// 基础测试：创建和销毁
TEST(Iec104DecoderTest, CreateAndDestroy) {
    Decoder* d = iec104_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "iec104");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

// 测试：U-Frame STARTDT act
TEST(Iec104DecoderTest, UFrameStartdtAct) {
    Decoder* d = iec104_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // start=0x68, len=4, ctrl: 0x07(STARTDT act), 0x00, 0x00, 0x00
    const uint8_t pkt[] = { 0x68, 0x04, 0x07, 0x00, 0x00, 0x00 };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：U-Frame STARTDT con
TEST(Iec104DecoderTest, UFrameStartdtCon) {
    Decoder* d = iec104_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = { 0x68, 0x04, 0x0B, 0x00, 0x00, 0x00 };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：U-Frame STOPDT act
TEST(Iec104DecoderTest, UFrameStopdtAct) {
    Decoder* d = iec104_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = { 0x68, 0x04, 0x13, 0x00, 0x00, 0x00 };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：U-Frame TESTFR act
TEST(Iec104DecoderTest, UFrameTestfrAct) {
    Decoder* d = iec104_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = { 0x68, 0x04, 0x43, 0x00, 0x00, 0x00 };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：S-Frame
TEST(Iec104DecoderTest, SFrame) {
    Decoder* d = iec104_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // S-frame: ctrl1 bit0=1, bit1=0 => (ctrl1 & 0x01)==1 && (ctrl1 & 0x02)==0
    // ctrl1=0x01, ctrl2=0x00, ctrl3=0x04, ctrl4=0x00 => recv_seq = 0x04>>1 = 2
    const uint8_t pkt[] = { 0x68, 0x04, 0x01, 0x00, 0x04, 0x00 };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：I-Frame 单点信息 M_SP_NA_1
TEST(Iec104DecoderTest, IFrameMSpNa1) {
    Decoder* d = iec104_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x68, 0x0E,             // start, APDU length=14
        0x00, 0x00, 0x00, 0x00, // ctrl: send_seq=0, recv_seq=0
        // ASDU:
        0x01,                   // Type ID: M_SP_NA_1 (1)
        0x01,                   // VSQ: SQ=0, num=1
        0x03, 0x00,             // COT: spontaneous, originator=0
        0x01, 0x00,             // Common Address: 1
        0x01, 0x00, 0x00,       // IOA: 1
        0x01                    // SIQ: value=1
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：I-Frame 总召唤 C_IC_NA_1
TEST(Iec104DecoderTest, IFrameInterrogation) {
    Decoder* d = iec104_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x68, 0x0E,
        0x02, 0x00, 0x00, 0x00, // ctrl: send_seq=1, recv_seq=0
        // ASDU:
        0x64,                   // Type ID: C_IC_NA_1 (100)
        0x01,                   // VSQ: SQ=0, num=1
        0x06, 0x00,             // COT: activation
        0x01, 0x00,             // Common Address: 1
        0x00, 0x00, 0x00,       // IOA: 0
        0x14                    // QOI: station interrogation (20)
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：I-Frame 时钟同步 C_CS_NA_1
TEST(Iec104DecoderTest, IFrameClockSync) {
    Decoder* d = iec104_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x68, 0x14,
        0x04, 0x00, 0x02, 0x00, // ctrl: send_seq=2, recv_seq=1
        // ASDU:
        0x67,                   // Type ID: C_CS_NA_1 (103)
        0x01,                   // VSQ: SQ=0, num=1
        0x06, 0x00,             // COT: activation
        0x01, 0x00,             // Common Address: 1
        0x00, 0x00, 0x00,       // IOA: 0
        // CP56Time2a (7 bytes)
        0xE8, 0x03,             // ms: 1000
        0x1E,                   // min: 30
        0x0A,                   // hour: 10
        0x05,                   // day: 5
        0x03,                   // month: 3
        0x1A                    // year: 26
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：I-Frame 双点信息 M_DP_NA_1
TEST(Iec104DecoderTest, IFrameMDpNa1) {
    Decoder* d = iec104_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x68, 0x0E,
        0x06, 0x00, 0x04, 0x00,
        0x03,                   // Type ID: M_DP_NA_1 (3)
        0x01,                   // VSQ: SQ=0, num=1
        0x03, 0x00,             // COT: spontaneous
        0x01, 0x00,             // Common Address: 1
        0x0A, 0x00, 0x00,       // IOA: 10
        0x02                    // DIQ: value=2 (ON)
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：I-Frame 测量值 M_ME_NC_1 (短浮点)
TEST(Iec104DecoderTest, IFrameMMeNc1) {
    Decoder* d = iec104_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x68, 0x12,
        0x08, 0x00, 0x06, 0x00,
        0x0D,                   // Type ID: M_ME_NC_1 (13)
        0x01,                   // VSQ: SQ=0, num=1
        0x03, 0x00,             // COT: spontaneous
        0x01, 0x00,             // Common Address: 1
        0x64, 0x00, 0x00,       // IOA: 100
        0x00, 0x00, 0xC8, 0x42, // float: 100.0
        0x00                    // QDS
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：流式解析 - 分段接收
TEST(Iec104DecoderTest, StreamingParse) {
    Decoder* d = iec104_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x68, 0x0E,
        0x00, 0x00, 0x00, 0x00,
        0x01, 0x01, 0x03, 0x00,
        0x01, 0x00, 0x01, 0x00, 0x00, 0x01
    };
    uint8_t out[2048] = {0};

    // 第一次：发送前4字节 (start + length + 2 ctrl bytes)
    size_t n1 = d->decode(d, pkt, 4, false, out, sizeof(out));
    EXPECT_EQ(n1, 0u);

    // 第二次：发送剩余字节
    size_t n2 = d->decode(d, pkt + 4, sizeof(pkt) - 4, true, out, sizeof(out));
    EXPECT_EQ(n2, 0u);

    decoder_destroy(d);
}

// 测试：多帧连续解析
TEST(Iec104DecoderTest, MultipleFrames) {
    Decoder* d = iec104_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 两个连续帧: U-Frame STARTDT + S-Frame
    const uint8_t pkt[] = {
        // Frame 1: U-Frame STARTDT act
        0x68, 0x04, 0x07, 0x00, 0x00, 0x00,
        // Frame 2: S-Frame
        0x68, 0x04, 0x01, 0x00, 0x02, 0x00
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：无效起始字节
TEST(Iec104DecoderTest, InvalidStartByte) {
    Decoder* d = iec104_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = { 0xFF, 0x04, 0x07, 0x00, 0x00, 0x00 };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：无效APDU长度
TEST(Iec104DecoderTest, InvalidApduLength) {
    Decoder* d = iec104_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // APDU length = 2 (too short, min is 4)
    const uint8_t pkt[] = { 0x68, 0x02, 0x07, 0x00 };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：重置功能
TEST(Iec104DecoderTest, ResetDecoder) {
    Decoder* d = iec104_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 发送部分数据
    const uint8_t partial[] = { 0x68, 0x04 };
    uint8_t out[2048] = {0};
    d->decode(d, partial, sizeof(partial), false, out, sizeof(out));

    // 重置
    d->reset(d);

    // 发送完整帧
    const uint8_t pkt[] = { 0x68, 0x04, 0x43, 0x00, 0x00, 0x00 };
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
