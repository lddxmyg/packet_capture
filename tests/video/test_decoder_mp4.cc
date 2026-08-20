#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/video/decoder_mp4.h"
#include "decoder.h"
}

// 测试MP4解码器创建和销毁
TEST(Mp4DecoderTest, CreateAndDestroy) {
    Decoder* decoder = mp4_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 检查解码器协议
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "mp4");

    // 测试初始化和重置
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);

    // 测试元数据函数（可能返回元数据对象，但字段应为默认值）
    DecoderMetadata* metadata = decoder_get_metadata(decoder);
    // 注意：根据实现，解码器可能立即返回一个元数据对象
    // 检查关键字段是否为默认值
    if (metadata) {
        EXPECT_STREQ(metadata->format_name, "MP4");
        EXPECT_STREQ(metadata->mime_type, "video/mp4");
        EXPECT_FALSE(metadata->has_video);
        EXPECT_FALSE(metadata->has_audio);
        EXPECT_EQ(metadata->is_complete, false);
        decoder_free_metadata(metadata);
    }

    // 销毁解码器
    decoder_destroy(decoder);
}

// 测试基本的MP4 ftyp box解析
TEST(Mp4DecoderTest, FtypBoxParsing) {
    Decoder* decoder = mp4_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建一个简单的ftyp box (20字节)
    // box size: 20 (大端)
    // box type: 'ftyp'
    // major_brand: 'mp42'
    // minor_version: 0
    // compatible_brands: 'mp42', 'isom'
    uint8_t ftyp_box[28] = {
        // box size (20)
        0x00, 0x00, 0x00, 0x1C,
        // box type 'ftyp'
        'f', 't', 'y', 'p',
        // major_brand 'mp42'
        'm', 'p', '4', '2',
        // minor_version 0
        0x00, 0x00, 0x00, 0x00,
        // compatible_brands 'mp42'
        'm', 'p', '4', '2',
        // compatible_brands 'isom'
        'i', 's', 'o', 'm'
    };

    uint8_t output[1024];

    // 解码应该接受数据
    size_t result = decoder_decode(decoder, ftyp_box, sizeof(ftyp_box),
                                   false, output, sizeof(output));
    // decode函数返回0表示没有解码输出数据，但解析成功
    EXPECT_EQ(result, 0);

    // 获取元数据
    DecoderMetadata* metadata = decoder_get_metadata(decoder);
    // 此时应该已经有元数据
    ASSERT_NE(metadata, nullptr);
    EXPECT_STREQ(metadata->format_name, "MP4");
    EXPECT_STREQ(metadata->mime_type, "video/mp4");
    decoder_free_metadata(metadata);

    decoder_destroy(decoder);
}

// 测试无效的MP4数据
TEST(Mp4DecoderTest, InvalidData) {
    Decoder* decoder = mp4_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 无效数据（太短）
    uint8_t invalid_data[4] = {0x00, 0x00, 0x00, 0x00};
    uint8_t output[1024];

    size_t result = decoder_decode(decoder, invalid_data, sizeof(invalid_data),
                                   false, output, sizeof(output));
    // 应该处理失败，但decode函数可能返回0（不产生输出）
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试流式处理（分块发送数据）
TEST(Mp4DecoderTest, StreamingProcessing) {
    Decoder* decoder = mp4_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t output[1024];

    // 第一块：ftyp box的一部分
    uint8_t chunk1[8] = {
        0x00, 0x00, 0x00, 0x1C,  // size
        'f', 't', 'y', 'p'       // type
    };

    size_t result = decoder_decode(decoder, chunk1, sizeof(chunk1),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    // 第二块：ftyp box的剩余部分
    uint8_t chunk2[20] = {
        'm', 'p', '4', '2',      // major_brand
        0x00, 0x00, 0x00, 0x00,  // minor_version
        'm', 'p', '4', '2',      // compatible_brand 1
        'i', 's', 'o', 'm',      // compatible_brand 2
        0x00, 0x00, 0x00, 0x00   // 填充
    };

    result = decoder_decode(decoder, chunk2, sizeof(chunk2),
                            false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试多个box解析
TEST(Mp4DecoderTest, MultipleBoxes) {
    Decoder* decoder = mp4_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建包含ftyp和moov box的数据
    // 注意：这是简化的测试数据，不是有效的moov box
    uint8_t boxes[48] = {
        // ftyp box (20字节)
        0x00, 0x00, 0x00, 0x1C,  // size
        'f', 't', 'y', 'p',      // type
        'm', 'p', '4', '2',      // major_brand
        0x00, 0x00, 0x00, 0x00,  // minor_version
        'm', 'p', '4', '2',      // compatible_brand 1
        'i', 's', 'o', 'm',      // compatible_brand 2
        // moov box头 (12字节)
        0x00, 0x00, 0x00, 0x0C,  // size (12)
        'm', 'o', 'o', 'v',      // type
        // moov内容（简化的mvhd box，8字节）
        0x00, 0x00, 0x00, 0x08,  // size
        'm', 'v', 'h', 'd'       // type
    };

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, boxes, sizeof(boxes),
                                   true, output, sizeof(output));
    EXPECT_EQ(result, 0);

    // 获取元数据
    DecoderMetadata* metadata = decoder_get_metadata(decoder);
    ASSERT_NE(metadata, nullptr);
    EXPECT_STREQ(metadata->format_name, "MP4");
    EXPECT_STREQ(metadata->mime_type, "video/mp4");
    decoder_free_metadata(metadata);

    decoder_destroy(decoder);
}

// 测试内存管理（多次创建销毁）
TEST(Mp4DecoderTest, MemoryManagement) {
    for (int i = 0; i < 5; i++) {
        Decoder* decoder = mp4_decoder_create();
        ASSERT_NE(decoder, nullptr);

        decoder_init(decoder);

        // 发送一些数据
        uint8_t ftyp_box[28] = {
            0x00, 0x00, 0x00, 0x1C,
            'f', 't', 'y', 'p',
            'm', 'p', '4', '2',
            0x00, 0x00, 0x00, 0x00,
            'm', 'p', '4', '2',
            'i', 's', 'o', 'm',
            0x00, 0x00, 0x00, 0x00
        };

        uint8_t output[1024];
        decoder_decode(decoder, ftyp_box, sizeof(ftyp_box),
                       false, output, sizeof(output));

        decoder_destroy(decoder);
    }
    // 如果没有内存泄漏，测试通过
}

// 测试重置功能
TEST(Mp4DecoderTest, ResetFunction) {
    Decoder* decoder = mp4_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 发送一些数据
    uint8_t ftyp_box[28] = {
        0x00, 0x00, 0x00, 0x1C,
        'f', 't', 'y', 'p',
        'm', 'p', '4', '2',
        0x00, 0x00, 0x00, 0x00,
        'm', 'p', '4', '2',
        'i', 's', 'o', 'm',
        0x00, 0x00, 0x00, 0x00
    };

    uint8_t output[1024];
    decoder_decode(decoder, ftyp_box, sizeof(ftyp_box),
                   false, output, sizeof(output));

    // 重置解码器
    decoder_reset(decoder);

    // 再次发送相同数据
    size_t result = decoder_decode(decoder, ftyp_box, sizeof(ftyp_box),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}