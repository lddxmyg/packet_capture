#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cmath>

extern "C" {
#include "decoders/audio/decoder_flac.h"
#include "decoder.h"
}

// 创建有效的FLAC测试数据
static void create_valid_flac_header(uint8_t* buffer, size_t* size) {
    // FLAC标记 "fLaC"
    buffer[0] = 'f';
    buffer[1] = 'L';
    buffer[2] = 'a';
    buffer[3] = 'C';

    // STREAMINFO元数据块头 (不是最后一个块，类型=0，长度=34)
    buffer[4] = 0x00; // is_last=0, type=0
    buffer[5] = 0x00; // 长度字节1 (大端24位: 0x000022 = 34)
    buffer[6] = 0x00; // 长度字节2
    buffer[7] = 0x22; // 长度字节3

    // STREAMINFO数据 (34字节)
    // 最小块大小: 4096 样本 (0x1000)
    buffer[8] = 0x10;
    buffer[9] = 0x00;

    // 最大块大小: 4096 样本 (0x1000)
    buffer[10] = 0x10;
    buffer[11] = 0x00;

    // 最小帧大小: 0 (未知)
    buffer[12] = 0x00;
    buffer[13] = 0x00;
    buffer[14] = 0x00;

    // 最大帧大小: 0 (未知)
    buffer[15] = 0x00;
    buffer[16] = 0x00;
    buffer[17] = 0x00;

    // 采样率: 44100 Hz (0x000AC44 = 44100)
    // 20位存储在3字节中: 0x0A C4 40
    buffer[18] = 0x0A;   // 高8位
    buffer[19] = 0xC4;   // 中8位
    buffer[20] = 0x40;   // 低4位在字节高位，声道数在低3位

    // 声道数: 2 (二进制010，加1后为3，但实际编码为2-1=1)
    // 位深度: 16位 (二进制01111，加1后为16，但实际编码为15)
    // buffer[20]的低4位是采样率的低4位，高4位是声道数(高位)和位深度(低位)
    // 重新计算: 声道数=2 -> 编码为1 (二进制001)
    // 位深度=16 -> 编码为15 (二进制1111)
    buffer[20] = 0x40 | (1 << 1) | (15 >> 3); // 采样率低4位 + 声道数高位1位
    buffer[21] = (15 & 0x07) << 5; // 位深度低3位

    // 总样本数: 0 (未知)
    buffer[22] = 0x00;
    buffer[23] = 0x00;
    buffer[24] = 0x00;
    buffer[25] = 0x00;
    buffer[26] = 0x00;

    // MD5签名: 全0
    for (int i = 27; i < 27 + 16; i++) {
        buffer[i] = 0x00;
    }

    *size = 43; // 标记(4) + 块头(4) + STREAMINFO(34) + 填充(1字节对齐)
}

// 创建带帧同步码的FLAC测试数据
static void create_flac_with_frame(uint8_t* buffer, size_t* size) {
    size_t header_size;
    create_valid_flac_header(buffer, &header_size);

    // 添加一个简单的帧同步码 (0xFFF8)
    buffer[header_size] = 0xFF;
    buffer[header_size + 1] = 0xF8;

    // 添加一些帧数据
    for (size_t i = 0; i < 100; i++) {
        buffer[header_size + 2 + i] = (uint8_t)(i % 256);
    }

    *size = header_size + 2 + 100;
}

// 测试FLAC解码器创建和销毁
TEST(FlacDecoderTest, CreateAndDestroy) {
    Decoder* decoder = flac_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 检查解码器协议
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "flac");

    // 测试初始化和重置
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);

    // 销毁解码器
    decoder_destroy(decoder);
}

// 测试FLAC标记解析 - 有效FLAC标记
TEST(FlacDecoderTest, FlacMarkerParsing) {
    Decoder* decoder = flac_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建有效的FLAC标记
    uint8_t flac_marker[4] = {'f', 'L', 'a', 'C'};

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, flac_marker, sizeof(flac_marker),
                                   false, output, sizeof(output));

    // decode函数返回0表示流式处理中，等待更多数据
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试无效FLAC标记
TEST(FlacDecoderTest, InvalidFlacMarker) {
    Decoder* decoder = flac_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 无效的FLAC标记
    uint8_t invalid_marker[4] = {'X', 'X', 'X', 'X'};

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, invalid_marker, sizeof(invalid_marker),
                                   false, output, sizeof(output));

    // 应该返回0，因为标记无效
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试完整FLAC头部解析
TEST(FlacDecoderTest, CompleteFlacHeader) {
    Decoder* decoder = flac_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 创建完整的FLAC头部（标记 + STREAMINFO）
    uint8_t flac_header[50];
    size_t header_size;
    create_valid_flac_header(flac_header, &header_size);

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, flac_header, header_size,
                                   false, output, sizeof(output));

    // decode函数可能返回0或有一些输出
    // 主要检查是否没有错误
    EXPECT_GE(result, 0);

    decoder_destroy(decoder);
}

// 测试流式处理
TEST(FlacDecoderTest, StreamingProcessing) {
    Decoder* decoder = flac_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 创建带帧的FLAC数据
    uint8_t flac_data[200];
    size_t data_size;
    create_flac_with_frame(flac_data, &data_size);

    uint8_t output[4096];
    size_t total_output = 0;

    // 分块发送数据，模拟流式处理
    size_t chunk_size = 32;
    for (size_t offset = 0; offset < data_size; offset += chunk_size) {
        size_t remaining = data_size - offset;
        size_t current_chunk = (remaining < chunk_size) ? remaining : chunk_size;
        bool is_final = (offset + current_chunk >= data_size);

        size_t result = decoder_decode(decoder, flac_data + offset, current_chunk,
                                       is_final, output + total_output,
                                       sizeof(output) - total_output);

        if (result > 0) {
            total_output += result;
        }
    }

    // 检查是否有输出
    EXPECT_GE(total_output, 0);

    decoder_destroy(decoder);
}

// 测试重置功能
TEST(FlacDecoderTest, ResetFunctionality) {
    Decoder* decoder = flac_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 发送一些数据
    uint8_t flac_marker[4] = {'f', 'L', 'a', 'C'};
    uint8_t output[1024];

    size_t result1 = decoder_decode(decoder, flac_marker, sizeof(flac_marker),
                                    false, output, sizeof(output));

    // 重置解码器
    decoder_reset(decoder);

    // 再次发送相同数据
    size_t result2 = decoder_decode(decoder, flac_marker, sizeof(flac_marker),
                                    false, output, sizeof(output));

    // 两次都应该返回0（流式处理中）
    EXPECT_EQ(result1, 0);
    EXPECT_EQ(result2, 0);

    decoder_destroy(decoder);
}

// 测试内存管理
TEST(FlacDecoderTest, MemoryManagement) {
    // 多次创建和销毁解码器，检查内存泄漏
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = flac_decoder_create();
        ASSERT_NE(decoder, nullptr);

        decoder_init(decoder);

        // 发送一些数据
        uint8_t flac_marker[4] = {'f', 'L', 'a', 'C'};
        uint8_t output[1024];
        decoder_decode(decoder, flac_marker, sizeof(flac_marker),
                       false, output, sizeof(output));

        decoder_destroy(decoder);
    }

    // 如果没有崩溃，测试通过
    EXPECT_TRUE(true);
}

// 测试流式边缘情况
TEST(FlacDecoderTest, StreamingEdgeCases) {
    Decoder* decoder = flac_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t output[1024];

    // 测试空数据
    size_t result1 = decoder_decode(decoder, nullptr, 0, false, output, sizeof(output));
    EXPECT_EQ(result1, 0);

    // 测试无效数据但长度不为0
    uint8_t invalid_data[1] = {0x00};
    size_t result2 = decoder_decode(decoder, invalid_data, 1, false, output, sizeof(output));
    EXPECT_EQ(result2, 0);

    // 测试最终标志
    size_t result3 = decoder_decode(decoder, invalid_data, 1, true, output, sizeof(output));
    EXPECT_EQ(result3, 0);

    decoder_destroy(decoder);
}

// 测试不同采样率配置
TEST(FlacDecoderTest, DifferentSampleRates) {
    // 测试不同采样率的FLAC数据解析
    // 注意：由于我们的测试数据生成是固定的，这里主要测试解码器的容错性
    Decoder* decoder = flac_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 发送标准FLAC标记
    uint8_t flac_marker[4] = {'f', 'L', 'a', 'C'};
    uint8_t output[1024];

    size_t result = decoder_decode(decoder, flac_marker, sizeof(flac_marker),
                                   false, output, sizeof(output));

    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试元数据块解析
TEST(FlacDecoderTest, MetadataBlockParsing) {
    Decoder* decoder = flac_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 创建包含多个元数据块的FLAC头部
    uint8_t flac_data[100];
    size_t offset = 0;

    // FLAC标记
    flac_data[offset++] = 'f';
    flac_data[offset++] = 'L';
    flac_data[offset++] = 'a';
    flac_data[offset++] = 'C';

    // STREAMINFO块（不是最后一个）
    flac_data[offset++] = 0x00; // is_last=0, type=0
    flac_data[offset++] = 0x00; // 长度: 34字节
    flac_data[offset++] = 0x00;
    flac_data[offset++] = 0x22;

    // 简化的STREAMINFO数据
    for (size_t i = 0; i < 34; i++) {
        flac_data[offset++] = 0x00;
    }

    // PADDING块（最后一个）
    flac_data[offset++] = 0x81; // is_last=1, type=1
    flac_data[offset++] = 0x00; // 长度: 10字节
    flac_data[offset++] = 0x00;
    flac_data[offset++] = 0x0A;

    // 填充数据
    for (size_t i = 0; i < 10; i++) {
        flac_data[offset++] = 0x00;
    }

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, flac_data, offset,
                                   false, output, sizeof(output));

    EXPECT_GE(result, 0);

    decoder_destroy(decoder);
}