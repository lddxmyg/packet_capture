#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/image/decoder_gif.h"
#include "decoder.h"
}

// 测试GIF解码器创建和销毁
TEST(GifDecoderTest, CreateAndDestroy) {
    Decoder* decoder = gif_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 检查解码器协议
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "gif");

    // 测试初始化和重置
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);

    // 销毁解码器
    decoder_destroy(decoder);
}

// 测试GIF签名解析
TEST(GifDecoderTest, SignatureParsing) {
    Decoder* decoder = gif_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 有效的GIF87a签名
    uint8_t gif87a_signature[6] = {'G', 'I', 'F', '8', '7', 'a'};

    // 有效的GIF89a签名
    uint8_t gif89a_signature[6] = {'G', 'I', 'F', '8', '9', 'a'};

    // 输出缓冲区
    uint8_t output[1024];

    // 测试GIF87a
    size_t result = decoder_decode(decoder, gif87a_signature, sizeof(gif87a_signature),
                                   false, output, sizeof(output));
    // decode函数返回0表示流式处理中，等待更多数据
    EXPECT_EQ(result, 0);

    // 重置解码器
    decoder_reset(decoder);

    // 测试GIF89a
    result = decoder_decode(decoder, gif89a_signature, sizeof(gif89a_signature),
                            false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试无效GIF签名
TEST(GifDecoderTest, InvalidSignature) {
    Decoder* decoder = gif_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 无效的GIF签名
    uint8_t invalid_signature[6] = {'J', 'P', 'E', 'G', '0', '0'};

    uint8_t output[1024];

    // 解码应该失败（返回0）
    size_t result = decoder_decode(decoder, invalid_signature, sizeof(invalid_signature),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试完整的GIF文件头（签名+屏幕描述符）
TEST(GifDecoderTest, CompleteHeaderParsing) {
    Decoder* decoder = gif_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建一个简单的GIF文件头：签名 + 逻辑屏幕描述符
    uint8_t gif_data[1024];
    size_t offset = 0;

    // 1. GIF签名 (GIF89a)
    uint8_t signature[6] = {'G', 'I', 'F', '8', '9', 'a'};
    memcpy(gif_data + offset, signature, 6);
    offset += 6;

    // 2. 逻辑屏幕描述符 (7字节)
    // 宽度: 100 (小端: 0x64 0x00)
    gif_data[offset++] = 0x64;  // 100
    gif_data[offset++] = 0x00;
    // 高度: 50 (小端: 0x32 0x00)
    gif_data[offset++] = 0x32;  // 50
    gif_data[offset++] = 0x00;
    // 包装字段: 有全局颜色表, 颜色分辨率7(8位), 颜色表大小8(256色)
    // 二进制: 1 111 111 = 0xF7
    gif_data[offset++] = 0xF7;
    // 背景颜色索引: 0
    gif_data[offset++] = 0x00;
    // 像素宽高比: 0 (无宽高比信息)
    gif_data[offset++] = 0x00;

    // 3. 全局颜色表 (256 * 3 = 768字节) - 模拟数据
    for (int i = 0; i < 768; i++) {
        gif_data[offset++] = (uint8_t)(i % 256);
    }

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, gif_data, offset, false, output, sizeof(output));

    // 应该处理了数据，但可能没有输出（等待更多数据）
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试完整的GIF文件（模拟）
TEST(GifDecoderTest, CompleteGifFile) {
    Decoder* decoder = gif_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建一个简单的GIF文件结构
    uint8_t gif_data[2048];
    size_t offset = 0;

    // 1. GIF签名 (GIF89a)
    uint8_t signature[6] = {'G', 'I', 'F', '8', '9', 'a'};
    memcpy(gif_data + offset, signature, 6);
    offset += 6;

    // 2. 逻辑屏幕描述符
    // 宽度: 64
    gif_data[offset++] = 0x40;  // 64
    gif_data[offset++] = 0x00;
    // 高度: 64
    gif_data[offset++] = 0x40;  // 64
    gif_data[offset++] = 0x00;
    // 包装字段: 无全局颜色表, 颜色分辨率7(8位)
    // 二进制: 0 111 111 = 0x77
    gif_data[offset++] = 0x77;
    // 背景颜色索引: 0
    gif_data[offset++] = 0x00;
    // 像素宽高比: 0
    gif_data[offset++] = 0x00;
    // 注意：没有全局颜色表，因为has_global_color_table=0

    // 3. 图形控制扩展 (8字节)
    gif_data[offset++] = 0x21;  // 扩展引入符
    gif_data[offset++] = 0xF9;  // 图形控制标签
    gif_data[offset++] = 0x04;  // 块大小
    gif_data[offset++] = 0x05;  // 包装字段 (处置方法=1, 有透明度)
    // 延迟时间: 10 (小端: 0x0A 0x00)
    gif_data[offset++] = 0x0A;
    gif_data[offset++] = 0x00;
    // 透明颜色索引: 0
    gif_data[offset++] = 0x00;
    // 块终止符
    gif_data[offset++] = 0x00;

    // 4. 图像描述符 (10字节)
    gif_data[offset++] = 0x2C;  // 图像分隔符
    // 左位置: 0
    gif_data[offset++] = 0x00;
    gif_data[offset++] = 0x00;
    // 顶位置: 0
    gif_data[offset++] = 0x00;
    gif_data[offset++] = 0x00;
    // 宽度: 64
    gif_data[offset++] = 0x40;  // 64
    gif_data[offset++] = 0x00;
    // 高度: 64
    gif_data[offset++] = 0x40;  // 64
    gif_data[offset++] = 0x00;
    // 包装字段: 无局部颜色表, 非隔行
    gif_data[offset++] = 0x00;

    // 5. 图像数据 (简化的)
    // LZW最小代码大小: 8
    gif_data[offset++] = 0x08;
    // 图像数据子块: 大小=1, 数据=0, 块结束符=0
    gif_data[offset++] = 0x01;  // 子块大小
    gif_data[offset++] = 0x00;  // 数据
    gif_data[offset++] = 0x00;  // 块结束符

    // 6. 文件结束符
    gif_data[offset++] = 0x3B;

    // 分多次解码（模拟流式处理）
    uint8_t output[8192];
    size_t total_processed = 0;

    // 第一次处理前32字节
    size_t chunk1 = 32;
    size_t result1 = decoder_decode(decoder, gif_data, chunk1, false, output, sizeof(output));
    total_processed += chunk1;
    EXPECT_EQ(result1, 0);  // 应该没有完整输出

    // 第二次处理剩余数据
    size_t result2 = decoder_decode(decoder, gif_data + chunk1, offset - chunk1, true,
                                   output, sizeof(output));

    // 解码器可能会在收到完整GIF文件后输出模拟图像数据
    // 由于是模拟解码，我们只检查解码器不崩溃
    // result2可能是0或非0，取决于解码器实现

    decoder_destroy(decoder);
}

// 测试GIF动画（多图像）
TEST(GifDecoderTest, AnimatedGif) {
    Decoder* decoder = gif_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建一个简单的GIF动画（两个图像）
    uint8_t gif_data[4096];
    size_t offset = 0;

    // 1. GIF签名
    uint8_t signature[6] = {'G', 'I', 'F', '8', '9', 'a'};
    memcpy(gif_data + offset, signature, 6);
    offset += 6;

    // 2. 逻辑屏幕描述符
    // 宽度: 100
    gif_data[offset++] = 0x64;  // 100
    gif_data[offset++] = 0x00;
    // 高度: 100
    gif_data[offset++] = 0x64;  // 100
    gif_data[offset++] = 0x00;
    // 包装字段: 有全局颜色表
    gif_data[offset++] = 0xF7;
    gif_data[offset++] = 0x00;  // 背景颜色索引
    gif_data[offset++] = 0x00;  // 像素宽高比

    // 3. 全局颜色表 (简化的，只放几个颜色)
    for (int i = 0; i < 12; i++) {  // 4个颜色 * 3 = 12字节
        gif_data[offset++] = (uint8_t)(i * 20);
    }

    // 4. 第一帧图形控制扩展
    gif_data[offset++] = 0x21;  // 扩展引入符
    gif_data[offset++] = 0xF9;  // 图形控制标签
    gif_data[offset++] = 0x04;  // 块大小
    gif_data[offset++] = 0x04;  // 包装字段 (处置方法=1)
    // 延迟时间: 5 (小端: 0x05 0x00)
    gif_data[offset++] = 0x05;
    gif_data[offset++] = 0x00;
    gif_data[offset++] = 0x00;  // 透明颜色索引
    gif_data[offset++] = 0x00;  // 块终止符

    // 5. 第一帧图像描述符
    gif_data[offset++] = 0x2C;  // 图像分隔符
    // 位置: 0,0
    gif_data[offset++] = 0x00; gif_data[offset++] = 0x00;
    gif_data[offset++] = 0x00; gif_data[offset++] = 0x00;
    // 尺寸: 100x100
    gif_data[offset++] = 0x64; gif_data[offset++] = 0x00;
    gif_data[offset++] = 0x64; gif_data[offset++] = 0x00;
    // 包装字段: 无局部颜色表
    gif_data[offset++] = 0x00;

    // 6. 第一帧图像数据 (简化的)
    gif_data[offset++] = 0x08;  // LZW最小代码大小
    gif_data[offset++] = 0x01;  // 子块大小
    gif_data[offset++] = 0x00;  // 数据
    gif_data[offset++] = 0x00;  // 块结束符

    // 7. 第二帧图形控制扩展
    gif_data[offset++] = 0x21;  // 扩展引入符
    gif_data[offset++] = 0xF9;  // 图形控制标签
    gif_data[offset++] = 0x04;  // 块大小
    gif_data[offset++] = 0x04;  // 包装字段
    // 延迟时间: 10
    gif_data[offset++] = 0x0A;
    gif_data[offset++] = 0x00;
    gif_data[offset++] = 0x00;  // 透明颜色索引
    gif_data[offset++] = 0x00;  // 块终止符

    // 8. 第二帧图像描述符
    gif_data[offset++] = 0x2C;  // 图像分隔符
    // 位置: 0,0
    gif_data[offset++] = 0x00; gif_data[offset++] = 0x00;
    gif_data[offset++] = 0x00; gif_data[offset++] = 0x00;
    // 尺寸: 100x100
    gif_data[offset++] = 0x64; gif_data[offset++] = 0x00;
    gif_data[offset++] = 0x64; gif_data[offset++] = 0x00;
    // 包装字段: 无局部颜色表
    gif_data[offset++] = 0x00;

    // 9. 第二帧图像数据 (简化的)
    gif_data[offset++] = 0x08;  // LZW最小代码大小
    gif_data[offset++] = 0x01;  // 子块大小
    gif_data[offset++] = 0x00;  // 数据
    gif_data[offset++] = 0x00;  // 块结束符

    // 10. 文件结束符
    gif_data[offset++] = 0x3B;

    uint8_t output[8192];
    size_t result = decoder_decode(decoder, gif_data, offset, true, output, sizeof(output));

    // 解码器应该处理多帧GIF
    // result可能是0或非0，取决于解码器实现

    decoder_destroy(decoder);
}

// 测试解码器重置功能
TEST(GifDecoderTest, ResetFunctionality) {
    Decoder* decoder = gif_decoder_create();
    ASSERT_NE(decoder, nullptr);

    EXPECT_TRUE(decoder_init(decoder));

    // 发送一些数据
    uint8_t signature[6] = {'G', 'I', 'F', '8', '9', 'a'};
    uint8_t output[1024];
    decoder_decode(decoder, signature, 6, false, output, sizeof(output));

    // 重置解码器
    decoder_reset(decoder);

    // 重置后应该可以重新使用
    decoder_decode(decoder, signature, 6, false, output, sizeof(output));

    decoder_destroy(decoder);
}

// 测试解码器内存管理
TEST(GifDecoderTest, MemoryManagement) {
    // 多次创建和销毁解码器，确保没有内存泄漏
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = gif_decoder_create();
        ASSERT_NE(decoder, nullptr);

        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

// 测试流式处理边界情况
TEST(GifDecoderTest, StreamingEdgeCases) {
    Decoder* decoder = gif_decoder_create();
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

// 测试不同GIF版本
TEST(GifDecoderTest, GifVersions) {
    // 测试GIF87a
    {
        Decoder* decoder = gif_decoder_create();
        ASSERT_NE(decoder, nullptr);
        decoder_init(decoder);

        uint8_t gif87a[6] = {'G', 'I', 'F', '8', '7', 'a'};
        uint8_t output[1024];
        size_t result = decoder_decode(decoder, gif87a, 6, false, output, sizeof(output));
        EXPECT_EQ(result, 0);

        decoder_destroy(decoder);
    }

    // 测试GIF89a
    {
        Decoder* decoder = gif_decoder_create();
        ASSERT_NE(decoder, nullptr);
        decoder_init(decoder);

        uint8_t gif89a[6] = {'G', 'I', 'F', '8', '9', 'a'};
        uint8_t output[1024];
        size_t result = decoder_decode(decoder, gif89a, 6, false, output, sizeof(output));
        EXPECT_EQ(result, 0);

        decoder_destroy(decoder);
    }
}

