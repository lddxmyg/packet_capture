#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/image/decoder_heic.h"
#include "decoder.h"
}

// 测试HEIC解码器创建和销毁
TEST(HeicDecoderTest, CreateAndDestroy) {
    Decoder* decoder = heic_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 检查解码器协议
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "heic");

    // 测试初始化和重置
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);

    // 销毁解码器
    decoder_destroy(decoder);
}

// 测试HEIC文件头解析
TEST(HeicDecoderTest, HeaderParsing) {
    Decoder* decoder = heic_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // HEIC文件头 (ftyp box)
    uint8_t heic_header[] = {
        0x00, 0x00, 0x00, 0x18,  // box size (24 bytes)
        'f', 't', 'y', 'p',       // box type 'ftyp'
        'h', 'e', 'i', 'c',       // major brand 'heic'
        0x00, 0x00, 0x00, 0x00,  // minor version
        'h', 'e', 'i', 'c',       // compatible brand
        'm', 'i', 'f', '1'        // compatible brand
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, heic_header, sizeof(heic_header),
                                   false, output, sizeof(output));

    // decode函数返回0表示流式处理中，等待更多数据
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试无效HEIC文件头
TEST(HeicDecoderTest, InvalidHeader) {
    Decoder* decoder = heic_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 无效的文件头
    uint8_t invalid_header[] = {
        0x00, 0x00, 0x00, 0x18,
        'f', 't', 'y', 'p',
        'j', 'p', 'e', 'g',  // 错误的brand
        0x00, 0x00, 0x00, 0x00
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, invalid_header, sizeof(invalid_header),
                                   false, output, sizeof(output));

    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试流式处理
TEST(HeicDecoderTest, StreamingProcessing) {
    Decoder* decoder = heic_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t heic_data[] = {
        0x00, 0x00, 0x00, 0x18,
        'f', 't', 'y', 'p',
        'h', 'e', 'i', 'c',
        0x00, 0x00, 0x00, 0x00,
        'h', 'e', 'i', 'c',
        'm', 'i', 'f', '1'
    };

    uint8_t output[1024];

    // 分块发送数据
    size_t chunk_size = 8;
    size_t offset = 0;

    while (offset < sizeof(heic_data)) {
        size_t current_chunk = (offset + chunk_size > sizeof(heic_data)) ?
                               (sizeof(heic_data) - offset) : chunk_size;
        bool is_final = (offset + current_chunk >= sizeof(heic_data));

        size_t result = decoder_decode(decoder, heic_data + offset, current_chunk,
                                       is_final, output, sizeof(output));

        offset += current_chunk;
    }

    decoder_destroy(decoder);
}

// 测试解码器重置功能
TEST(HeicDecoderTest, ResetFunctionality) {
    Decoder* decoder = heic_decoder_create();
    ASSERT_NE(decoder, nullptr);

    EXPECT_TRUE(decoder_init(decoder));

    uint8_t data[] = {0x00, 0x00, 0x00, 0x18, 'f', 't', 'y', 'p'};
    uint8_t output[1024];
    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));

    // 重置解码器
    decoder_reset(decoder);

    // 重置后应该可以重新使用
    decoder_decode(decoder, data, sizeof(data), false, output, sizeof(output));

    decoder_destroy(decoder);
}

// 测试解码器内存管理
TEST(HeicDecoderTest, MemoryManagement) {
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = heic_decoder_create();
        ASSERT_NE(decoder, nullptr);

        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

// 测试边界情况
TEST(HeicDecoderTest, EdgeCases) {
    Decoder* decoder = heic_decoder_create();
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
