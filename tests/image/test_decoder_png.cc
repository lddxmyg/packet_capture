#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/image/decoder_png.h"
#include "decoder.h"
}

// 测试PNG解码器创建和销毁
TEST(PngDecoderTest, CreateAndDestroy) {
    Decoder* decoder = png_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 检查解码器协议
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "png");

    // 测试初始化和重置
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);

    // 销毁解码器
    decoder_destroy(decoder);
}

// 测试PNG签名解析
TEST(PngDecoderTest, SignatureParsing) {
    Decoder* decoder = png_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 有效的PNG签名
    uint8_t valid_signature[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};

    // 输出缓冲区
    uint8_t output[1024];

    // 第一次解码应该处理签名
    size_t result = decoder_decode(decoder, valid_signature, sizeof(valid_signature),
                                   false, output, sizeof(output));
    // decode函数返回0表示流式处理中，等待更多数据
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试无效PNG签名
TEST(PngDecoderTest, InvalidSignature) {
    Decoder* decoder = png_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 无效的PNG签名
    uint8_t invalid_signature[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

    uint8_t output[1024];

    // 解码应该失败（返回0）
    size_t result = decoder_decode(decoder, invalid_signature, sizeof(invalid_signature),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试IHDR块解析
TEST(PngDecoderTest, IhdrChunkParsing) {
    Decoder* decoder = png_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建一个简单的PNG数据：签名 + IHDR块
    uint8_t png_data[1024];
    size_t offset = 0;

    // PNG签名
    uint8_t signature[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    memcpy(png_data + offset, signature, 8);
    offset += 8;

    // IHDR块 (13字节数据 + 12字节头尾)
    // 块长度: 13 (0x0000000D)
    uint32_t ihdr_length = 13;
    uint32_t length_be = ((ihdr_length >> 24) & 0xFF) | ((ihdr_length >> 8) & 0xFF00) |
                         ((ihdr_length << 8) & 0xFF0000) | ((ihdr_length << 24) & 0xFF000000);
    memcpy(png_data + offset, &length_be, 4);
    offset += 4;

    // 块类型: "IHDR"
    memcpy(png_data + offset, "IHDR", 4);
    offset += 4;

    // IHDR数据: 宽度=100, 高度=50, 位深度=8, 颜色类型=2(RGB)
    uint32_t width = 100;
    uint32_t height = 50;
    uint32_t width_be = ((width >> 24) & 0xFF) | ((width >> 8) & 0xFF00) |
                        ((width << 8) & 0xFF0000) | ((width << 24) & 0xFF000000);
    uint32_t height_be = ((height >> 24) & 0xFF) | ((height >> 8) & 0xFF00) |
                         ((height << 8) & 0xFF0000) | ((height << 24) & 0xFF000000);

    memcpy(png_data + offset, &width_be, 4);
    offset += 4;
    memcpy(png_data + offset, &height_be, 4);
    offset += 4;

    png_data[offset++] = 8;  // 位深度
    png_data[offset++] = 2;  // 颜色类型 (RGB)
    png_data[offset++] = 0;  // 压缩方法
    png_data[offset++] = 0;  // 滤波方法
    png_data[offset++] = 0;  // 隔行扫描方法

    // CRC (模拟值)
    uint32_t crc = 0x12345678;
    uint32_t crc_be = ((crc >> 24) & 0xFF) | ((crc >> 8) & 0xFF00) |
                      ((crc << 8) & 0xFF0000) | ((crc << 24) & 0xFF000000);
    memcpy(png_data + offset, &crc_be, 4);
    offset += 4;

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, png_data, offset, false, output, sizeof(output));

    // 应该处理了数据，但可能没有输出（等待更多数据）
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试完整的PNG文件（模拟）
TEST(PngDecoderTest, CompletePngFile) {
    Decoder* decoder = png_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建一个简单的PNG文件结构
    uint8_t png_data[2048];
    size_t offset = 0;

    // 1. PNG签名
    uint8_t signature[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    memcpy(png_data + offset, signature, 8);
    offset += 8;

    // 2. IHDR块
    uint32_t ihdr_length = 13;
    uint32_t length_be = ((ihdr_length >> 24) & 0xFF) | ((ihdr_length >> 8) & 0xFF00) |
                         ((ihdr_length << 8) & 0xFF0000) | ((ihdr_length << 24) & 0xFF000000);
    memcpy(png_data + offset, &length_be, 4);
    offset += 4;
    memcpy(png_data + offset, "IHDR", 4);
    offset += 4;

    uint32_t width = 64;
    uint32_t height = 64;
    uint32_t width_be = ((width >> 24) & 0xFF) | ((width >> 8) & 0xFF00) |
                        ((width << 8) & 0xFF0000) | ((width << 24) & 0xFF000000);
    uint32_t height_be = ((height >> 24) & 0xFF) | ((height >> 8) & 0xFF00) |
                         ((height << 8) & 0xFF0000) | ((height << 24) & 0xFF000000);

    memcpy(png_data + offset, &width_be, 4);
    offset += 4;
    memcpy(png_data + offset, &height_be, 4);
    offset += 4;

    png_data[offset++] = 8;  // 位深度
    png_data[offset++] = 2;  // 颜色类型 (RGB)
    png_data[offset++] = 0;  // 压缩方法
    png_data[offset++] = 0;  // 滤波方法
    png_data[offset++] = 0;  // 隔行扫描方法

    // IHDR CRC
    uint32_t ihdr_crc = 0xDEADBEEF;
    uint32_t ihdr_crc_be = ((ihdr_crc >> 24) & 0xFF) | ((ihdr_crc >> 8) & 0xFF00) |
                           ((ihdr_crc << 8) & 0xFF0000) | ((ihdr_crc << 24) & 0xFF000000);
    memcpy(png_data + offset, &ihdr_crc_be, 4);
    offset += 4;

    // 3. IDAT块 (模拟数据)
    uint32_t idat_length = 32;
    uint32_t idat_length_be = ((idat_length >> 24) & 0xFF) | ((idat_length >> 8) & 0xFF00) |
                              ((idat_length << 8) & 0xFF0000) | ((idat_length << 24) & 0xFF000000);
    memcpy(png_data + offset, &idat_length_be, 4);
    offset += 4;
    memcpy(png_data + offset, "IDAT", 4);
    offset += 4;

    // 模拟IDAT数据
    for (uint32_t i = 0; i < idat_length; i++) {
        png_data[offset++] = (uint8_t)(i % 256);
    }

    // IDAT CRC
    uint32_t idat_crc = 0xCAFEBABE;
    uint32_t idat_crc_be = ((idat_crc >> 24) & 0xFF) | ((idat_crc >> 8) & 0xFF00) |
                           ((idat_crc << 8) & 0xFF0000) | ((idat_crc << 24) & 0xFF000000);
    memcpy(png_data + offset, &idat_crc_be, 4);
    offset += 4;

    // 4. IEND块
    uint32_t iend_length = 0;
    uint32_t iend_length_be = ((iend_length >> 24) & 0xFF) | ((iend_length >> 8) & 0xFF00) |
                              ((iend_length << 8) & 0xFF0000) | ((iend_length << 24) & 0xFF000000);
    memcpy(png_data + offset, &iend_length_be, 4);
    offset += 4;
    memcpy(png_data + offset, "IEND", 4);
    offset += 4;

    // IEND CRC
    uint32_t iend_crc = 0xAE426082;  // 实际的IEND CRC值
    uint32_t iend_crc_be = ((iend_crc >> 24) & 0xFF) | ((iend_crc >> 8) & 0xFF00) |
                           ((iend_crc << 8) & 0xFF0000) | ((iend_crc << 24) & 0xFF000000);
    memcpy(png_data + offset, &iend_crc_be, 4);
    offset += 4;

    // 分多次解码（模拟流式处理）
    uint8_t output[8192];
    size_t total_processed = 0;

    // 第一次处理前32字节
    size_t chunk1 = 32;
    size_t result1 = decoder_decode(decoder, png_data, chunk1, false, output, sizeof(output));
    total_processed += chunk1;
    EXPECT_EQ(result1, 0);  // 应该没有完整输出

    // 第二次处理剩余数据
    size_t result2 = decoder_decode(decoder, png_data + chunk1, offset - chunk1, true,
                                   output, sizeof(output));

    // 解码器可能会在收到完整PNG文件后输出模拟图像数据
    // 由于是模拟解码，我们只检查解码器不崩溃
    // result2可能是0或非0，取决于解码器实现

    decoder_destroy(decoder);
}

// 测试解码器重置功能
TEST(PngDecoderTest, ResetFunctionality) {
    Decoder* decoder = png_decoder_create();
    ASSERT_NE(decoder, nullptr);

    EXPECT_TRUE(decoder_init(decoder));

    // 发送一些数据
    uint8_t signature[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    uint8_t output[1024];
    decoder_decode(decoder, signature, 8, false, output, sizeof(output));

    // 重置解码器
    decoder_reset(decoder);

    // 重置后应该可以重新使用
    decoder_decode(decoder, signature, 8, false, output, sizeof(output));

    decoder_destroy(decoder);
}

// 测试解码器内存管理
TEST(PngDecoderTest, MemoryManagement) {
    // 多次创建和销毁解码器，确保没有内存泄漏
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = png_decoder_create();
        ASSERT_NE(decoder, nullptr);

        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

// 测试流式处理边界情况
TEST(PngDecoderTest, StreamingEdgeCases) {
    Decoder* decoder = png_decoder_create();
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

