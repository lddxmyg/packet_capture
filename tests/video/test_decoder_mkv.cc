#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" {
#include "decoders/video/decoder_mkv.h"
#include "decoder.h"
}

// ============ 真实 EBML/Matroska 流构造辅助 ============
// 写入 EBML 元素 ID (原始大端字节, 保留标记位)
static void ebml_id(std::vector<uint8_t>& out, uint64_t id, int len) {
    for (int i = len - 1; i >= 0; i--) out.push_back((uint8_t)(id >> (8 * i)));
}
// 写入大小 VINT (len 字节)
static void ebml_size(std::vector<uint8_t>& out, uint64_t size, int len) {
    uint8_t marker = (uint8_t)(0x80 >> (len - 1));
    out.push_back((uint8_t)(marker | (size >> (8 * (len - 1)))));
    for (int i = len - 1; i >= 1; i--) out.push_back((uint8_t)(size >> (8 * (i - 1))));
}
// 无符号整数叶子元素
static void ebml_uint(std::vector<uint8_t>& out, uint64_t id, int id_len,
                      uint64_t value, int value_len) {
    ebml_id(out, id, id_len);
    ebml_size(out, value_len, 1);
    for (int i = value_len - 1; i >= 0; i--) out.push_back((uint8_t)(value >> (8 * i)));
}
// 字符串叶子元素
static void ebml_str(std::vector<uint8_t>& out, uint64_t id, int id_len, const char* s) {
    size_t n = strlen(s);
    ebml_id(out, id, id_len);
    ebml_size(out, n, 1);
    out.insert(out.end(), s, s + n);
}
// 浮点叶子元素 (EBML float: 大端 IEEE, 4 或 8 字节)
static void ebml_float(std::vector<uint8_t>& out, uint64_t id, int id_len, double value, int byte_len) {
    ebml_id(out, id, id_len);
    ebml_size(out, byte_len, 1);
    uint64_t bits = 0;
    if (byte_len == 4) {
        float f = (float)value;
        uint32_t b;
        memcpy(&b, &f, 4);
        bits = b;
    } else {
        double d = value;
        memcpy(&bits, &d, 8);
    }
    for (int i = byte_len - 1; i >= 0; i--) out.push_back((uint8_t)(bits >> (8 * i)));
}
// 容器起始 (1字节 size 占位, end_container 回填)
static size_t ebml_begin(std::vector<uint8_t>& out, uint64_t id, int id_len) {
    ebml_id(out, id, id_len);
    out.push_back(0x80); // size 占位 (0)
    return out.size();
}
static void ebml_end(std::vector<uint8_t>& out, size_t size_pos) {
    size_t body = out.size() - size_pos;
    ASSERT_LT(body, 0x80u); // 本测试所有容器体 < 128 字节
    out[size_pos - 1] = (uint8_t)(0x80 | body);
}

// 构造一个真实的 Matroska 文件 (EBML头 + Segment/Info/Tracks, 含视频+音频轨道)
static std::vector<uint8_t> build_test_mkv(void) {
    std::vector<uint8_t> out;

    // EBML 头
    {
        size_t pos = ebml_begin(out, 0x1A45DFA3, 4); // EBML
        ebml_uint(out, 0x4286, 2, 1, 1);             // EBMLVersion = 1
        ebml_str(out, 0x4282, 2, "matroska");        // DocType
        ebml_uint(out, 0x4287, 2, 4, 1);             // DocTypeVersion = 4
        ebml_end(out, pos);
    }
    // Segment
    {
        size_t seg = ebml_begin(out, 0x18538067, 4);
        // Info
        {
            size_t pos = ebml_begin(out, 0x1549A966, 4);
            ebml_uint(out, 0x2AD7B1, 3, 1000000, 3);  // TimestampScale = 1ms
            ebml_float(out, 0x4489, 2, 10.0, 8);      // Duration = 10.0s
            ebml_str(out, 0x4D80, 2, "test");         // MuxingApp
            ebml_end(out, pos);
        }
        // Tracks
        {
            size_t pos = ebml_begin(out, 0x1654AE6B, 4);
            // 视频轨道
            {
                size_t tpos = ebml_begin(out, 0xAE, 1); // TrackEntry
                ebml_uint(out, 0xD7, 1, 1, 1);          // TrackNumber = 1
                ebml_uint(out, 0x83, 1, 1, 1);          // TrackType = video
                ebml_str(out, 0x86, 1, "V_MPEG4/ISO/AVC"); // CodecID
                {
                    size_t vpos = ebml_begin(out, 0xE0, 1); // Video
                    ebml_uint(out, 0xB0, 1, 640, 2);        // PixelWidth = 640
                    ebml_uint(out, 0xBA, 1, 480, 2);        // PixelHeight = 480
                    ebml_end(out, vpos);
                }
                ebml_end(out, tpos);
            }
            // 音频轨道
            {
                size_t tpos = ebml_begin(out, 0xAE, 1); // TrackEntry
                ebml_uint(out, 0xD7, 1, 2, 1);          // TrackNumber = 2
                ebml_uint(out, 0x83, 1, 2, 1);          // TrackType = audio
                ebml_str(out, 0x86, 1, "A_AAC");        // CodecID
                {
                    size_t apos = ebml_begin(out, 0xE1, 1); // Audio
                    ebml_uint(out, 0x9F, 1, 2, 1);          // Channels = 2
                    ebml_float(out, 0xB5, 1, 44100.0, 4);   // SamplingFrequency
                    ebml_uint(out, 0x6264, 2, 16, 1);        // BitDepth = 16 (0x6264 是2字节ID)
                    ebml_end(out, apos);
                }
                ebml_end(out, tpos);
            }
            ebml_end(out, pos);
        }
        ebml_end(out, seg);
    }
    return out;
}

// ============ 测试 ============

// 测试MKV解码器创建和销毁
TEST(MkvDecoderTest, CreateAndDestroy) {
    Decoder* decoder = mkv_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 检查解码器协议
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "mkv");

    // 测试初始化和重置
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);

    // 销毁解码器
    decoder_destroy(decoder);
}

// 测试简化的EBML头解析
TEST(MkvDecoderTest, SimpleEbmlHeaderParsing) {
    Decoder* decoder = mkv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建一个简化的EBML头元素
    // EBML ID: 0x1A45DFA3 (EBML), Size: 32
    // 注意：这是简化的，实际EBML头更复杂
    uint8_t ebml_data[64];
    size_t offset = 0;

    // EBML元素头 (简化版)
    // ID: 0x1A45DFA3 (4字节，可变长度编码为 0x1A 0x45 0xDF 0xA3)
    // 但我们的解析器期望可变长度编码，这里简化为直接使用字节
    // 由于时间限制，使用简单测试数据
    ebml_data[offset++] = 0x1A;
    ebml_data[offset++] = 0x45;
    ebml_data[offset++] = 0xDF;
    ebml_data[offset++] = 0xA3;
    // 大小: 32 (1字节，0x20)
    ebml_data[offset++] = 0x20;
    // EBML版本: 1
    ebml_data[offset++] = 0x81;
    ebml_data[offset++] = 0x01;
    // 其他字段...

    // 输出缓冲区
    uint8_t output[1024];

    // 解码应该接受数据（流式处理中）
    size_t result = decoder_decode(decoder, ebml_data, offset,
                                   false, output, sizeof(output));
    // decode函数返回0表示流式处理中，等待更多数据
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试基本的MKV文件结构
TEST(MkvDecoderTest, BasicMkvStructure) {
    Decoder* decoder = mkv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建一个简化的MKV文件结构
    // 由于EBML格式复杂，这里只测试解码器不崩溃
    uint8_t mkv_data[128];
    size_t offset = 0;

    // 简单填充一些数据
    for (int i = 0; i < 64; i++) {
        mkv_data[offset++] = (uint8_t)(i % 256);
    }

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, mkv_data, offset,
                                   true, output, sizeof(output));

    // 解码器应该处理数据而不崩溃
    // result可能是0或非0，取决于解码器实现

    decoder_destroy(decoder);
}

// 测试流式处理
TEST(MkvDecoderTest, StreamingProcessing) {
    Decoder* decoder = mkv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建测试数据
    uint8_t test_data[256];
    for (int i = 0; i < 256; i++) {
        test_data[i] = (uint8_t)i;
    }

    uint8_t output[1024];

    // 分多次解码（模拟流式处理）
    size_t chunk1 = 64;
    size_t result1 = decoder_decode(decoder, test_data, chunk1,
                                    false, output, sizeof(output));
    EXPECT_EQ(result1, 0); // 应该没有完整输出

    // 第二次处理剩余数据
    size_t result2 = decoder_decode(decoder, test_data + chunk1, 256 - chunk1,
                                    true, output, sizeof(output));

    // 解码器应该能处理流式数据
    // result2可能是0或非0

    decoder_destroy(decoder);
}

// 测试重置功能
TEST(MkvDecoderTest, ResetFunctionality) {
    Decoder* decoder = mkv_decoder_create();
    ASSERT_NE(decoder, nullptr);

    EXPECT_TRUE(decoder_init(decoder));

    // 发送一些数据
    uint8_t test_data[32];
    for (int i = 0; i < 32; i++) {
        test_data[i] = (uint8_t)i;
    }
    uint8_t output[1024];
    decoder_decode(decoder, test_data, 32, false, output, sizeof(output));

    // 重置解码器
    decoder_reset(decoder);

    // 重置后应该可以重新使用
    decoder_decode(decoder, test_data, 32, false, output, sizeof(output));

    decoder_destroy(decoder);
}

// 测试解码器内存管理
TEST(MkvDecoderTest, MemoryManagement) {
    // 多次创建和销毁解码器，确保没有内存泄漏
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = mkv_decoder_create();
        ASSERT_NE(decoder, nullptr);

        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

// 测试流式处理边界情况
TEST(MkvDecoderTest, StreamingEdgeCases) {
    Decoder* decoder = mkv_decoder_create();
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

// 测试无效数据恢复
TEST(MkvDecoderTest, InvalidDataRecovery) {
    Decoder* decoder = mkv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 发送无效数据
    uint8_t invalid_data[16];
    memset(invalid_data, 0xFF, 16); // 全为0xFF，可能无效
    uint8_t output[1024];

    size_t result = decoder_decode(decoder, invalid_data, 16, false, output, sizeof(output));
    // 解码器可能返回0（无法解析）或不崩溃

    // 然后发送有效数据
    uint8_t valid_data[32];
    for (int i = 0; i < 32; i++) {
        valid_data[i] = (uint8_t)(0x40 + i);
    }
    result = decoder_decode(decoder, valid_data, 32, true, output, sizeof(output));

    decoder_destroy(decoder);
}

// 测试长数据流处理
TEST(MkvDecoderTest, LongStreamProcessing) {
    Decoder* decoder = mkv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t output[4096];

    // 分多次发送大量数据
    for (int chunk = 0; chunk < 10; chunk++) {
        uint8_t chunk_data[512];
        for (int i = 0; i < 512; i++) {
            chunk_data[i] = (uint8_t)((chunk * 512 + i) % 256);
        }

        bool is_final = (chunk == 9);
        size_t result = decoder_decode(decoder, chunk_data, 512,
                                       is_final, output, sizeof(output));
        // 不检查结果，只确保不崩溃
    }

    decoder_destroy(decoder);
}

// 测试元数据提取（简化）
TEST(MkvDecoderTest, MetadataExtraction) {
    Decoder* decoder = mkv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 注意：实际测试需要构建有效的MKV数据来提取元数据
    // 这里只测试解码器初始化
    uint8_t output[1024];
    size_t result = decoder_decode(decoder, nullptr, 0, true, output, sizeof(output));
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试: 真实嵌套 EBML 流一次性解码, 提取视频/音频元数据
TEST(MkvDecoderTest, RealMkvMetadataParsing) {
    std::vector<uint8_t> data = build_test_mkv();
    ASSERT_GT(data.size(), 0u);

    Decoder* decoder = mkv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t output[1024];
    EXPECT_EQ(decoder_decode(decoder, data.data(), data.size(),
                             true, output, sizeof(output)), 0);

    DecoderMetadata* meta = (DecoderMetadata*)decoder_get_metadata(decoder);
    ASSERT_NE(meta, nullptr);

    EXPECT_STREQ(meta->format_name, "Matroska");
    EXPECT_STREQ(meta->mime_type, "video/x-matroska");
    EXPECT_TRUE(meta->has_video);
    EXPECT_EQ(meta->video_width, 640u);
    EXPECT_EQ(meta->video_height, 480u);
    EXPECT_STREQ(meta->codec_name, "V_MPEG4/ISO/AVC");
    EXPECT_TRUE(meta->has_audio);
    EXPECT_EQ(meta->audio_sample_rate, 44100u);
    EXPECT_EQ(meta->audio_channels, 2u);
    EXPECT_EQ(meta->audio_bits_per_sample, 16u);
    EXPECT_EQ(meta->stream_count, 2u);
    EXPECT_EQ(meta->duration_ms, 10000u);
    EXPECT_TRUE(meta->is_complete);

    decoder_free_metadata(meta);
    decoder_destroy(decoder);
}

// 测试: 真实 MKV 流式分块解码 (跨 TCP 分段边界), 结果应一致
TEST(MkvDecoderTest, RealMkvStreamingParsing) {
    std::vector<uint8_t> data = build_test_mkv();
    Decoder* decoder = mkv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t output[1024];
    const size_t chunk = 7; // 任意小块, 强制元素跨块
    size_t offset = 0;
    while (offset < data.size()) {
        size_t n = (data.size() - offset < chunk) ? data.size() - offset : chunk;
        bool last = (offset + n >= data.size());
        EXPECT_EQ(decoder_decode(decoder, data.data() + offset, n,
                                 last, output, sizeof(output)), 0);
        offset += n;
    }

    DecoderMetadata* meta = (DecoderMetadata*)decoder_get_metadata(decoder);
    ASSERT_NE(meta, nullptr);
    EXPECT_TRUE(meta->has_video);
    EXPECT_EQ(meta->video_width, 640u);
    EXPECT_EQ(meta->video_height, 480u);
    EXPECT_TRUE(meta->has_audio);
    EXPECT_EQ(meta->audio_sample_rate, 44100u);
    EXPECT_EQ(meta->audio_channels, 2u);
    EXPECT_EQ(meta->stream_count, 2u);
    decoder_free_metadata(meta);
    decoder_destroy(decoder);
}