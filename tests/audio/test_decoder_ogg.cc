#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/audio/decoder_ogg.h"
#include "decoder.h"
}

// 测试OGG解码器创建和销毁
TEST(OggDecoderTest, CreateAndDestroy) {
    Decoder* decoder = ogg_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 检查解码器协议
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "ogg");

    // 测试初始化和重置
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);

    // 销毁解码器
    decoder_destroy(decoder);
}

// 测试OGG页头解析
TEST(OggDecoderTest, PageHeaderParsing) {
    Decoder* decoder = ogg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建一个简单的OGG页头 (27字节 + 段表)
    uint8_t ogg_header[32] = {
        // 捕获模式: 'OggS'
        'O', 'g', 'g', 'S',
        // 版本: 0
        0x00,
        // 页类型: 0 (正常)
        0x00,
        // 颗粒位置: 0
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        // 序列号: 1
        0x00, 0x00, 0x00, 0x01,
        // 校验和: 0 (简化)
        0x00, 0x00, 0x00, 0x00,
        // 段数: 1
        0x01,
        // 段大小: 0 (页结束)
        0x00
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, ogg_header, sizeof(ogg_header),
                                   false, output, sizeof(output));
    // decode函数返回0表示流式处理中，等待更多数据
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试无效OGG页头
TEST(OggDecoderTest, InvalidPageHeader) {
    Decoder* decoder = ogg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 无效的OGG页头 (错误的捕获模式)
    uint8_t invalid_header[32] = {
        'O', 'g', 'g', 'X',  // 应该是'OggS'
        0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x01,
        0x00, 0x00, 0x00, 0x00,
        0x01,
        0x00
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, invalid_header, sizeof(invalid_header),
                                   false, output, sizeof(output));
    // 应该能处理（可能返回0）
    // 主要测试是不崩溃

    decoder_destroy(decoder);
}

// 测试流式处理
TEST(OggDecoderTest, StreamingProcessing) {
    Decoder* decoder = ogg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建简单的OGG数据
    uint8_t ogg_data[64];
    size_t offset = 0;

    // OGG页头
    // 捕获模式
    ogg_data[offset++] = 'O'; ogg_data[offset++] = 'g';
    ogg_data[offset++] = 'g'; ogg_data[offset++] = 'S';
    // 版本
    ogg_data[offset++] = 0x00;
    // 页类型
    ogg_data[offset++] = 0x00;
    // 颗粒位置 (8字节)
    for (int i = 0; i < 8; i++) ogg_data[offset++] = 0x00;
    // 序列号
    ogg_data[offset++] = 0x00; ogg_data[offset++] = 0x00;
    ogg_data[offset++] = 0x00; ogg_data[offset++] = 0x01;
    // 校验和
    for (int i = 0; i < 4; i++) ogg_data[offset++] = 0x00;
    // 段数
    ogg_data[offset++] = 0x01;
    // 段大小
    ogg_data[offset++] = 0x00;

    // 填充一些数据
    for (int i = 0; i < 40; i++) {
        ogg_data[offset++] = (uint8_t)(i % 256);
    }

    uint8_t output[2048];

    // 分两次解码
    size_t chunk1 = 32;
    size_t result1 = decoder_decode(decoder, ogg_data, chunk1, false, output, sizeof(output));
    EXPECT_EQ(result1, 0);

    size_t result2 = decoder_decode(decoder, ogg_data + chunk1, offset - chunk1, true,
                                   output, sizeof(output));
    // 解码器应该能处理流式数据
    // result2可能是0或非0

    decoder_destroy(decoder);
}

// 测试重置功能
TEST(OggDecoderTest, ResetFunctionality) {
    Decoder* decoder = ogg_decoder_create();
    ASSERT_NE(decoder, nullptr);

    EXPECT_TRUE(decoder_init(decoder));

    // 发送一些数据
    uint8_t ogg_header[32] = {
        'O', 'g', 'g', 'S', 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x01,
        0x00, 0x00, 0x00, 0x00,
        0x01, 0x00
    };
    uint8_t output[1024];
    decoder_decode(decoder, ogg_header, 32, false, output, sizeof(output));

    // 重置解码器
    decoder_reset(decoder);

    // 重置后应该可以重新使用
    decoder_decode(decoder, ogg_header, 32, false, output, sizeof(output));

    decoder_destroy(decoder);
}

// 测试解码器内存管理
TEST(OggDecoderTest, MemoryManagement) {
    // 多次创建和销毁解码器，确保没有内存泄漏
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = ogg_decoder_create();
        ASSERT_NE(decoder, nullptr);

        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

// 测试流式处理边界情况
TEST(OggDecoderTest, StreamingEdgeCases) {
    Decoder* decoder = ogg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t output[1024];

    // 测试空数据
    size_t result = decoder_decode(decoder, nullptr, 0, false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    // 测试无效解码器
    result = decoder_decode(nullptr, output, 10, false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}