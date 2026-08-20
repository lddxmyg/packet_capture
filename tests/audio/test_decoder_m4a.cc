#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/audio/decoder_m4a.h"
#include "decoder.h"
}

// 测试M4A解码器创建和销毁
TEST(M4aDecoderTest, CreateAndDestroy) {
    Decoder* decoder = m4a_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 检查解码器协议
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "m4a");

    // 测试初始化和重置
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);

    // 销毁解码器
    decoder_destroy(decoder);
}

// 测试ftyp原子解析
TEST(M4aDecoderTest, FtypAtomParsing) {
    Decoder* decoder = m4a_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建一个简单的ftyp原子 (12字节头 + 品牌)
    uint8_t ftyp_atom[24] = {
        // 原子大小: 24 (大端)
        0x00, 0x00, 0x00, 0x18,
        // 原子类型: 'ftyp'
        'f', 't', 'y', 'p',
        // 主要品牌: 'M4A '
        'M', '4', 'A', ' ',
        // 次要版本: 0
        0x00, 0x00, 0x00, 0x00,
        // 兼容品牌: 'M4A ', 'mp42'
        'M', '4', 'A', ' ',
        'm', 'p', '4', '2'
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, ftyp_atom, sizeof(ftyp_atom),
                                   false, output, sizeof(output));
    // decode函数返回0表示流式处理中，等待更多数据
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试无效ftyp原子
TEST(M4aDecoderTest, InvalidFtypAtom) {
    Decoder* decoder = m4a_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 无效的ftyp原子 (大小太小)
    uint8_t invalid_atom[8] = {
        0x00, 0x00, 0x00, 0x08,
        'f', 't', 'y', 'p'
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, invalid_atom, sizeof(invalid_atom),
                                   false, output, sizeof(output));
    // 应该能处理（可能返回0）
    // 主要测试是不崩溃

    decoder_destroy(decoder);
}

// 测试流式处理
TEST(M4aDecoderTest, StreamingProcessing) {
    Decoder* decoder = m4a_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建简单的MP4数据
    uint8_t mp4_data[64];
    size_t offset = 0;

    // ftyp原子 (24字节)
    // 原子大小
    mp4_data[offset++] = 0x00; mp4_data[offset++] = 0x00;
    mp4_data[offset++] = 0x00; mp4_data[offset++] = 0x18;
    // 类型
    mp4_data[offset++] = 'f'; mp4_data[offset++] = 't';
    mp4_data[offset++] = 'y'; mp4_data[offset++] = 'p';
    // 主要品牌
    mp4_data[offset++] = 'M'; mp4_data[offset++] = '4';
    mp4_data[offset++] = 'A'; mp4_data[offset++] = ' ';
    // 次要版本
    mp4_data[offset++] = 0x00; mp4_data[offset++] = 0x00;
    mp4_data[offset++] = 0x00; mp4_data[offset++] = 0x00;
    // 兼容品牌
    mp4_data[offset++] = 'M'; mp4_data[offset++] = '4';
    mp4_data[offset++] = 'A'; mp4_data[offset++] = ' ';
    mp4_data[offset++] = 'm'; mp4_data[offset++] = 'p';
    mp4_data[offset++] = '4'; mp4_data[offset++] = '2';

    // 填充一些数据
    for (int i = 0; i < 40; i++) {
        mp4_data[offset++] = (uint8_t)(i % 256);
    }

    uint8_t output[2048];

    // 分两次解码
    size_t chunk1 = 32;
    size_t result1 = decoder_decode(decoder, mp4_data, chunk1, false, output, sizeof(output));
    EXPECT_EQ(result1, 0);

    size_t result2 = decoder_decode(decoder, mp4_data + chunk1, offset - chunk1, true,
                                   output, sizeof(output));
    // 解码器应该能处理流式数据
    // result2可能是0或非0

    decoder_destroy(decoder);
}

// 测试重置功能
TEST(M4aDecoderTest, ResetFunctionality) {
    Decoder* decoder = m4a_decoder_create();
    ASSERT_NE(decoder, nullptr);

    EXPECT_TRUE(decoder_init(decoder));

    // 发送一些数据
    uint8_t ftyp_atom[24] = {
        0x00, 0x00, 0x00, 0x18, 'f', 't', 'y', 'p',
        'M', '4', 'A', ' ', 0x00, 0x00, 0x00, 0x00,
        'M', '4', 'A', ' ', 'm', 'p', '4', '2'
    };
    uint8_t output[1024];
    decoder_decode(decoder, ftyp_atom, 24, false, output, sizeof(output));

    // 重置解码器
    decoder_reset(decoder);

    // 重置后应该可以重新使用
    decoder_decode(decoder, ftyp_atom, 24, false, output, sizeof(output));

    decoder_destroy(decoder);
}

// 测试解码器内存管理
TEST(M4aDecoderTest, MemoryManagement) {
    // 多次创建和销毁解码器，确保没有内存泄漏
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = m4a_decoder_create();
        ASSERT_NE(decoder, nullptr);

        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

// 测试流式处理边界情况
TEST(M4aDecoderTest, StreamingEdgeCases) {
    Decoder* decoder = m4a_decoder_create();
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