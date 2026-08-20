#include <gtest/gtest.h>
extern "C" {
#include "decoders/iot/decoder_modbus_tcp.h"
#include "decoder.h"
}

// 基础测试：创建和销毁
TEST(ModbusTcpDecoderTest, CreateAndDestroy) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "modbus_tcp");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

// 测试：读取线圈 (0x01)
TEST(ModbusTcpDecoderTest, ReadCoilsRequest) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // MBAP头 + 功能码0x01 + 起始地址0x0013 + 数量0x0025
    const uint8_t pkt[] = {
        0x00, 0x01,  // Transaction ID
        0x00, 0x00,  // Protocol ID
        0x00, 0x06,  // Length
        0x01,        // Unit ID
        0x01,        // Function Code: Read Coils
        0x00, 0x13,  // Start Address: 0x0013
        0x00, 0x25   // Quantity: 37 coils
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u); // Modbus TCP解码器不产生输出数据

    decoder_destroy(d);
}

// 测试：读取线圈响应 (0x01)
TEST(ModbusTcpDecoderTest, ReadCoilsResponse) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // MBAP头 + 功能码0x01 + 字节数 + 数据
    const uint8_t pkt[] = {
        0x00, 0x01,  // Transaction ID
        0x00, 0x00,  // Protocol ID
        0x00, 0x08,  // Length
        0x01,        // Unit ID
        0x01,        // Function Code: Read Coils
        0x05,        // Byte Count
        0xCD, 0x6B, 0xB2, 0x0E, 0x1B  // Coil data
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：读取离散输入 (0x02)
TEST(ModbusTcpDecoderTest, ReadDiscreteInputs) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x00, 0x02,  // Transaction ID
        0x00, 0x00,  // Protocol ID
        0x00, 0x06,  // Length
        0x01,        // Unit ID
        0x02,        // Function Code: Read Discrete Inputs
        0x00, 0xC4,  // Start Address
        0x00, 0x16   // Quantity: 22
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：读取保持寄存器 (0x03)
TEST(ModbusTcpDecoderTest, ReadHoldingRegisters) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x00, 0x01,  // Transaction ID
        0x00, 0x00,  // Protocol ID
        0x00, 0x06,  // Length
        0x01,        // Unit ID
        0x03,        // Function Code: Read Holding Registers
        0x00, 0xC8,  // Start Address: 200
        0x00, 0x0A   // Quantity: 10 registers
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：读取保持寄存器响应 (0x03)
TEST(ModbusTcpDecoderTest, ReadHoldingRegistersResponse) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x00, 0x01,  // Transaction ID
        0x00, 0x00,  // Protocol ID
        0x00, 0x07,  // Length
        0x01,        // Unit ID
        0x03,        // Function Code
        0x04,        // Byte Count
        0x00, 0x0A,  // Register 1: 10
        0x00, 0x14   // Register 2: 20
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：读取输入寄存器 (0x04)
TEST(ModbusTcpDecoderTest, ReadInputRegisters) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x00, 0x03,  // Transaction ID
        0x00, 0x00,  // Protocol ID
        0x00, 0x06,  // Length
        0x01,        // Unit ID
        0x04,        // Function Code: Read Input Registers
        0x00, 0x08,  // Start Address
        0x00, 0x01   // Quantity: 1
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：写单个线圈 (0x05)
TEST(ModbusTcpDecoderTest, WriteSingleCoil) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x00, 0x04,  // Transaction ID
        0x00, 0x00,  // Protocol ID
        0x00, 0x06,  // Length
        0x01,        // Unit ID
        0x05,        // Function Code: Write Single Coil
        0x00, 0xAC,  // Address: 172
        0xFF, 0x00   // Value: ON (0xFF00)
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：写单个寄存器 (0x06)
TEST(ModbusTcpDecoderTest, WriteSingleRegister) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x00, 0x05,  // Transaction ID
        0x00, 0x00,  // Protocol ID
        0x00, 0x06,  // Length
        0x01,        // Unit ID
        0x06,        // Function Code: Write Single Register
        0x00, 0x01,  // Address: 1
        0x00, 0x03   // Value: 3
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：诊断功能 (0x08)
TEST(ModbusTcpDecoderTest, Diagnostics) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x00, 0x06,  // Transaction ID
        0x00, 0x00,  // Protocol ID
        0x00, 0x06,  // Length
        0x01,        // Unit ID
        0x08,        // Function Code: Diagnostics
        0x00, 0x00,  // Subfunction: Return Query Data
        0xA5, 0x37   // Data
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：写多个线圈 (0x0F)
TEST(ModbusTcpDecoderTest, WriteMultipleCoils) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x00, 0x07,  // Transaction ID
        0x00, 0x00,  // Protocol ID
        0x00, 0x09,  // Length
        0x01,        // Unit ID
        0x0F,        // Function Code: Write Multiple Coils
        0x00, 0x13,  // Start Address: 19
        0x00, 0x0A,  // Quantity: 10 coils
        0x02,        // Byte Count
        0xCD, 0x01   // Coil data
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：写多个寄存器 (0x10)
TEST(ModbusTcpDecoderTest, WriteMultipleRegisters) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x00, 0x08,  // Transaction ID
        0x00, 0x00,  // Protocol ID
        0x00, 0x0B,  // Length
        0x01,        // Unit ID
        0x10,        // Function Code: Write Multiple Registers
        0x00, 0x01,  // Start Address: 1
        0x00, 0x02,  // Quantity: 2 registers
        0x04,        // Byte Count
        0x00, 0x0A,  // Register 1: 10
        0x01, 0x02   // Register 2: 258
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：掩码写寄存器 (0x16)
TEST(ModbusTcpDecoderTest, MaskWriteRegister) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x00, 0x09,  // Transaction ID
        0x00, 0x00,  // Protocol ID
        0x00, 0x08,  // Length
        0x01,        // Unit ID
        0x16,        // Function Code: Mask Write Register
        0x00, 0x04,  // Address: 4
        0x00, 0xF2,  // AND Mask
        0x00, 0x25   // OR Mask
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：读写多个寄存器 (0x17)
TEST(ModbusTcpDecoderTest, ReadWriteMultipleRegisters) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x00, 0x0A,  // Transaction ID
        0x00, 0x00,  // Protocol ID
        0x00, 0x11,  // Length
        0x01,        // Unit ID
        0x17,        // Function Code: Read/Write Multiple Registers
        0x00, 0x03,  // Read Start Address: 3
        0x00, 0x06,  // Read Quantity: 6
        0x00, 0x0E,  // Write Start Address: 14
        0x00, 0x03,  // Write Quantity: 3
        0x06,        // Write Byte Count
        0x00, 0xFF,  // Write Register 1
        0x00, 0xFF,  // Write Register 2
        0x00, 0xFF   // Write Register 3
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：读FIFO队列 (0x18)
TEST(ModbusTcpDecoderTest, ReadFIFOQueue) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x00, 0x0B,  // Transaction ID
        0x00, 0x00,  // Protocol ID
        0x00, 0x04,  // Length
        0x01,        // Unit ID
        0x18,        // Function Code: Read FIFO Queue
        0x04, 0xDE   // FIFO Address
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：异常响应 - 非法功能
TEST(ModbusTcpDecoderTest, ExceptionIllegalFunction) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x00, 0x01,  // Transaction ID
        0x00, 0x00,  // Protocol ID
        0x00, 0x03,  // Length
        0x01,        // Unit ID
        0x81,        // Exception: Read Coils (0x01 | 0x80)
        0x01         // Exception Code: Illegal Function
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：异常响应 - 非法数据地址
TEST(ModbusTcpDecoderTest, ExceptionIllegalDataAddress) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x00, 0x01,  // Transaction ID
        0x00, 0x00,  // Protocol ID
        0x00, 0x03,  // Length
        0x01,        // Unit ID
        0x83,        // Exception: Read Holding Registers (0x03 | 0x80)
        0x02         // Exception Code: Illegal Data Address
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：异常响应 - 非法数据值
TEST(ModbusTcpDecoderTest, ExceptionIllegalDataValue) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x00, 0x01,  // Transaction ID
        0x00, 0x00,  // Protocol ID
        0x00, 0x03,  // Length
        0x01,        // Unit ID
        0x90,        // Exception: Write Multiple Registers (0x10 | 0x80)
        0x03         // Exception Code: Illegal Data Value
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：流式解析 - 分段接收
TEST(ModbusTcpDecoderTest, StreamingParse) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 完整的Modbus TCP帧
    const uint8_t pkt[] = {
        0x00, 0x01,  // Transaction ID
        0x00, 0x00,  // Protocol ID
        0x00, 0x06,  // Length
        0x01,        // Unit ID
        0x03,        // Function Code
        0x00, 0x6B,  // Start Address
        0x00, 0x03   // Quantity
    };

    uint8_t out[2048] = {0};

    // 第一次：只发送MBAP头的前4字节
    size_t n1 = d->decode(d, pkt, 4, false, out, sizeof(out));
    EXPECT_EQ(n1, 0u);

    // 第二次：发送MBAP头的剩余3字节
    size_t n2 = d->decode(d, pkt + 4, 3, false, out, sizeof(out));
    EXPECT_EQ(n2, 0u);

    // 第三次：发送功能码和PDU数据
    size_t n3 = d->decode(d, pkt + 7, sizeof(pkt) - 7, true, out, sizeof(out));
    EXPECT_EQ(n3, 0u);

    decoder_destroy(d);
}

// 测试：多帧连续解析
TEST(ModbusTcpDecoderTest, MultipleFrames) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 两个连续的Modbus TCP帧
    const uint8_t pkt[] = {
        // Frame 1: Read Coils
        0x00, 0x01, 0x00, 0x00, 0x00, 0x06, 0x01,
        0x01, 0x00, 0x13, 0x00, 0x25,
        // Frame 2: Read Holding Registers
        0x00, 0x02, 0x00, 0x00, 0x00, 0x06, 0x01,
        0x03, 0x00, 0x6B, 0x00, 0x03
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：无效的协议ID
TEST(ModbusTcpDecoderTest, InvalidProtocolID) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x00, 0x01,  // Transaction ID
        0x00, 0x01,  // Protocol ID: Invalid (should be 0x0000)
        0x00, 0x06,  // Length
        0x01,        // Unit ID
        0x03,        // Function Code
        0x00, 0x6B,  // Start Address
        0x00, 0x03   // Quantity
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u); // 应该继续解析，但会记录警告

    decoder_destroy(d);
}

// 测试：无效的长度字段
TEST(ModbusTcpDecoderTest, InvalidLength) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const uint8_t pkt[] = {
        0x00, 0x01,  // Transaction ID
        0x00, 0x00,  // Protocol ID
        0x00, 0x01,  // Length: Invalid (too short)
        0x01,        // Unit ID
        0x03         // Function Code (incomplete)
    };
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：重置功能
TEST(ModbusTcpDecoderTest, ResetDecoder) {
    Decoder* d = modbus_tcp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 发送部分数据
    const uint8_t pkt1[] = {0x00, 0x01, 0x00, 0x00};
    uint8_t out[2048] = {0};
    d->decode(d, pkt1, sizeof(pkt1), false, out, sizeof(out));

    // 重置解码器
    d->reset(d);

    // 发送完整帧
    const uint8_t pkt2[] = {
        0x00, 0x02, 0x00, 0x00, 0x00, 0x06, 0x01,
        0x03, 0x00, 0x6B, 0x00, 0x03
    };
    size_t n = d->decode(d, pkt2, sizeof(pkt2), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
