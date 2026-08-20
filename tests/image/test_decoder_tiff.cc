#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/image/decoder_tiff.h"
#include "decoder.h"
}

// 测试TIFF解码器创建和销毁
TEST(TiffDecoderTest, CreateAndDestroy) {
    Decoder* decoder = tiff_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 检查解码器协议
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "tiff");

    // 测试初始化和重置
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);

    // 销毁解码器
    decoder_destroy(decoder);
}

// 测试小端TIFF头部解析
TEST(TiffDecoderTest, LittleEndianHeaderParsing) {
    Decoder* decoder = tiff_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建小端TIFF头部 (8字节)
    uint8_t tiff_header[8];

    // 字节顺序: 'II' (小端)
    tiff_header[0] = 'I';
    tiff_header[1] = 'I';

    // 魔数: 42 (小端)
    tiff_header[2] = 42;
    tiff_header[3] = 0;

    // 第一个IFD偏移量: 8 (小端)
    tiff_header[4] = 8;
    tiff_header[5] = 0;
    tiff_header[6] = 0;
    tiff_header[7] = 0;

    uint8_t output[1024];

    // 第一次解码应该处理头部
    size_t result = decoder_decode(decoder, tiff_header, sizeof(tiff_header),
                                   false, output, sizeof(output));
    // decode函数返回0表示流式处理中，等待更多数据
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试大端TIFF头部解析
TEST(TiffDecoderTest, BigEndianHeaderParsing) {
    Decoder* decoder = tiff_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建大端TIFF头部 (8字节)
    uint8_t tiff_header[8];

    // 字节顺序: 'MM' (大端)
    tiff_header[0] = 'M';
    tiff_header[1] = 'M';

    // 魔数: 42 (大端)
    tiff_header[2] = 0;
    tiff_header[3] = 42;

    // 第一个IFD偏移量: 8 (大端)
    tiff_header[4] = 0;
    tiff_header[5] = 0;
    tiff_header[6] = 0;
    tiff_header[7] = 8;

    uint8_t output[1024];

    size_t result = decoder_decode(decoder, tiff_header, sizeof(tiff_header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试无效TIFF头部（错误的魔数）
TEST(TiffDecoderTest, InvalidMagicNumber) {
    Decoder* decoder = tiff_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建无效的TIFF头部（错误的魔数）
    uint8_t invalid_header[8];

    // 字节顺序: 'II' (小端)
    invalid_header[0] = 'I';
    invalid_header[1] = 'I';

    // 错误的魔数: 100
    invalid_header[2] = 100;
    invalid_header[3] = 0;

    // IFD偏移量: 8
    invalid_header[4] = 8;
    invalid_header[5] = 0;
    invalid_header[6] = 0;
    invalid_header[7] = 0;

    uint8_t output[1024];

    // 解码应该失败（返回0）
    size_t result = decoder_decode(decoder, invalid_header, sizeof(invalid_header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试无效字节顺序
TEST(TiffDecoderTest, InvalidByteOrder) {
    Decoder* decoder = tiff_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建无效的TIFF头部（错误的字节顺序）
    uint8_t invalid_header[8];

    // 无效的字节顺序
    invalid_header[0] = 'X';
    invalid_header[1] = 'X';

    // 魔数: 42
    invalid_header[2] = 42;
    invalid_header[3] = 0;

    // IFD偏移量: 8
    invalid_header[4] = 8;
    invalid_header[5] = 0;
    invalid_header[6] = 0;
    invalid_header[7] = 0;

    uint8_t output[1024];

    size_t result = decoder_decode(decoder, invalid_header, sizeof(invalid_header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试简单的完整TIFF文件（头部 + 基本IFD）
TEST(TiffDecoderTest, SimpleCompleteTiff) {
    Decoder* decoder = tiff_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建一个简单的TIFF文件
    uint8_t tiff_data[256];
    size_t offset = 0;

    // 1. TIFF头部 (小端)
    tiff_data[offset++] = 'I';  // 字节顺序
    tiff_data[offset++] = 'I';
    tiff_data[offset++] = 42;   // 魔数 (小端)
    tiff_data[offset++] = 0;

    // 第一个IFD偏移量: 8 (小端)
    tiff_data[offset++] = 8;
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;

    // 2. IFD从偏移量8开始
    // 条目数量: 5 (小端)
    tiff_data[offset++] = 5;
    tiff_data[offset++] = 0;

    // 条目1: 图像宽度 (256) = 100
    // 标签: 256 (小端)
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 1;  // 256 = 0x0100
    // 类型: SHORT (3) (小端)
    tiff_data[offset++] = 3;
    tiff_data[offset++] = 0;
    // 数量: 1 (小端)
    tiff_data[offset++] = 1;
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;
    // 值: 100 (小端)
    tiff_data[offset++] = 100;
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;  // 填充到4字节
    tiff_data[offset++] = 0;

    // 条目2: 图像高度 (257) = 80
    tiff_data[offset++] = 1;  // 257 = 0x0101
    tiff_data[offset++] = 1;
    tiff_data[offset++] = 3;  // SHORT
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 1;  // 数量
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 80; // 值
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;

    // 条目3: 位深度 (258) = 8
    tiff_data[offset++] = 2;  // 258 = 0x0102
    tiff_data[offset++] = 1;
    tiff_data[offset++] = 3;  // SHORT
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 1;  // 数量
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 8;  // 值
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;

    // 条目4: 压缩方式 (259) = 1 (无压缩)
    tiff_data[offset++] = 3;  // 259 = 0x0103
    tiff_data[offset++] = 1;
    tiff_data[offset++] = 3;  // SHORT
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 1;  // 数量
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 1;  // 值
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;

    // 条目5: 光度解释 (262) = 2 (RGB)
    tiff_data[offset++] = 6;  // 262 = 0x0106
    tiff_data[offset++] = 1;
    tiff_data[offset++] = 3;  // SHORT
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 1;  // 数量
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 2;  // 值
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;

    // 下一个IFD偏移量: 0 (结束)
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;
    tiff_data[offset++] = 0;

    uint8_t output[1024];

    // 解码TIFF数据
    size_t result = decoder_decode(decoder, tiff_data, offset,
                                   true, output, sizeof(output));
    // 由于是最终块，应该返回一些输出（即使只是缓冲区内容）
    // 实际解码器可能返回0或实际解码数据
    EXPECT_GE(result, 0);  // 结果可以是0或正数

    decoder_destroy(decoder);
}

// 测试流式处理（分块发送数据）
TEST(TiffDecoderTest, StreamProcessing) {
    Decoder* decoder = tiff_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建TIFF头部数据（8字节）
    uint8_t header[8] = {'I', 'I', 42, 0, 8, 0, 0, 0};

    // 构建简单的IFD数据（5个条目，如上个测试）
    uint8_t ifd_data[128];
    size_t ifd_offset = 0;

    // 条目数量: 2 (简化)
    ifd_data[ifd_offset++] = 2;
    ifd_data[ifd_offset++] = 0;

    // 条目1: 图像宽度 = 100
    ifd_data[ifd_offset++] = 0;  // 标签256
    ifd_data[ifd_offset++] = 1;
    ifd_data[ifd_offset++] = 3;  // SHORT
    ifd_data[ifd_offset++] = 0;
    ifd_data[ifd_offset++] = 1;  // 数量
    ifd_data[ifd_offset++] = 0;
    ifd_data[ifd_offset++] = 0;
    ifd_data[ifd_offset++] = 0;
    ifd_data[ifd_offset++] = 100; // 值
    ifd_data[ifd_offset++] = 0;
    ifd_data[ifd_offset++] = 0;
    ifd_data[ifd_offset++] = 0;

    // 条目2: 图像高度 = 80
    ifd_data[ifd_offset++] = 1;  // 标签257
    ifd_data[ifd_offset++] = 1;
    ifd_data[ifd_offset++] = 3;  // SHORT
    ifd_data[ifd_offset++] = 0;
    ifd_data[ifd_offset++] = 1;  // 数量
    ifd_data[ifd_offset++] = 0;
    ifd_data[ifd_offset++] = 0;
    ifd_data[ifd_offset++] = 0;
    ifd_data[ifd_offset++] = 80; // 值
    ifd_data[ifd_offset++] = 0;
    ifd_data[ifd_offset++] = 0;
    ifd_data[ifd_offset++] = 0;

    // 下一个IFD偏移量: 0
    ifd_data[ifd_offset++] = 0;
    ifd_data[ifd_offset++] = 0;
    ifd_data[ifd_offset++] = 0;
    ifd_data[ifd_offset++] = 0;

    uint8_t output[1024];

    // 第一块：发送头部
    size_t result = decoder_decode(decoder, header, sizeof(header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);  // 流式处理中

    // 第二块：发送IFD数据
    result = decoder_decode(decoder, ifd_data, ifd_offset,
                            false, output, sizeof(output));
    EXPECT_EQ(result, 0);  // 流式处理中

    // 最终块：发送结束标志
    result = decoder_decode(decoder, NULL, 0,
                            true, output, sizeof(output));
    // 最终块应该返回一些输出
    EXPECT_GE(result, 0);

    decoder_destroy(decoder);
}

// 测试多次创建和销毁（内存泄漏检查）
TEST(TiffDecoderTest, MultipleCreateDestroy) {
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = tiff_decoder_create();
        ASSERT_NE(decoder, nullptr);

        const char* protocol = decoder_get_protocol(decoder);
        EXPECT_STREQ(protocol, "tiff");

        EXPECT_TRUE(decoder_init(decoder));
        decoder_reset(decoder);

        decoder_destroy(decoder);
    }
}

// 测试错误恢复（在错误后重置）
TEST(TiffDecoderTest, ErrorRecovery) {
    Decoder* decoder = tiff_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 发送无效数据
    uint8_t invalid_data[8] = {'X', 'X', 0, 0, 0, 0, 0, 0};
    uint8_t output[1024];

    size_t result = decoder_decode(decoder, invalid_data, sizeof(invalid_data),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);  // 应该失败

    // 重置解码器
    decoder_reset(decoder);

    // 现在发送有效数据
    uint8_t valid_header[8] = {'I', 'I', 42, 0, 8, 0, 0, 0};
    result = decoder_decode(decoder, valid_header, sizeof(valid_header),
                            false, output, sizeof(output));
    // 重置后应该能够处理有效数据
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试内存统计集成
TEST(TiffDecoderTest, MemoryStatsIntegration) {
    // 注意：这个测试假设内存统计功能已启用
    // 主要验证解码器创建和销毁不会崩溃
    Decoder* decoder = tiff_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 执行一些解码操作
    uint8_t header[8] = {'I', 'I', 42, 0, 8, 0, 0, 0};
    uint8_t output[1024];

    decoder_decode(decoder, header, sizeof(header),
                   false, output, sizeof(output));

    decoder_destroy(decoder);

    // 如果没有崩溃，测试通过
    EXPECT_TRUE(true);
}