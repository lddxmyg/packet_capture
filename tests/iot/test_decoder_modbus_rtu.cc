#include <gtest/gtest.h>
extern "C" {
#include "decoders/iot/decoder_modbus_rtu.h"
#include "decoder.h"
}

/* 本地CRC16计算 */
static uint16_t test_crc16(const uint8_t* data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int j = 0; j < 8; j++) {
            if (crc & 1) crc = (crc >> 1) ^ 0xA001;
            else crc >>= 1;
        }
    }
    return crc;
}

/* 辅助：构建带CRC的RTU帧 */
static size_t build_rtu_frame(uint8_t* out, const uint8_t* payload, size_t payload_len) {
    memcpy(out, payload, payload_len);
    uint16_t crc = test_crc16(payload, payload_len);
    out[payload_len] = (uint8_t)(crc & 0xFF);
    out[payload_len + 1] = (uint8_t)(crc >> 8);
    return payload_len + 2;
}

// 基础测试：创建和销毁
TEST(ModbusRtuDecoderTest, CreateAndDestroy) {
    Decoder* d = modbus_rtu_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "modbus_rtu");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

// 测试：读取线圈请求 (0x01)
TEST(ModbusRtuDecoderTest, ReadCoilsRequest) {
    Decoder* d = modbus_rtu_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // addr=0x01, fc=0x01, start=0x0013, qty=0x0025
    const uint8_t payload[] = { 0x01, 0x01, 0x00, 0x13, 0x00, 0x25 };
    uint8_t pkt[16];
    size_t pkt_len = build_rtu_frame(pkt, payload, sizeof(payload));

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, pkt_len, true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：读取离散输入 (0x02)
TEST(ModbusRtuDecoderTest, ReadDiscreteInputs) {
    Decoder* d = modbus_rtu_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t payload[] = { 0x01, 0x02, 0x00, 0xC4, 0x00, 0x16 };
    uint8_t pkt[16];
    size_t pkt_len = build_rtu_frame(pkt, payload, sizeof(payload));

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, pkt_len, true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：读取保持寄存器 (0x03)
TEST(ModbusRtuDecoderTest, ReadHoldingRegisters) {
    Decoder* d = modbus_rtu_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t payload[] = { 0x01, 0x03, 0x00, 0x64, 0x00, 0x0A };
    uint8_t pkt[16];
    size_t pkt_len = build_rtu_frame(pkt, payload, sizeof(payload));

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, pkt_len, true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：读取输入寄存器 (0x04)
TEST(ModbusRtuDecoderTest, ReadInputRegisters) {
    Decoder* d = modbus_rtu_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t payload[] = { 0x01, 0x04, 0x00, 0x08, 0x00, 0x01 };
    uint8_t pkt[16];
    size_t pkt_len = build_rtu_frame(pkt, payload, sizeof(payload));

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, pkt_len, true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：写单个线圈 (0x05)
TEST(ModbusRtuDecoderTest, WriteSingleCoil) {
    Decoder* d = modbus_rtu_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t payload[] = { 0x01, 0x05, 0x00, 0xAC, 0xFF, 0x00 };
    uint8_t pkt[16];
    size_t pkt_len = build_rtu_frame(pkt, payload, sizeof(payload));

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, pkt_len, true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：写单个寄存器 (0x06)
TEST(ModbusRtuDecoderTest, WriteSingleRegister) {
    Decoder* d = modbus_rtu_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t payload[] = { 0x01, 0x06, 0x00, 0x01, 0x00, 0x03 };
    uint8_t pkt[16];
    size_t pkt_len = build_rtu_frame(pkt, payload, sizeof(payload));

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, pkt_len, true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：诊断功能 (0x08)
TEST(ModbusRtuDecoderTest, Diagnostics) {
    Decoder* d = modbus_rtu_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t payload[] = { 0x01, 0x08, 0x00, 0x00, 0xA5, 0x37 };
    uint8_t pkt[16];
    size_t pkt_len = build_rtu_frame(pkt, payload, sizeof(payload));

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, pkt_len, true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：写多个线圈 (0x0F)
TEST(ModbusRtuDecoderTest, WriteMultipleCoils) {
    Decoder* d = modbus_rtu_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t payload[] = { 0x01, 0x0F, 0x00, 0x13, 0x00, 0x0A, 0x02, 0xCD, 0x01 };
    uint8_t pkt[16];
    size_t pkt_len = build_rtu_frame(pkt, payload, sizeof(payload));

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, pkt_len, true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：写多个寄存器 (0x10)
TEST(ModbusRtuDecoderTest, WriteMultipleRegisters) {
    Decoder* d = modbus_rtu_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t payload[] = {
        0x01, 0x10, 0x00, 0x01, 0x00, 0x02, 0x04,
        0x00, 0x0A, 0x01, 0x02
    };
    uint8_t pkt[20];
    size_t pkt_len = build_rtu_frame(pkt, payload, sizeof(payload));

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, pkt_len, true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：异常响应 - 非法功能
TEST(ModbusRtuDecoderTest, ExceptionIllegalFunction) {
    Decoder* d = modbus_rtu_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t payload[] = { 0x01, 0x81, 0x01 };
    uint8_t pkt[8];
    size_t pkt_len = build_rtu_frame(pkt, payload, sizeof(payload));

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, pkt_len, true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：CRC错误
TEST(ModbusRtuDecoderTest, CrcMismatch) {
    Decoder* d = modbus_rtu_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = { 0x01, 0x03, 0x00, 0x64, 0x00, 0x0A, 0xFF, 0xFF };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：流式解析 - 分段接收
TEST(ModbusRtuDecoderTest, StreamingParse) {
    Decoder* d = modbus_rtu_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t payload[] = { 0x01, 0x03, 0x00, 0x6B, 0x00, 0x03 };
    uint8_t pkt[16];
    size_t pkt_len = build_rtu_frame(pkt, payload, sizeof(payload));

    uint8_t out[2048] = {0};

    // 第一次：发送前3字节
    size_t n1 = d->decode(d, pkt, 3, false, out, sizeof(out));
    EXPECT_EQ(n1, 0u);

    // 第二次：发送剩余字节
    size_t n2 = d->decode(d, pkt + 3, pkt_len - 3, true, out, sizeof(out));
    EXPECT_EQ(n2, 0u);

    decoder_destroy(d);
}

// 测试：重置功能
TEST(ModbusRtuDecoderTest, ResetDecoder) {
    Decoder* d = modbus_rtu_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t partial[] = { 0x01, 0x03 };
    uint8_t out[2048] = {0};
    d->decode(d, partial, sizeof(partial), false, out, sizeof(out));

    d->reset(d);

    const uint8_t payload[] = { 0x02, 0x04, 0x00, 0x08, 0x00, 0x01 };
    uint8_t pkt[16];
    size_t pkt_len = build_rtu_frame(pkt, payload, sizeof(payload));

    size_t n = d->decode(d, pkt, pkt_len, true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
