#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" {
#include "decoders/video/decoder_wmv.h"
#include "decoder.h"
}

// ASF对象GUID常量（小端字节序）
static const uint8_t ASF_HEADER_OBJECT_GUID[16] = ASF_GUID_HEADER_OBJECT;
static const uint8_t ASF_FILE_PROPERTIES_GUID[16] = ASF_GUID_FILE_PROPERTIES_OBJECT;
static const uint8_t ASF_STREAM_PROPERTIES_GUID[16] = ASF_GUID_STREAM_PROPERTIES_OBJECT;
static const uint8_t ASF_CODEC_LIST_GUID[16] = ASF_GUID_CODEC_LIST_OBJECT;
static const uint8_t ASF_VIDEO_STREAM_GUID[16] = ASF_GUID_VIDEO_STREAM;
static const uint8_t ASF_AUDIO_STREAM_GUID[16] = ASF_GUID_AUDIO_STREAM;

// ============ 小端字节序写入辅助 ============
static void push_u16(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back((uint8_t)(v & 0xFF));
    b.push_back((uint8_t)(v >> 8));
}
static void push_u32(std::vector<uint8_t>& b, uint32_t v) {
    for (int i = 0; i < 4; i++) b.push_back((uint8_t)(v >> (8 * i)));
}
static void push_u64(std::vector<uint8_t>& b, uint64_t v) {
    for (int i = 0; i < 8; i++) b.push_back((uint8_t)(v >> (8 * i)));
}
static void push_guid(std::vector<uint8_t>& b, const uint8_t g[16]) {
    b.insert(b.end(), g, g + 16);
}
// 写入 ASCII → UTF-16LE 字符串，前置 WORD 长度（字节数）
static void push_utf16(std::vector<uint8_t>& b, const char* s) {
    size_t n = strlen(s);
    push_u16(b, (uint16_t)(n * 2));
    for (size_t i = 0; i < n; i++) { b.push_back((uint8_t)s[i]); b.push_back(0); }
}

// ============ ASF 子对象构造（符合 ASF 规范，对象头 24 字节） ============

// File Properties Object (104 字节)
static void build_file_props(std::vector<uint8_t>& b) {
    push_guid(b, ASF_FILE_PROPERTIES_GUID);
    push_u64(b, 104);                       // ObjectSize
    uint8_t file_id[16] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
    push_guid(b, file_id);                   // FileID
    push_u64(b, 1024 * 1024);                // FileSize = 1MB
    push_u64(b, 0);                          // CreationDate
    push_u64(b, 1000);                       // DataPackets
    push_u64(b, 600000000ULL);               // PlayDuration = 60s (100ns units)
    push_u64(b, 600000000ULL);               // SendDuration
    push_u64(b, 3000);                       // Preroll (QWORD, ms)
    push_u32(b, ASF_FLAG_SEEKABLE);          // Flags
    push_u32(b, 1000);                       // MinDataPacketSize
    push_u32(b, 5000);                       // MaxDataPacketSize
    push_u32(b, 1000000);                    // MaxBitrate
}

// Stream Properties Object (视频流): 78 + 29 = 107 字节
static void build_video_stream(std::vector<uint8_t>& b) {
    push_guid(b, ASF_STREAM_PROPERTIES_GUID);
    push_u64(b, 78 + 29);                    // ObjectSize
    push_guid(b, ASF_VIDEO_STREAM_GUID);     // StreamType
    uint8_t zero_guid[16] = {0};
    push_guid(b, zero_guid);                 // ErrorCorrectionType
    push_u64(b, 0);                          // TimeOffset
    push_u32(b, 29);                         // TypeSpecificDataSize (13 + 16)
    push_u32(b, 0);                          // ErrorCorrectionDataSize
    push_u16(b, ASF_STREAM_FLAG_ENABLED);    // Flags
    push_u32(b, 0);                          // Reserved
    // 类型特定数据（视频格式）
    push_u32(b, 640);                        // width
    push_u32(b, 480);                        // height
    b.push_back(0);                          // reserved_flags
    push_u32(b, 16);                         // format_data_size
    static const uint8_t WMV1_GUID[16] = WMV_GUID_WMV1;
    push_guid(b, WMV1_GUID);                 // 编解码器 GUID
}

// Stream Properties Object (音频流): 78 + 18 = 96 字节
static void build_audio_stream(std::vector<uint8_t>& b) {
    push_guid(b, ASF_STREAM_PROPERTIES_GUID);
    push_u64(b, 78 + 18);                    // ObjectSize
    push_guid(b, ASF_AUDIO_STREAM_GUID);     // StreamType
    uint8_t zero_guid[16] = {0};
    push_guid(b, zero_guid);                 // ErrorCorrectionType
    push_u64(b, 0);                          // TimeOffset
    push_u32(b, 18);                         // TypeSpecificDataSize (WAVEFORMATEX)
    push_u32(b, 0);                          // ErrorCorrectionDataSize
    push_u16(b, ASF_STREAM_FLAG_ENABLED);    // Flags
    push_u32(b, 0);                          // Reserved
    // 类型特定数据（音频格式 WAVEFORMATEX）
    push_u16(b, 0x0161);                     // codec_id (WMA8)
    push_u16(b, 2);                          // channels
    push_u32(b, 44100);                      // samples_per_second
    push_u32(b, 16000);                      // avg_bytes_per_second
    push_u16(b, 4);                          // block_align
    push_u16(b, 16);                         // bits_per_sample
    push_u16(b, 0);                          // codec_specific_data_size
}

// Codec List Object: 2 条编解码器 (视频 + 音频)
static void build_codec_list(std::vector<uint8_t>& b) {
    size_t codec_start = b.size();           // 记录对象起始位置（相对大小用）
    push_guid(b, ASF_CODEC_LIST_GUID);
    size_t size_pos = b.size();
    push_u64(b, 0);                          // ObjectSize 占位
    uint8_t zero_guid[16] = {0};
    push_guid(b, zero_guid);                 // Reserved GUID
    push_u32(b, 2);                          // CodecEntriesCount

    // 条目 1: 视频 "Windows Media Video 9"
    push_u16(b, 1);                          // type = 视频
    push_utf16(b, "Windows Media Video 9");
    push_u16(b, 0);                          // 描述长度
    push_u16(b, 0);                          // 信息长度
    // 条目 2: 音频 "Windows Media Audio 9.1"
    push_u16(b, 2);                          // type = 音频
    push_utf16(b, "Windows Media Audio 9.1");
    push_u16(b, 0);
    push_u16(b, 0);

    // 回填 ObjectSize（相对 Codec List 起始位置）
    uint64_t total = b.size() - codec_start;
    for (int i = 0; i < 8; i++) b[size_pos + i] = (uint8_t)(total >> (8 * i));
}

// 构造完整的 ASF Header Object
static std::vector<uint8_t> build_asf_file(bool with_audio) {
    std::vector<uint8_t> sub;
    build_file_props(sub);
    if (with_audio) build_audio_stream(sub); else build_video_stream(sub);
    build_codec_list(sub);

    std::vector<uint8_t> b;
    push_guid(b, ASF_HEADER_OBJECT_GUID);
    size_t size_pos = b.size();
    push_u64(b, 0);                          // ObjectSize 占位
    b.insert(b.end(), sub.begin(), sub.end());
    uint64_t total = b.size();
    for (int i = 0; i < 8; i++) b[size_pos + i] = (uint8_t)(total >> (8 * i));
    return b;
}

// 从私有数据读取编解码器列表
static void expect_codec_list(Decoder* decoder) {
    WMVDecoderData* data = (WMVDecoderData*)decoder->private_data;
    ASSERT_NE(data, nullptr);
    EXPECT_EQ(data->codec_count, 2u);

    uint16_t type0 = (uint16_t)(data->codec_list[0][0] | ((uint16_t)data->codec_list[0][1] << 8));
    uint16_t type1 = (uint16_t)(data->codec_list[1][0] | ((uint16_t)data->codec_list[1][1] << 8));
    EXPECT_EQ(type0, 1u);                    // 视频
    EXPECT_EQ(type1, 2u);                    // 音频
    EXPECT_STREQ((const char*)data->codec_list[0] + 2, "Windows Media Video 9");
    EXPECT_STREQ((const char*)data->codec_list[1] + 2, "Windows Media Audio 9.1");
}

// 测试WMV解码器创建和销毁
TEST(WmvDecoderTest, CreateAndDestroy) {
    Decoder* decoder = wmv_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 检查解码器协议
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "wmv");

    // 测试初始化和重置
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);

    // 测试元数据函数（初始状态下应为默认值）
    DecoderMetadata* metadata = decoder_get_metadata(decoder);
    if (metadata) {
        EXPECT_STREQ(metadata->format_name, "WMV (ASF)");
        EXPECT_STREQ(metadata->mime_type, "video/x-ms-wmv");
        EXPECT_FALSE(metadata->has_video);
        EXPECT_FALSE(metadata->has_audio);
        EXPECT_FALSE(metadata->is_complete);
        decoder_free_metadata(metadata);
    }

    // 销毁解码器
    decoder_destroy(decoder);
}

// 测试基本的ASF Header Object解析（真实 ASF 布局）
TEST(WmvDecoderTest, AsfHeaderParsing) {
    Decoder* decoder = wmv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    std::vector<uint8_t> full_asf_object = build_asf_file(false);

    uint8_t output[1024];
    size_t result = decoder_decode(decoder, full_asf_object.data(), full_asf_object.size(),
                                   true, output, sizeof(output));

    // 获取元数据
    DecoderMetadata* metadata = decoder_get_metadata(decoder);
    ASSERT_NE(metadata, nullptr);
    EXPECT_STREQ(metadata->format_name, "WMV (ASF)");
    EXPECT_STREQ(metadata->mime_type, "video/x-ms-wmv");

    // 检查提取的元数据
    EXPECT_TRUE(metadata->has_video);
    EXPECT_FALSE(metadata->has_audio); // 我们的测试数据只有视频流
    EXPECT_EQ(metadata->video_width, 640u);
    EXPECT_EQ(metadata->video_height, 480u);
    EXPECT_EQ(metadata->duration_ms, 60000u); // 60秒
    EXPECT_EQ(metadata->file_size, 1024u * 1024u);
    EXPECT_STREQ(metadata->codec_name, "WMV1");

    decoder_free_metadata(metadata);

    // 检查编解码器列表
    expect_codec_list(decoder);

    decoder_destroy(decoder);
}

// 测试流式处理（分块发送数据）
TEST(WmvDecoderTest, StreamingProcessing) {
    Decoder* decoder = wmv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    std::vector<uint8_t> full_asf_object = build_asf_file(false);
    uint8_t output[1024];

    // 分块发送数据（模拟流式处理）
    size_t chunk_size = 64;
    size_t bytes_sent = 0;
    while (bytes_sent < full_asf_object.size()) {
        size_t remaining = full_asf_object.size() - bytes_sent;
        size_t current_chunk = (remaining < chunk_size) ? remaining : chunk_size;
        bool is_final = (bytes_sent + current_chunk >= full_asf_object.size());
        decoder_decode(decoder,
                       full_asf_object.data() + bytes_sent,
                       current_chunk, is_final, output, sizeof(output));
        bytes_sent += current_chunk;
    }

    // 获取元数据
    DecoderMetadata* metadata = decoder_get_metadata(decoder);
    ASSERT_NE(metadata, nullptr);
    EXPECT_TRUE(metadata->has_video);
    EXPECT_EQ(metadata->video_width, 640u);
    EXPECT_EQ(metadata->video_height, 480u);
    decoder_free_metadata(metadata);

    expect_codec_list(decoder);

    decoder_destroy(decoder);
}

// 测试无效的ASF数据
TEST(WmvDecoderTest, InvalidData) {
    Decoder* decoder = wmv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t invalid_data[4] = {0x00, 0x00, 0x00, 0x00};
    uint8_t output[1024];

    size_t result = decoder_decode(decoder, invalid_data, sizeof(invalid_data),
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    DecoderMetadata* metadata = decoder_get_metadata(decoder);
    if (metadata) {
        EXPECT_STREQ(metadata->format_name, "WMV (ASF)");
        decoder_free_metadata(metadata);
    }

    decoder_destroy(decoder);
}

// 测试多次创建和销毁（内存泄漏检查）
TEST(WmvDecoderTest, MultipleCreateDestroy) {
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = wmv_decoder_create();
        ASSERT_NE(decoder, nullptr);

        EXPECT_TRUE(decoder_init(decoder));

        uint8_t test_data[100];
        memset(test_data, 0xAA, sizeof(test_data));
        uint8_t output[1024];

        decoder_decode(decoder, test_data, sizeof(test_data),
                       false, output, sizeof(output));

        decoder_destroy(decoder);
    }
}

// 测试音频流解析
TEST(WmvDecoderTest, AudioStreamParsing) {
    Decoder* decoder = wmv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    std::vector<uint8_t> asf_data = build_asf_file(true);
    uint8_t output[1024];

    decoder_decode(decoder, asf_data.data(), asf_data.size(),
                   true, output, sizeof(output));

    // 检查元数据
    DecoderMetadata* metadata = decoder_get_metadata(decoder);
    ASSERT_NE(metadata, nullptr);

    EXPECT_FALSE(metadata->has_video);
    EXPECT_TRUE(metadata->has_audio);
    EXPECT_EQ(metadata->audio_sample_rate, 44100u);
    EXPECT_EQ(metadata->audio_channels, 2u);
    EXPECT_EQ(metadata->audio_bits_per_sample, 16u);

    decoder_free_metadata(metadata);
    decoder_destroy(decoder);
}

// 测试空数据
TEST(WmvDecoderTest, EmptyData) {
    Decoder* decoder = wmv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    uint8_t output[1024];

    size_t result = decoder_decode(decoder, nullptr, 0, false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    result = decoder_decode(decoder, nullptr, 100, false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试协议名称获取
TEST(WmvDecoderTest, ProtocolName) {
    Decoder* decoder = wmv_decoder_create();
    ASSERT_NE(decoder, nullptr);

    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "wmv");
    EXPECT_STREQ(decoder_get_protocol(decoder), "wmv");

    decoder_destroy(decoder);
}
