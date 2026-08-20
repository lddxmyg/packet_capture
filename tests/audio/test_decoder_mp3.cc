#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/audio/decoder_mp3.h"
#include "decoder.h"
}

// 测试MP3解码器创建和销毁
TEST(Mp3DecoderTest, CreateAndDestroy) {
    Decoder* decoder = mp3_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 检查解码器协议
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "mp3");

    // 测试初始化和重置
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);

    // 销毁解码器
    decoder_destroy(decoder);
}

// 测试MP3帧头解析
TEST(Mp3DecoderTest, FrameHeaderParsing) {
    Decoder* decoder = mp3_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建一个简单的MP3帧头 (MPEG1 Layer III, 128kbps, 44.1kHz)
    uint8_t frame_header[4] = {
        0xFF,  // 同步字节1
        0xFB,  // 同步字节2 + MPEG1 Layer III + 无CRC保护
        0x90,  // 128kbps, 44.1kHz, 无填充
        0x00   // 立体声, 无版权, 无加重
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, frame_header, sizeof(frame_header),
                                   false, output, sizeof(output));
    // decode函数返回0表示流式处理中，等待更多数据
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试ID3v1标签解析
TEST(Mp3DecoderTest, ID3v1TagParsing) {
    Decoder* decoder = mp3_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建一个ID3v1标签 (128字节)
    uint8_t id3v1_tag[128];
    memset(id3v1_tag, 0, sizeof(id3v1_tag));

    // ID3v1标识符 "TAG"
    id3v1_tag[0] = 'T';
    id3v1_tag[1] = 'A';
    id3v1_tag[2] = 'G';

    // 标题 "Test Song"
    memcpy(id3v1_tag + 3, "Test Song", 9);

    // 艺术家 "Test Artist"
    memcpy(id3v1_tag + 33, "Test Artist", 11);

    // 专辑 "Test Album"
    memcpy(id3v1_tag + 63, "Test Album", 10);

    // 年份 "2024"
    memcpy(id3v1_tag + 93, "2024", 4);

    // 注释 "Test Comment"
    memcpy(id3v1_tag + 97, "Test Comment", 12);

    // 流派 1 (Blues)
    id3v1_tag[127] = 1;

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, id3v1_tag, sizeof(id3v1_tag),
                                   false, output, sizeof(output));
    // 解码器应该能处理ID3v1标签
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试流式处理
TEST(Mp3DecoderTest, StreamingProcessing) {
    Decoder* decoder = mp3_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建简单的MP3数据
    uint8_t mp3_data[64];
    size_t offset = 0;

    // MP3帧头
    mp3_data[offset++] = 0xFF;
    mp3_data[offset++] = 0xFB;
    mp3_data[offset++] = 0x90;
    mp3_data[offset++] = 0x00;

    // 填充一些数据
    for (int i = 0; i < 60; i++) {
        mp3_data[offset++] = (uint8_t)(i % 256);
    }

    uint8_t output[2048];

    // 分两次解码
    size_t chunk1 = 32;
    size_t result1 = decoder_decode(decoder, mp3_data, chunk1, false, output, sizeof(output));
    EXPECT_EQ(result1, 0);

    size_t result2 = decoder_decode(decoder, mp3_data + chunk1, offset - chunk1, true,
                                   output, sizeof(output));
    // 解码器应该能处理流式数据
    // result2可能是0或非0

    decoder_destroy(decoder);
}

// 测试重置功能
TEST(Mp3DecoderTest, ResetFunctionality) {
    Decoder* decoder = mp3_decoder_create();
    ASSERT_NE(decoder, nullptr);

    EXPECT_TRUE(decoder_init(decoder));

    // 发送一些数据
    uint8_t frame_header[4] = {0xFF, 0xFB, 0x90, 0x00};
    uint8_t output[1024];
    decoder_decode(decoder, frame_header, 4, false, output, sizeof(output));

    // 重置解码器
    decoder_reset(decoder);

    // 重置后应该可以重新使用
    decoder_decode(decoder, frame_header, 4, false, output, sizeof(output));

    decoder_destroy(decoder);
}

// 测试解码器内存管理
TEST(Mp3DecoderTest, MemoryManagement) {
    // 多次创建和销毁解码器，确保没有内存泄漏
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = mp3_decoder_create();
        ASSERT_NE(decoder, nullptr);

        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

// 测试流式处理边界情况
TEST(Mp3DecoderTest, StreamingEdgeCases) {
    Decoder* decoder = mp3_decoder_create();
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