#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cmath>

extern "C" {
#include "decoders/audio/decoder_aac.h"
#include "decoder.h"
}

// 测试AAC解码器创建和销毁
TEST(AacDecoderTest, CreateAndDestroy) {
    Decoder* decoder = aac_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 检查解码器协议
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "aac");

    // 测试初始化和重置
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);

    // 销毁解码器
    decoder_destroy(decoder);
}

// 测试ADTS头部解析 - 有效ADTS头部
TEST(AacDecoderTest, AdtsHeaderParsing) {
    Decoder* decoder = aac_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建有效的ADTS头部 (MPEG-4 AAC LC, 44100Hz, 2声道, 帧长度1024字节)
    uint8_t adts_header[7] = {
        0xFF, 0xF1, 0x50, 0x80, 0x03, 0x1F, 0xFC
        // 解释:
        // 0xFF 0xF1: 同步字 + MPEG-4 + 无CRC保护
        // 0x50: profile=1(LC), 采样率索引=4(44100Hz), 私有位=0
        // 0x80: 声道配置=2, original_copy=0, home=0
        // 0x03 0x1F: 帧长度=799 (0x031F = 799)
        // 0xFC: 缓冲器充满度=0x3F, 帧数=1
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, adts_header, sizeof(adts_header),
                                   false, output, sizeof(output));

    // decode函数返回0表示流式处理中，等待更多数据
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试ADTS头部解析 - 带CRC的ADTS头部
TEST(AacDecoderTest, AdtsHeaderWithCrc) {
    Decoder* decoder = aac_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建带CRC的ADTS头部 (9字节)
    uint8_t adts_header_with_crc[9] = {
        0xFF, 0xF0, 0x50, 0x80, 0x03, 0x1F, 0xFC, 0x12, 0x34
        // 解释:
        // 0xFF 0xF0: 同步字 + MPEG-4 + 有CRC保护
        // 0x50: profile=1(LC), 采样率索引=4(44100Hz), 私有位=0
        // 0x80: 声道配置=2, original_copy=0, home=0
        // 0x03 0x1F: 帧长度=799
        // 0xFC: 缓冲器充满度=0x3F, 帧数=1
        // 0x12 0x34: CRC校验
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, adts_header_with_crc, sizeof(adts_header_with_crc),
                                   false, output, sizeof(output));

    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试无效ADTS头部
TEST(AacDecoderTest, InvalidAdtsHeader) {
    Decoder* decoder = aac_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 无效的ADTS头部 (错误的同步字)
    uint8_t invalid_adts[7] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, invalid_adts, sizeof(invalid_adts),
                                   false, output, sizeof(output));

    // 应该返回0，因为头部无效
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试ADIF头部解析
TEST(AacDecoderTest, AdifHeaderParsing) {
    Decoder* decoder = aac_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建ADIF头部 (CBR, 128kbps)
    uint8_t adif_header[20] = {
        'A', 'D', 'I', 'F',           // 同步字
        0x10,                          // 标志: 无版权ID, 原始, 非家, CBR
        0x00, 0x00, 0x00, 0x80,       // 比特率: 128000 bps (0x0001F400)
        0x00, 0x00, 0x00, 0x01,       // 程序配置元素数量: 1
        // 程序配置元素 (简化的)
        0x01, 0x02, 0x02, 0x01        // 元素类型, 采样率索引, 声道配置, profile
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, adif_header, sizeof(adif_header),
                                   false, output, sizeof(output));

    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试完整的ADTS帧处理
TEST(AacDecoderTest, CompleteAdtsFrame) {
    Decoder* decoder = aac_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建完整的ADTS帧 (头部 + 模拟AAC数据)
    uint8_t adts_frame[1031];  // 7字节头部 + 1024字节数据
    size_t offset = 0;

    // ADTS头部
    adts_frame[offset++] = 0xFF;
    adts_frame[offset++] = 0xF1;  // MPEG-4, 无CRC
    adts_frame[offset++] = 0x50;  // LC, 44100Hz
    adts_frame[offset++] = 0x80;  // 2声道
    adts_frame[offset++] = 0x04;  // 帧长度高位: 0x0407 = 1031
    adts_frame[offset++] = 0x07;  // 帧长度低位
    adts_frame[offset++] = 0xFC;  // 缓冲器充满度, 帧数

    // 模拟AAC数据 (1024字节)
    for (int i = 0; i < 1024; i++) {
        adts_frame[offset++] = (uint8_t)(i % 256);
    }

    uint8_t output[8192];
    size_t result = decoder_decode(decoder, adts_frame, sizeof(adts_frame),
                                   false, output, sizeof(output));

    // 解码器应该处理这个帧，可能输出PCM数据
    // 由于是模拟解码，我们只检查解码器不崩溃
    // result可能是0或非0，取决于解码器实现

    decoder_destroy(decoder);
}

// 测试多个ADTS帧的流式处理
TEST(AacDecoderTest, MultipleAdtsFramesStreaming) {
    Decoder* decoder = aac_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建两个ADTS帧
    uint8_t frames[2062];  // 两个1031字节的帧
    size_t offset = 0;

    // 第一帧
    frames[offset++] = 0xFF;
    frames[offset++] = 0xF1;
    frames[offset++] = 0x50;
    frames[offset++] = 0x80;
    frames[offset++] = 0x04;
    frames[offset++] = 0x07;
    frames[offset++] = 0xFC;
    for (int i = 0; i < 1024; i++) {
        frames[offset++] = (uint8_t)(i % 256);
    }

    // 第二帧
    frames[offset++] = 0xFF;
    frames[offset++] = 0xF1;
    frames[offset++] = 0x50;
    frames[offset++] = 0x80;
    frames[offset++] = 0x04;
    frames[offset++] = 0x07;
    frames[offset++] = 0xFC;
    for (int i = 0; i < 1024; i++) {
        frames[offset++] = (uint8_t)((i + 128) % 256);
    }

    uint8_t output[16384];

    // 分三次处理数据 (模拟流式传输)
    size_t chunk1 = 500;  // 第一块数据
    size_t chunk2 = 1000; // 第二块数据
    size_t chunk3 = offset - chunk1 - chunk2; // 剩余数据

    size_t result1 = decoder_decode(decoder, frames, chunk1,
                                    false, output, sizeof(output));
    // result1可能是0或非0，取决于是否找到完整帧
    // 我们不检查具体值，只确保解码器不崩溃

    size_t result2 = decoder_decode(decoder, frames + chunk1, chunk2,
                                    false, output, sizeof(output));
    // 可能处理了更多帧

    size_t result3 = decoder_decode(decoder, frames + chunk1 + chunk2, chunk3,
                                    true, output, sizeof(output));
    // 应该处理了剩余的帧

    decoder_destroy(decoder);
}

// 测试不完整的ADTS帧
TEST(AacDecoderTest, IncompleteAdtsFrame) {
    Decoder* decoder = aac_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 只发送ADTS头部，没有数据
    uint8_t partial_frame[7] = {
        0xFF, 0xF1, 0x50, 0x80, 0x04, 0x07, 0xFC
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, partial_frame, sizeof(partial_frame),
                                   false, output, sizeof(output));

    // 应该返回0，等待更多数据
    EXPECT_EQ(result, 0);

    // 发送更多数据（但仍不完整）
    uint8_t more_data[500];
    for (int i = 0; i < 500; i++) {
        more_data[i] = (uint8_t)(i % 256);
    }

    result = decoder_decode(decoder, more_data, sizeof(more_data),
                            false, output, sizeof(output));

    // 应该仍然返回0，因为帧不完整（需要1024字节数据）
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试不同采样率的ADTS帧
TEST(AacDecoderTest, DifferentSampleRates) {
    // 测试多个采样率
    uint8_t sample_rate_indices[] = {0, 4, 7, 11}; // 96000, 44100, 22050, 8000 Hz
    const char* sample_rate_names[] = {"96000", "44100", "22050", "8000"};

    for (int idx = 0; idx < 4; idx++) {
        Decoder* decoder = aac_decoder_create();
        ASSERT_NE(decoder, nullptr);
        decoder_init(decoder);

        // 构建ADTS头部，使用不同的采样率
        uint8_t adts_header[7] = {
            0xFF, 0xF1,
            (uint8_t)(0x40 | (sample_rate_indices[idx] << 2)), // profile=1, 采样率索引
            0x80, 0x04, 0x07, 0xFC
        };

        uint8_t output[1024];
        size_t result = decoder_decode(decoder, adts_header, sizeof(adts_header),
                                       false, output, sizeof(output));

        EXPECT_EQ(result, 0);

        decoder_destroy(decoder);
    }
}

// 测试不同声道配置
TEST(AacDecoderTest, DifferentChannelConfigs) {
    // 测试多个声道配置
    uint8_t channel_configs[] = {1, 2, 5, 7}; // 单声道, 立体声, 5.1, 7.1

    for (int i = 0; i < 4; i++) {
        Decoder* decoder = aac_decoder_create();
        ASSERT_NE(decoder, nullptr);
        decoder_init(decoder);

        // 构建ADTS头部，使用不同的声道配置
        uint8_t adts_header[7] = {
            0xFF, 0xF1, 0x50,
            (uint8_t)(0x80 | (channel_configs[i] << 2)), // 声道配置
            0x04, 0x07, 0xFC
        };

        uint8_t output[1024];
        size_t result = decoder_decode(decoder, adts_header, sizeof(adts_header),
                                       false, output, sizeof(output));

        EXPECT_EQ(result, 0);

        decoder_destroy(decoder);
    }
}

// 测试不同AAC Profile
TEST(AacDecoderTest, DifferentProfiles) {
    // 测试多个Profile
    uint8_t profiles[] = {0, 1, 2}; // Main, LC, SSR

    for (int i = 0; i < 3; i++) {
        Decoder* decoder = aac_decoder_create();
        ASSERT_NE(decoder, nullptr);
        decoder_init(decoder);

        // 构建ADTS头部，使用不同的Profile
        uint8_t adts_header[7] = {
            0xFF, 0xF1,
            (uint8_t)((profiles[i] << 6) | 0x10), // Profile, 44100Hz索引
            0x80, 0x04, 0x07, 0xFC
        };

        uint8_t output[1024];
        size_t result = decoder_decode(decoder, adts_header, sizeof(adts_header),
                                       false, output, sizeof(output));

        EXPECT_EQ(result, 0);

        decoder_destroy(decoder);
    }
}

// 测试解码器重置功能
TEST(AacDecoderTest, ResetFunctionality) {
    Decoder* decoder = aac_decoder_create();
    ASSERT_NE(decoder, nullptr);

    EXPECT_TRUE(decoder_init(decoder));

    // 发送一些数据
    uint8_t adts_header[7] = {0xFF, 0xF1, 0x50, 0x80, 0x04, 0x07, 0xFC};
    uint8_t output[1024];
    decoder_decode(decoder, adts_header, 7, false, output, sizeof(output));

    // 重置解码器
    decoder_reset(decoder);

    // 重置后应该可以重新使用
    decoder_decode(decoder, adts_header, 7, false, output, sizeof(output));

    decoder_destroy(decoder);
}

// 测试解码器内存管理
TEST(AacDecoderTest, MemoryManagement) {
    // 多次创建和销毁解码器，确保没有内存泄漏
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = aac_decoder_create();
        ASSERT_NE(decoder, nullptr);

        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

// 测试流式处理边界情况
TEST(AacDecoderTest, StreamingEdgeCases) {
    Decoder* decoder = aac_decoder_create();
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

// 测试ADTS同步字查找
TEST(AacDecoderTest, AdtsSyncwordSearch) {
    Decoder* decoder = aac_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建数据，其中包含一个ADTS同步字，但前面有垃圾数据
    uint8_t data_with_garbage[1131];
    size_t offset = 0;

    // 100字节的垃圾数据
    for (int i = 0; i < 100; i++) {
        data_with_garbage[offset++] = (uint8_t)(rand() % 256);
    }

    // ADTS帧
    data_with_garbage[offset++] = 0xFF;
    data_with_garbage[offset++] = 0xF1;
    data_with_garbage[offset++] = 0x50;
    data_with_garbage[offset++] = 0x80;
    data_with_garbage[offset++] = 0x04;
    data_with_garbage[offset++] = 0x07;
    data_with_garbage[offset++] = 0xFC;

    // 1024字节的AAC数据
    for (int i = 0; i < 1024; i++) {
        data_with_garbage[offset++] = (uint8_t)(i % 256);
    }

    uint8_t output[8192];
    size_t result = decoder_decode(decoder, data_with_garbage, offset,
                                   true, output, sizeof(output));

    // 解码器应该能跳过垃圾数据找到同步字并处理帧
    // 由于是模拟解码，我们只检查解码器不崩溃

    decoder_destroy(decoder);
}

// 测试MPEG-2和MPEG-4版本
TEST(AacDecoderTest, MpegVersions) {
    // 测试MPEG-2 AAC
    {
        Decoder* decoder = aac_decoder_create();
        ASSERT_NE(decoder, nullptr);
        decoder_init(decoder);

        uint8_t mpeg2_adts[7] = {
            0xFF, 0xF9, 0x50, 0x80, 0x04, 0x07, 0xFC  // MPEG版本位=1
        };

        uint8_t output[1024];
        size_t result = decoder_decode(decoder, mpeg2_adts, sizeof(mpeg2_adts),
                                       false, output, sizeof(output));
        EXPECT_EQ(result, 0);

        decoder_destroy(decoder);
    }

    // 测试MPEG-4 AAC
    {
        Decoder* decoder = aac_decoder_create();
        ASSERT_NE(decoder, nullptr);
        decoder_init(decoder);

        uint8_t mpeg4_adts[7] = {
            0xFF, 0xF1, 0x50, 0x80, 0x04, 0x07, 0xFC  // MPEG版本位=0
        };

        uint8_t output[1024];
        size_t result = decoder_decode(decoder, mpeg4_adts, sizeof(mpeg4_adts),
                                       false, output, sizeof(output));
        EXPECT_EQ(result, 0);

        decoder_destroy(decoder);
    }
}

