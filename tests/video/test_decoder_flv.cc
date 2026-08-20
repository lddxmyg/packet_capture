#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/video/decoder_flv.h"
#include "decoder.h"
}

// 测试FLV解码器创建和销毁
TEST(FlvDecoderTest, CreateAndDestroy) {
    Decoder* decoder = flv_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 检查解码器协议
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "flv");

    // 测试初始化和重置
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);

    // 销毁解码器
    decoder_destroy(decoder);
}

// 测试FLV签名解析 - 有效签名
TEST(FlvDecoderTest, SignatureParsing) {
    Decoder* decoder = flv_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 有效的FLV文件头 (FLV版本1，有音频和视频)
    uint8_t flv_header[9] = {
        'F', 'L', 'V',     // 签名
        0x01,              // 版本
        0x05,              // 标志：有音频(0x01) | 有视频(0x04) = 0x05
        0x00, 0x00, 0x00, 0x09  // 头部大小：9字节 (big-endian)
    };

    // 输出缓冲区
    uint8_t output[1024];

    // 测试FLV头部解析
    size_t result = decoder_decode(decoder, flv_header, sizeof(flv_header),
                                   false, output, sizeof(output));
    // decode函数返回0表示流式处理中，等待更多数据
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试无效FLV签名
TEST(FlvDecoderTest, InvalidSignature) {
    Decoder* decoder = flv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 无效的FLV签名
    uint8_t invalid_header[9] = {
        'A', 'V', 'I',     // 错误的签名
        0x01, 0x05, 0x00, 0x00, 0x00, 0x09
    };

    uint8_t output[1024];

    // 解码应该失败（返回0）
    size_t result = decoder_decode(decoder, invalid_header, sizeof(invalid_header),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试完整的FLV文件（音频标签）
TEST(FlvDecoderTest, AudioTag) {
    Decoder* decoder = flv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建一个简单的FLV文件：头部 + 音频标签
    uint8_t flv_data[1024];
    size_t offset = 0;

    // 1. FLV文件头
    uint8_t header[9] = {
        'F', 'L', 'V', 0x01, 0x01, 0x00, 0x00, 0x00, 0x09  // 只有音频
    };
    memcpy(flv_data + offset, header, 9);
    offset += 9;

    // 2. 第一个previous_tag_size (0，因为前面没有标签)
    uint32_t prev_tag_size = 0;
    uint8_t prev_tag_size_be[4] = {
        (uint8_t)(prev_tag_size >> 24),
        (uint8_t)(prev_tag_size >> 16),
        (uint8_t)(prev_tag_size >> 8),
        (uint8_t)prev_tag_size
    };
    memcpy(flv_data + offset, prev_tag_size_be, 4);
    offset += 4;

    // 3. 音频标签头 (11字节)
    uint32_t data_size = 20;  // 音频数据大小
    uint32_t timestamp = 1000; // 时间戳 1000ms
    uint8_t timestamp_ext = 0; // 时间戳扩展
    uint32_t stream_id = 0;    // 流ID
    uint8_t tag_type = 8;      // 音频标签

    // 数据大小 (big-endian)
    flv_data[offset++] = (uint8_t)(data_size >> 24);
    flv_data[offset++] = (uint8_t)(data_size >> 16);
    flv_data[offset++] = (uint8_t)(data_size >> 8);
    flv_data[offset++] = (uint8_t)data_size;

    // 时间戳 (big-endian, 低24位)
    uint32_t timestamp_low = timestamp & 0x00FFFFFF;
    flv_data[offset++] = (uint8_t)(timestamp_low >> 16);
    flv_data[offset++] = (uint8_t)(timestamp_low >> 8);
    flv_data[offset++] = (uint8_t)timestamp_low;
    flv_data[offset++] = timestamp_ext;  // 时间戳扩展

    // 流ID (big-endian, 低24位) - 3字节
    flv_data[offset++] = 0;
    flv_data[offset++] = 0;
    flv_data[offset++] = 0;

    // 标签类型 - 1字节
    flv_data[offset++] = tag_type;

    // 4. 音频数据头 (1字节) + 模拟音频数据
    // 音频头: AAC格式, 44kHz, 16位, 立体声
    uint8_t audio_header = (10 << 4) | (3 << 2) | (1 << 1) | 1;  // AAC, 44kHz, 16位, 立体声
    flv_data[offset++] = audio_header;

    // 模拟音频数据 (19字节)
    for (int i = 0; i < 19; i++) {
        flv_data[offset++] = (uint8_t)(i % 256);
    }

    // 5. 标签结束后的previous_tag_size (9+11+20 = 40字节)
    uint32_t tag_total_size = 11 + data_size;  // 标签头大小 + 数据大小
    flv_data[offset++] = (uint8_t)(tag_total_size >> 24);
    flv_data[offset++] = (uint8_t)(tag_total_size >> 16);
    flv_data[offset++] = (uint8_t)(tag_total_size >> 8);
    flv_data[offset++] = (uint8_t)tag_total_size;

    uint8_t output[2048];
    size_t result = decoder_decode(decoder, flv_data, offset, true, output, sizeof(output));

    // 解码器应该处理这个FLV文件
    // result可能是0或非0，取决于解码器实现
    // 我们主要检查解码器不崩溃

    decoder_destroy(decoder);
}

// 测试视频标签
TEST(FlvDecoderTest, VideoTag) {
    Decoder* decoder = flv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建一个简单的FLV文件：头部 + 视频标签
    uint8_t flv_data[1024];
    size_t offset = 0;

    // FLV文件头 (只有视频)
    uint8_t header[9] = {
        'F', 'L', 'V', 0x01, 0x04, 0x00, 0x00, 0x00, 0x09
    };
    memcpy(flv_data + offset, header, 9);
    offset += 9;

    // 第一个previous_tag_size (0)
    uint32_t prev_tag_size = 0;
    uint8_t prev_tag_size_be[4] = {0, 0, 0, 0};
    memcpy(flv_data + offset, prev_tag_size_be, 4);
    offset += 4;

    // 视频标签头
    uint32_t data_size = 30;
    uint32_t timestamp = 2000;
    uint8_t timestamp_ext = 0;
    uint32_t stream_id = 0;
    uint8_t tag_type = 9;

    // 数据大小
    flv_data[offset++] = (uint8_t)(data_size >> 24);
    flv_data[offset++] = (uint8_t)(data_size >> 16);
    flv_data[offset++] = (uint8_t)(data_size >> 8);
    flv_data[offset++] = (uint8_t)data_size;

    // 时间戳
    uint32_t timestamp_low = timestamp & 0x00FFFFFF;
    flv_data[offset++] = (uint8_t)(timestamp_low >> 16);
    flv_data[offset++] = (uint8_t)(timestamp_low >> 8);
    flv_data[offset++] = (uint8_t)timestamp_low;
    flv_data[offset++] = timestamp_ext;

    // 流ID
    flv_data[offset++] = 0;
    flv_data[offset++] = 0;
    flv_data[offset++] = 0;
    flv_data[offset++] = stream_id;

    // 标签类型
    flv_data[offset++] = tag_type;

    // 视频数据头: 关键帧, H.264编码
    uint8_t video_header = (1 << 4) | 7;  // 关键帧(1), H.264(7)
    flv_data[offset++] = video_header;

    // 模拟视频数据 (29字节)
    for (int i = 0; i < 29; i++) {
        flv_data[offset++] = (uint8_t)((i + 10) % 256);
    }

    // previous_tag_size
    uint32_t tag_total_size = 11 + data_size;
    flv_data[offset++] = (uint8_t)(tag_total_size >> 24);
    flv_data[offset++] = (uint8_t)(tag_total_size >> 16);
    flv_data[offset++] = (uint8_t)(tag_total_size >> 8);
    flv_data[offset++] = (uint8_t)tag_total_size;

    uint8_t output[2048];
    size_t result = decoder_decode(decoder, flv_data, offset, true, output, sizeof(output));

    decoder_destroy(decoder);
}

// 测试脚本标签
TEST(FlvDecoderTest, ScriptTag) {
    Decoder* decoder = flv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t flv_data[1024];
    size_t offset = 0;

    // FLV文件头
    uint8_t header[9] = {'F', 'L', 'V', 0x01, 0x00, 0x00, 0x00, 0x00, 0x09};
    memcpy(flv_data + offset, header, 9);
    offset += 9;

    // 第一个previous_tag_size (0)
    uint32_t prev_tag_size_be[4] = {0, 0, 0, 0};
    memcpy(flv_data + offset, prev_tag_size_be, 4);
    offset += 4;

    // 脚本标签头
    uint32_t data_size = 25;
    uint32_t timestamp = 0;
    uint8_t timestamp_ext = 0;
    uint32_t stream_id = 0;
    uint8_t tag_type = 18;

    // 数据大小
    flv_data[offset++] = (uint8_t)(data_size >> 24);
    flv_data[offset++] = (uint8_t)(data_size >> 16);
    flv_data[offset++] = (uint8_t)(data_size >> 8);
    flv_data[offset++] = (uint8_t)data_size;

    // 时间戳
    flv_data[offset++] = 0;
    flv_data[offset++] = 0;
    flv_data[offset++] = 0;
    flv_data[offset++] = timestamp_ext;

    // 流ID
    flv_data[offset++] = 0;
    flv_data[offset++] = 0;
    flv_data[offset++] = 0;
    flv_data[offset++] = stream_id;

    // 标签类型
    flv_data[offset++] = tag_type;

    // 模拟脚本数据 (简单的AMF字符串)
    // AMF字符串: 类型(0x02) + 长度(2字节) + 数据
    flv_data[offset++] = 0x02;  // 字符串类型
    flv_data[offset++] = 0x00;  // 长度高位
    flv_data[offset++] = 0x03;  // 长度低位 (3字节)
    flv_data[offset++] = 'o';   // 数据
    flv_data[offset++] = 'n';
    flv_data[offset++] = 'M';

    // 填充剩余数据
    for (int i = 0; i < data_size - 6; i++) {
        flv_data[offset++] = (uint8_t)(i % 256);
    }

    // previous_tag_size
    uint32_t tag_total_size = 11 + data_size;
    flv_data[offset++] = (uint8_t)(tag_total_size >> 24);
    flv_data[offset++] = (uint8_t)(tag_total_size >> 16);
    flv_data[offset++] = (uint8_t)(tag_total_size >> 8);
    flv_data[offset++] = (uint8_t)tag_total_size;

    uint8_t output[2048];
    size_t result = decoder_decode(decoder, flv_data, offset, true, output, sizeof(output));

    decoder_destroy(decoder);
}

// 测试完整的FLV文件（多个标签）
TEST(FlvDecoderTest, CompleteFlvFile) {
    Decoder* decoder = flv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建一个包含多个标签的FLV文件
    uint8_t flv_data[2048];
    size_t offset = 0;

    // FLV文件头 (有音频和视频)
    uint8_t header[9] = {'F', 'L', 'V', 0x01, 0x05, 0x00, 0x00, 0x00, 0x09};
    memcpy(flv_data + offset, header, 9);
    offset += 9;

    // 第一个previous_tag_size (0)
    uint32_t prev_tag_size_be[4] = {0, 0, 0, 0};
    memcpy(flv_data + offset, prev_tag_size_be, 4);
    offset += 4;

    // 第一个标签：脚本标签 (onMetaData)
    uint32_t script_data_size = 50;
    uint32_t timestamp = 0;
    uint8_t timestamp_ext = 0;
    uint32_t stream_id = 0;

    // 标签头
    flv_data[offset++] = (uint8_t)(script_data_size >> 24);
    flv_data[offset++] = (uint8_t)(script_data_size >> 16);
    flv_data[offset++] = (uint8_t)(script_data_size >> 8);
    flv_data[offset++] = (uint8_t)script_data_size;

    flv_data[offset++] = 0; flv_data[offset++] = 0; flv_data[offset++] = 0;
    flv_data[offset++] = timestamp_ext;
    flv_data[offset++] = 0; flv_data[offset++] = 0; flv_data[offset++] = 0;
    flv_data[offset++] = stream_id;
    flv_data[offset++] = 18;  // 脚本标签

    // 模拟脚本数据
    for (uint32_t i = 0; i < script_data_size; i++) {
        flv_data[offset++] = (uint8_t)(i % 256);
    }

    // previous_tag_size (11 + script_data_size)
    uint32_t tag_total_size = 11 + script_data_size;
    flv_data[offset++] = (uint8_t)(tag_total_size >> 24);
    flv_data[offset++] = (uint8_t)(tag_total_size >> 16);
    flv_data[offset++] = (uint8_t)(tag_total_size >> 8);
    flv_data[offset++] = (uint8_t)tag_total_size;

    // 第二个标签：视频标签 (关键帧)
    uint32_t video_data_size = 100;
    timestamp = 0;

    // 标签头
    flv_data[offset++] = (uint8_t)(video_data_size >> 24);
    flv_data[offset++] = (uint8_t)(video_data_size >> 16);
    flv_data[offset++] = (uint8_t)(video_data_size >> 8);
    flv_data[offset++] = (uint8_t)video_data_size;

    uint32_t timestamp_low = timestamp & 0x00FFFFFF;
    flv_data[offset++] = (uint8_t)(timestamp_low >> 16);
    flv_data[offset++] = (uint8_t)(timestamp_low >> 8);
    flv_data[offset++] = (uint8_t)timestamp_low;
    flv_data[offset++] = timestamp_ext;
    flv_data[offset++] = 0; flv_data[offset++] = 0; flv_data[offset++] = 0;
    flv_data[offset++] = stream_id;
    flv_data[offset++] = 9;  // 视频标签

    // 视频数据头：关键帧，H.264
    flv_data[offset++] = (1 << 4) | 7;

    // 模拟视频数据
    for (uint32_t i = 0; i < video_data_size - 1; i++) {
        flv_data[offset++] = (uint8_t)((i + 50) % 256);
    }

    // previous_tag_size
    tag_total_size = 11 + video_data_size;
    flv_data[offset++] = (uint8_t)(tag_total_size >> 24);
    flv_data[offset++] = (uint8_t)(tag_total_size >> 16);
    flv_data[offset++] = (uint8_t)(tag_total_size >> 8);
    flv_data[offset++] = (uint8_t)tag_total_size;

    uint8_t output[4096];
    size_t result = decoder_decode(decoder, flv_data, offset, true, output, sizeof(output));

    decoder_destroy(decoder);
}

// 测试流式处理
TEST(FlvDecoderTest, Streaming) {
    Decoder* decoder = flv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建一个简单的FLV文件
    uint8_t flv_data[1024];
    size_t offset = 0;

    // FLV文件头
    uint8_t header[9] = {'F', 'L', 'V', 0x01, 0x01, 0x00, 0x00, 0x00, 0x09};
    memcpy(flv_data + offset, header, 9);
    offset += 9;

    // 第一个previous_tag_size
    uint32_t prev_tag_size_be[4] = {0, 0, 0, 0};
    memcpy(flv_data + offset, prev_tag_size_be, 4);
    offset += 4;

    // 音频标签
    uint32_t data_size = 20;
    uint32_t timestamp = 1000;

    // 标签头
    flv_data[offset++] = (uint8_t)(data_size >> 24);
    flv_data[offset++] = (uint8_t)(data_size >> 16);
    flv_data[offset++] = (uint8_t)(data_size >> 8);
    flv_data[offset++] = (uint8_t)data_size;

    uint32_t timestamp_low = timestamp & 0x00FFFFFF;
    flv_data[offset++] = (uint8_t)(timestamp_low >> 16);
    flv_data[offset++] = (uint8_t)(timestamp_low >> 8);
    flv_data[offset++] = (uint8_t)timestamp_low;
    flv_data[offset++] = 0;  // timestamp_ext
    flv_data[offset++] = 0; flv_data[offset++] = 0; flv_data[offset++] = 0;
    flv_data[offset++] = 0;  // stream_id
    flv_data[offset++] = 8;  // 音频标签

    // 音频数据
    flv_data[offset++] = (10 << 4) | (3 << 2) | (1 << 1) | 1;  // AAC格式
    for (int i = 0; i < data_size - 1; i++) {
        flv_data[offset++] = (uint8_t)(i % 256);
    }

    // previous_tag_size
    uint32_t tag_total_size = 11 + data_size;
    flv_data[offset++] = (uint8_t)(tag_total_size >> 24);
    flv_data[offset++] = (uint8_t)(tag_total_size >> 16);
    flv_data[offset++] = (uint8_t)(tag_total_size >> 8);
    flv_data[offset++] = (uint8_t)tag_total_size;

    // 分三次处理数据
    uint8_t output[2048];
    size_t chunk1 = 15;  // 第一块（部分头部）
    size_t chunk2 = 30;  // 第二块
    size_t chunk3 = offset - chunk1 - chunk2;  // 剩余数据

    size_t result1 = decoder_decode(decoder, flv_data, chunk1, false, output, sizeof(output));
    size_t result2 = decoder_decode(decoder, flv_data + chunk1, chunk2, false, output, sizeof(output));
    size_t result3 = decoder_decode(decoder, flv_data + chunk1 + chunk2, chunk3, true, output, sizeof(output));

    decoder_destroy(decoder);
}

// 测试解码器重置功能
TEST(FlvDecoderTest, ResetFunctionality) {
    Decoder* decoder = flv_decoder_create();
    ASSERT_NE(decoder, nullptr);

    EXPECT_TRUE(decoder_init(decoder));

    // 发送一些数据
    uint8_t header[9] = {'F', 'L', 'V', 0x01, 0x01, 0x00, 0x00, 0x00, 0x09};
    uint8_t output[1024];
    decoder_decode(decoder, header, sizeof(header), false, output, sizeof(output));

    // 重置解码器
    decoder_reset(decoder);

    // 重置后应该可以重新使用
    decoder_decode(decoder, header, sizeof(header), false, output, sizeof(output));

    decoder_destroy(decoder);
}

// 测试解码器内存管理
TEST(FlvDecoderTest, MemoryManagement) {
    // 多次创建和销毁解码器，确保没有内存泄漏
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = flv_decoder_create();
        ASSERT_NE(decoder, nullptr);

        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

// 测试流式处理边界情况
TEST(FlvDecoderTest, StreamingEdgeCases) {
    Decoder* decoder = flv_decoder_create();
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

// 测试不同FLV版本
TEST(FlvDecoderTest, FlvVersions) {
    // 测试FLV版本1
    {
        Decoder* decoder = flv_decoder_create();
        ASSERT_NE(decoder, nullptr);
        decoder_init(decoder);

        uint8_t header[9] = {'F', 'L', 'V', 0x01, 0x01, 0x00, 0x00, 0x00, 0x09};
        uint8_t output[1024];
        size_t result = decoder_decode(decoder, header, sizeof(header), false, output, sizeof(output));
        EXPECT_EQ(result, 0);

        decoder_destroy(decoder);
    }

    // 测试FLV版本未知（未来版本）
    {
        Decoder* decoder = flv_decoder_create();
        ASSERT_NE(decoder, nullptr);
        decoder_init(decoder);

        uint8_t header[9] = {'F', 'L', 'V', 0x02, 0x01, 0x00, 0x00, 0x00, 0x09};  // 版本2
        uint8_t output[1024];
        size_t result = decoder_decode(decoder, header, sizeof(header), false, output, sizeof(output));
        // 应该仍然处理，但可能警告版本不匹配
        EXPECT_EQ(result, 0);

        decoder_destroy(decoder);
    }
}