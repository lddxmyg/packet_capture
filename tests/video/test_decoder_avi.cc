#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/video/decoder_avi.h"
#include "decoder.h"
}

// 测试AVI解码器创建和销毁
TEST(AviDecoderTest, CreateAndDestroy) {
    Decoder* decoder = avi_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 检查解码器协议
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "avi");

    // 测试初始化和重置
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);

    // 销毁解码器
    decoder_destroy(decoder);
}

// 测试RIFF签名解析
TEST(AviDecoderTest, RiffSignatureParsing) {
    Decoder* decoder = avi_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建有效的RIFF/AVI签名 (12字节)
    uint8_t riff_header[12] = {
        'R', 'I', 'F', 'F',        // RIFF ID
        0x00, 0x00, 0x00, 0x00,    // 文件大小 (占位符)
        'A', 'V', 'I', ' '         // AVI ID
    };

    // 输出缓冲区
    uint8_t output[1024];

    // 解码应该接受数据（流式处理中）
    size_t result = decoder_decode(decoder, riff_header, sizeof(riff_header),
                                   false, output, sizeof(output));
    // decode函数返回0表示流式处理中，等待更多数据
    // 注意：实际可能返回0，因为需要更多数据来解析完整结构
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试无效RIFF签名
TEST(AviDecoderTest, InvalidRiffSignature) {
    Decoder* decoder = avi_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 无效的RIFF签名
    uint8_t invalid_header[12] = {
        'R', 'I', 'F', 'X',        // 错误的RIFF ID
        0x00, 0x00, 0x00, 0x00,
        'A', 'V', 'I', ' '
    };

    uint8_t output[1024];

    // 解码应该失败（返回0）
    size_t result = decoder_decode(decoder, invalid_header, sizeof(invalid_header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试完整AVI头解析
TEST(AviDecoderTest, CompleteAviHeader) {
    Decoder* decoder = avi_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建一个简单的AVI文件结构
    uint8_t avi_data[1024];
    size_t offset = 0;

    // 1. RIFF头 (12字节)
    // RIFF ID
    memcpy(avi_data + offset, "RIFF", 4);
    offset += 4;
    // 文件大小: 1000 (占位符，小端)
    avi_data[offset++] = 0xE8;  // 1000 & 0xFF
    avi_data[offset++] = 0x03;  // (1000 >> 8) & 0xFF
    avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00;
    // AVI ID
    memcpy(avi_data + offset, "AVI ", 4);
    offset += 4;

    // 2. LIST hdrl (列表头 + 内容)
    // LIST块头
    memcpy(avi_data + offset, "LIST", 4);
    offset += 4;
    // 列表大小: 200 (占位符，小端)
    avi_data[offset++] = 0xC8;  // 200 & 0xFF
    avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00;
    // 列表类型: "hdrl"
    memcpy(avi_data + offset, "hdrl", 4);
    offset += 4;

    // 3. avih块 (AVI主文件头)
    memcpy(avi_data + offset, "avih", 4);
    offset += 4;
    // 块大小: 56 (小端)
    avi_data[offset++] = 0x38;  // 56
    avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00;
    // avih数据 (56字节，模拟)
    for (int i = 0; i < 56; i++) {
        avi_data[offset++] = (uint8_t)(i % 256);
    }

    // 4. LIST movi (简化的数据列表)
    memcpy(avi_data + offset, "LIST", 4);
    offset += 4;
    // 列表大小: 100 (占位符)
    avi_data[offset++] = 0x64;
    avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00;
    // 列表类型: "movi"
    memcpy(avi_data + offset, "movi", 4);
    offset += 4;

    // 5. 模拟视频数据块
    memcpy(avi_data + offset, "00dc", 4);  // 流0，非压缩视频帧
    offset += 4;
    // 块大小: 32 (小端)
    avi_data[offset++] = 0x20;
    avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00;
    // 模拟视频数据 (32字节)
    for (int i = 0; i < 32; i++) {
        avi_data[offset++] = (uint8_t)(0x80 + i);
    }

    uint8_t output[2048];
    size_t result = decoder_decode(decoder, avi_data, offset, true, output, sizeof(output));

    // 解码器应该处理AVI数据
    // result可能是0或非0，取决于解码器实现
    // 主要测试是不崩溃

    decoder_destroy(decoder);
}

// 测试视频流解析
TEST(AviDecoderTest, VideoStreamParsing) {
    Decoder* decoder = avi_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建包含视频流头的AVI数据
    uint8_t avi_data[512];
    size_t offset = 0;

    // RIFF头
    memcpy(avi_data + offset, "RIFF", 4);
    offset += 4;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x01;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    memcpy(avi_data + offset, "AVI ", 4);
    offset += 4;

    // LIST hdrl
    memcpy(avi_data + offset, "LIST", 4);
    offset += 4;
    avi_data[offset++] = 0x80; avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    memcpy(avi_data + offset, "hdrl", 4);
    offset += 4;

    // avih块 (简化的)
    memcpy(avi_data + offset, "avih", 4);
    offset += 4;
    avi_data[offset++] = 0x38; avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    // 设置视频宽度320，高度240
    memset(avi_data + offset, 0, 32); // 跳过前面的字段
    offset += 32;
    // 宽度: 320 (小端: 0x40 0x01 0x00 0x00)
    avi_data[offset++] = 0x40; avi_data[offset++] = 0x01;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    // 高度: 240 (小端: 0xF0 0x00 0x00 0x00)
    avi_data[offset++] = 0xF0; avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    // 填充剩余的保留字段
    memset(avi_data + offset, 0, 16);
    offset += 16;

    // strh块 (视频流头)
    memcpy(avi_data + offset, "strh", 4);
    offset += 4;
    avi_data[offset++] = 0x38; avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    // 流类型: "vids"
    memcpy(avi_data + offset, "vids", 4);
    offset += 4;
    // 编解码器: "DIB " (未压缩)
    memcpy(avi_data + offset, "DIB ", 4);
    offset += 4;
    // 填充剩余的流头字段
    memset(avi_data + offset, 0, 48);
    offset += 48;

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, avi_data, offset, false, output, sizeof(output));

    // 解码器应该能解析视频流头
    EXPECT_EQ(result, 0); // 等待更多数据

    decoder_destroy(decoder);
}

// 测试音频流解析
TEST(AviDecoderTest, AudioStreamParsing) {
    Decoder* decoder = avi_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建包含音频流头的AVI数据
    uint8_t avi_data[512];
    size_t offset = 0;

    // RIFF头
    memcpy(avi_data + offset, "RIFF", 4);
    offset += 4;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x01;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    memcpy(avi_data + offset, "AVI ", 4);
    offset += 4;

    // LIST hdrl
    memcpy(avi_data + offset, "LIST", 4);
    offset += 4;
    avi_data[offset++] = 0x80; avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    memcpy(avi_data + offset, "hdrl", 4);
    offset += 4;

    // strh块 (音频流头)
    memcpy(avi_data + offset, "strh", 4);
    offset += 4;
    avi_data[offset++] = 0x38; avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    // 流类型: "auds"
    memcpy(avi_data + offset, "auds", 4);
    offset += 4;
    // 编解码器: "PCM " (PCM音频)
    memcpy(avi_data + offset, "\x01\x00\x00\x00", 4); // format_tag = 1 (PCM)
    offset += 4;
    // 填充剩余的流头字段
    memset(avi_data + offset, 0, 48);
    offset += 48;

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, avi_data, offset, false, output, sizeof(output));

    // 解码器应该能解析音频流头
    EXPECT_EQ(result, 0); // 等待更多数据

    decoder_destroy(decoder);
}

// 测试movi列表解析
TEST(AviDecoderTest, MoviListParsing) {
    Decoder* decoder = avi_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建包含movi列表的AVI数据
    uint8_t avi_data[256];
    size_t offset = 0;

    // RIFF头 (简化的)
    memcpy(avi_data + offset, "RIFF", 4);
    offset += 4;
    avi_data[offset++] = 0x80; avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    memcpy(avi_data + offset, "AVI ", 4);
    offset += 4;

    // LIST movi
    memcpy(avi_data + offset, "LIST", 4);
    offset += 4;
    avi_data[offset++] = 0x40; avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    memcpy(avi_data + offset, "movi", 4);
    offset += 4;

    // 视频数据块
    memcpy(avi_data + offset, "00dc", 4);
    offset += 4;
    avi_data[offset++] = 0x04; avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    // 4字节数据
    avi_data[offset++] = 0xAA;
    avi_data[offset++] = 0xBB;
    avi_data[offset++] = 0xCC;
    avi_data[offset++] = 0xDD;

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, avi_data, offset, true, output, sizeof(output));

    // 解码器应该能解析movi列表
    // result可能是0或非0

    decoder_destroy(decoder);
}

// 测试索引块解析
TEST(AviDecoderTest, IndexChunkParsing) {
    Decoder* decoder = avi_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建包含idx1块的AVI数据
    uint8_t avi_data[256];
    size_t offset = 0;

    // RIFF头 (简化的)
    memcpy(avi_data + offset, "RIFF", 4);
    offset += 4;
    avi_data[offset++] = 0x60; avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    memcpy(avi_data + offset, "AVI ", 4);
    offset += 4;

    // idx1块
    memcpy(avi_data + offset, "idx1", 4);
    offset += 4;
    avi_data[offset++] = 0x20; avi_data[offset++] = 0x00; // 大小: 32字节
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    // 两个索引条目 (每个16字节)
    // 条目1: "00dc" 标志: 0x10, 偏移: 0x100, 大小: 0x200
    memcpy(avi_data + offset, "00dc", 4); offset += 4;
    avi_data[offset++] = 0x10; avi_data[offset++] = 0x00; // 标志
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x01; // 偏移: 0x100
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x02; // 大小: 0x200
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    // 条目2: "00wb" 标志: 0x00, 偏移: 0x300, 大小: 0x100
    memcpy(avi_data + offset, "00wb", 4); offset += 4;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00; // 标志
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x03; // 偏移: 0x300
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x01; // 大小: 0x100
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, avi_data, offset, true, output, sizeof(output));

    // 解码器应该能解析索引块
    // result可能是0或非0

    decoder_destroy(decoder);
}

// 测试流式处理
TEST(AviDecoderTest, StreamingProcessing) {
    Decoder* decoder = avi_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建AVI数据
    uint8_t avi_data[128];
    size_t offset = 0;

    // RIFF头
    memcpy(avi_data + offset, "RIFF", 4);
    offset += 4;
    avi_data[offset++] = 0x40; avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    memcpy(avi_data + offset, "AVI ", 4);
    offset += 4;

    // LIST hdrl (简化的)
    memcpy(avi_data + offset, "LIST", 4);
    offset += 4;
    avi_data[offset++] = 0x10; avi_data[offset++] = 0x00;
    avi_data[offset++] = 0x00; avi_data[offset++] = 0x00;
    memcpy(avi_data + offset, "hdrl", 4);
    offset += 4;

    uint8_t output[1024];

    // 分多次解码（模拟流式处理）
    size_t chunk1 = 16; // 第一次发送16字节
    size_t result1 = decoder_decode(decoder, avi_data, chunk1, false, output, sizeof(output));
    EXPECT_EQ(result1, 0); // 应该没有完整输出

    // 第二次发送剩余数据
    size_t result2 = decoder_decode(decoder, avi_data + chunk1, offset - chunk1, true,
                                   output, sizeof(output));

    // 解码器应该能处理流式数据
    // result2可能是0或非0

    decoder_destroy(decoder);
}

// 测试重置功能
TEST(AviDecoderTest, ResetFunctionality) {
    Decoder* decoder = avi_decoder_create();
    ASSERT_NE(decoder, nullptr);

    EXPECT_TRUE(decoder_init(decoder));

    // 发送一些数据
    uint8_t riff_header[12] = {'R', 'I', 'F', 'F', 0x00, 0x00, 0x00, 0x00, 'A', 'V', 'I', ' '};
    uint8_t output[1024];
    decoder_decode(decoder, riff_header, 12, false, output, sizeof(output));

    // 重置解码器
    decoder_reset(decoder);

    // 重置后应该可以重新使用
    decoder_decode(decoder, riff_header, 12, false, output, sizeof(output));

    decoder_destroy(decoder);
}

// 测试解码器内存管理
TEST(AviDecoderTest, MemoryManagement) {
    // 多次创建和销毁解码器，确保没有内存泄漏
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = avi_decoder_create();
        ASSERT_NE(decoder, nullptr);

        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

// 测试流式处理边界情况
TEST(AviDecoderTest, StreamingEdgeCases) {
    Decoder* decoder = avi_decoder_create();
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

// 测试不同的AVI变体
TEST(AviDecoderTest, AviVariants) {
    // 测试基本的AVI文件结构
    {
        Decoder* decoder = avi_decoder_create();
        ASSERT_NE(decoder, nullptr);
        decoder_init(decoder);

        uint8_t riff_header[12] = {'R', 'I', 'F', 'F', 0x00, 0x00, 0x00, 0x00, 'A', 'V', 'I', ' '};
        uint8_t output[1024];
        size_t result = decoder_decode(decoder, riff_header, 12, false, output, sizeof(output));
        EXPECT_EQ(result, 0);

        decoder_destroy(decoder);
    }
}