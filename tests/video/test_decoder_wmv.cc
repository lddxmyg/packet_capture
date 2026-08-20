#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/video/decoder_wmv.h"
#include "decoder.h"
}

// ASF对象GUID常量（小端字节序）
static const uint8_t ASF_HEADER_OBJECT_GUID[16] = ASF_GUID_HEADER_OBJECT;
static const uint8_t ASF_DATA_OBJECT_GUID[16] = ASF_GUID_DATA_OBJECT;
static const uint8_t ASF_FILE_PROPERTIES_GUID[16] = ASF_GUID_FILE_PROPERTIES_OBJECT;
static const uint8_t ASF_STREAM_PROPERTIES_GUID[16] = ASF_GUID_STREAM_PROPERTIES_OBJECT;
static const uint8_t ASF_VIDEO_STREAM_GUID[16] = ASF_GUID_VIDEO_STREAM;
static const uint8_t ASF_AUDIO_STREAM_GUID[16] = ASF_GUID_AUDIO_STREAM;

// 辅助函数：将64位整数写入缓冲区（小端字节序）
static void write_u64_le(uint8_t* buffer, uint64_t value) {
    for (int i = 0; i < 8; i++) {
        buffer[i] = (value >> (i * 8)) & 0xFF;
    }
}

// 辅助函数：将32位整数写入缓冲区（小端字节序）
static void write_u32_le(uint8_t* buffer, uint32_t value) {
    for (int i = 0; i < 4; i++) {
        buffer[i] = (value >> (i * 8)) & 0xFF;
    }
}

// 辅助函数：将16位整数写入缓冲区（小端字节序）
static void write_u16_le(uint8_t* buffer, uint16_t value) {
    for (int i = 0; i < 2; i++) {
        buffer[i] = (value >> (i * 8)) & 0xFF;
    }
}

// 创建简单的ASF Header Object子对象数据用于测试（不含Header Object自身的头）
static void create_test_asf_sub_objects(uint8_t* buffer, size_t* size) {
    size_t offset = 0;

    // 1. File Properties Object (108 bytes with 32-byte ASFObjectHeader)
    memcpy(buffer + offset, ASF_FILE_PROPERTIES_GUID, 16);
    offset += 16;

    // File Properties Object大小（108字节）
    write_u64_le(buffer + offset, 108);
    offset += 8;

    // 保留字段
    write_u64_le(buffer + offset, 0);
    offset += 8;

    // 文件ID GUID（任意值）
    uint8_t file_id[16] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
                           0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10};
    memcpy(buffer + offset, file_id, 16);
    offset += 16;

    // 文件大小：1MB
    write_u64_le(buffer + offset, 1024 * 1024);
    offset += 8;

    // 创建日期：0（表示未设置）
    write_u64_le(buffer + offset, 0);
    offset += 8;

    // 数据包数量：1000
    write_u64_le(buffer + offset, 1000);
    offset += 8;

    // 播放时长：60秒（60,000,000 * 100纳秒 = 6,000,000,000）
    write_u64_le(buffer + offset, 6000000000ULL);
    offset += 8;

    // 发送时长：与播放时长相同
    write_u64_le(buffer + offset, 6000000000ULL);
    offset += 8;

    // 预卷时间：3000毫秒
    write_u32_le(buffer + offset, 3000);
    offset += 4;

    // 标志：可查找
    write_u32_le(buffer + offset, ASF_FLAG_SEEKABLE);
    offset += 4;

    // 最小数据包大小：1000字节
    write_u32_le(buffer + offset, 1000);
    offset += 4;

    // 最大数据包大小：5000字节
    write_u32_le(buffer + offset, 5000);
    offset += 4;

    // 最大比特率：1 Mbps
    write_u32_le(buffer + offset, 1000000);
    offset += 4;

    // 2. Stream Properties Object（视频流, 126 bytes）
    memcpy(buffer + offset, ASF_STREAM_PROPERTIES_GUID, 16);
    offset += 16;

    // Stream Properties Object大小（126字节）
    write_u64_le(buffer + offset, 126);
    offset += 8;

    // 保留字段
    write_u64_le(buffer + offset, 0);
    offset += 8;

    // 流类型：视频
    memcpy(buffer + offset, ASF_VIDEO_STREAM_GUID, 16);
    offset += 16;

    // 错误纠正类型GUID（全0表示无）
    uint8_t error_correction_guid[16] = {0};
    memcpy(buffer + offset, error_correction_guid, 16);
    offset += 16;

    // 时间偏移：0
    write_u64_le(buffer + offset, 0);
    offset += 8;

    // 类型特定数据大小：40（ASFVideoStreamFormatData大小）
    write_u32_le(buffer + offset, 40);
    offset += 4;

    // 错误纠正数据大小：0
    write_u32_le(buffer + offset, 0);
    offset += 4;

    // 流标志：启用
    write_u16_le(buffer + offset, ASF_STREAM_FLAG_ENABLED);
    offset += 2;

    // 保留字段
    write_u32_le(buffer + offset, 0);
    offset += 4;

    // 视频流格式数据
    // 宽度：640像素
    write_u32_le(buffer + offset, 640);
    offset += 4;

    // 高度：480像素
    write_u32_le(buffer + offset, 480);
    offset += 4;

    // 保留字段（12字节）
    memset(buffer + offset, 0, 12);
    offset += 12;

    // 格式数据大小：16（WMV1 GUID大小）
    write_u32_le(buffer + offset, 16);
    offset += 4;

    // WMV1编解码器GUID
    static const uint8_t WMV1_GUID[16] = WMV_GUID_WMV1;
    memcpy(buffer + offset, WMV1_GUID, 16);
    offset += 16;

    *size = offset;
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
    // 解码器可能返回元数据对象，但字段应为默认值
    if (metadata) {
        EXPECT_STREQ(metadata->format_name, "WMV (ASF)");
        EXPECT_STREQ(metadata->mime_type, "video/x-ms-wmv");
        EXPECT_FALSE(metadata->has_video);
        EXPECT_FALSE(metadata->has_audio);
        EXPECT_EQ(metadata->is_complete, false);
        decoder_free_metadata(metadata);
    }

    // 销毁解码器
    decoder_destroy(decoder);
}

// 测试基本的ASF Header Object解析
TEST(WmvDecoderTest, AsfHeaderParsing) {
    Decoder* decoder = wmv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 创建测试ASF子对象数据（File Properties + Stream Properties）
    uint8_t sub_objects[1024];
    size_t sub_objects_size = 0;
    create_test_asf_sub_objects(sub_objects, &sub_objects_size);

    // 将子对象包装在Header Object中
    uint8_t full_asf_object[1024 + 32];
    size_t offset = 0;

    // Header Object头
    memcpy(full_asf_object + offset, ASF_HEADER_OBJECT_GUID, 16);
    offset += 16;

    // 对象大小（Header Object头 + 子对象数据）
    write_u64_le(full_asf_object + offset, 32 + sub_objects_size);
    offset += 8;

    // 保留字段
    write_u64_le(full_asf_object + offset, 0);
    offset += 8;

    // 子对象数据
    memcpy(full_asf_object + offset, sub_objects, sub_objects_size);
    offset += sub_objects_size;

    uint8_t output[1024];

    // 解码应该接受数据
    size_t result = decoder_decode(decoder, full_asf_object, offset,
                                   true, output, sizeof(output));

    // 获取元数据
    DecoderMetadata* metadata = decoder_get_metadata(decoder);
    // 此时应该已经有元数据
    ASSERT_NE(metadata, nullptr);
    EXPECT_STREQ(metadata->format_name, "WMV (ASF)");
    EXPECT_STREQ(metadata->mime_type, "video/x-ms-wmv");

    // 检查提取的元数据
    EXPECT_TRUE(metadata->has_video);
    EXPECT_FALSE(metadata->has_audio); // 我们的测试数据只有视频流
    EXPECT_EQ(metadata->video_width, 640u);
    EXPECT_EQ(metadata->video_height, 480u);
    EXPECT_EQ(metadata->duration_ms, 600000u); // 60秒 * 1000
    EXPECT_EQ(metadata->file_size, 1024u * 1024u);

    decoder_free_metadata(metadata);

    decoder_destroy(decoder);
}

// 测试流式处理（分块发送数据）
TEST(WmvDecoderTest, StreamingProcessing) {
    Decoder* decoder = wmv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 创建测试ASF子对象数据
    uint8_t sub_objects[1024];
    size_t sub_objects_size = 0;
    create_test_asf_sub_objects(sub_objects, &sub_objects_size);

    // 将子对象包装在Header Object中
    uint8_t full_asf_object[1024 + 32];
    size_t total_size = 0;

    // Header Object头
    memcpy(full_asf_object + total_size, ASF_HEADER_OBJECT_GUID, 16);
    total_size += 16;

    // 对象大小
    write_u64_le(full_asf_object + total_size, 32 + sub_objects_size);
    total_size += 8;

    // 保留字段
    write_u64_le(full_asf_object + total_size, 0);
    total_size += 8;

    // 子对象数据
    memcpy(full_asf_object + total_size, sub_objects, sub_objects_size);
    total_size += sub_objects_size;

    uint8_t output[1024];

    // 分块发送数据（模拟流式处理）
    size_t chunk_size = 64; // 小块
    size_t bytes_sent = 0;
    size_t total_output = 0;

    while (bytes_sent < total_size) {
        size_t remaining = total_size - bytes_sent;
        size_t current_chunk = (remaining < chunk_size) ? remaining : chunk_size;
        bool is_final = (bytes_sent + current_chunk >= total_size);

        size_t result = decoder_decode(decoder,
                                       full_asf_object + bytes_sent,
                                       current_chunk,
                                       is_final,
                                       output,
                                       sizeof(output));

        // decode函数可能返回0（没有解码输出）或状态信息
        total_output += result;

        bytes_sent += current_chunk;
    }

    // 获取元数据
    DecoderMetadata* metadata = decoder_get_metadata(decoder);
    ASSERT_NE(metadata, nullptr);

    // 检查元数据是否已正确提取
    EXPECT_TRUE(metadata->has_video);
    EXPECT_EQ(metadata->video_width, 640u);
    EXPECT_EQ(metadata->video_height, 480u);

    decoder_free_metadata(metadata);
    decoder_destroy(decoder);
}

// 测试无效的ASF数据
TEST(WmvDecoderTest, InvalidData) {
    Decoder* decoder = wmv_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 无效数据（太短）
    uint8_t invalid_data[4] = {0x00, 0x00, 0x00, 0x00};
    uint8_t output[1024];

    size_t result = decoder_decode(decoder, invalid_data, sizeof(invalid_data),
                                   false, output, sizeof(output));
    // 应该处理失败，但decode函数可能返回0（不产生输出）
    EXPECT_EQ(result, 0);

    // 元数据应该仍然可获取（但字段为默认值）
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

        // 发送一些数据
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

    // 创建包含音频流的ASF数据
    uint8_t asf_data[512];
    size_t offset = 0;

    // Header Object头
    memcpy(asf_data + offset, ASF_HEADER_OBJECT_GUID, 16);
    offset += 16;

    // Header Object大小（稍后回填）
    size_t header_size_offset = offset;
    write_u64_le(asf_data + offset, 0); // placeholder
    offset += 8;

    // 保留字段
    write_u64_le(asf_data + offset, 0);
    offset += 8;

    size_t sub_objects_start = offset;

    // File Properties Object（108字节）
    memcpy(asf_data + offset, ASF_FILE_PROPERTIES_GUID, 16);
    offset += 16;

    write_u64_le(asf_data + offset, 108);
    offset += 8;

    write_u64_le(asf_data + offset, 0);
    offset += 8;

    // 跳过File Properties的其他字段（填充零）
    memset(asf_data + offset, 0, 108 - 32);
    offset += 108 - 32;

    // Stream Properties Object（音频流）
    memcpy(asf_data + offset, ASF_STREAM_PROPERTIES_GUID, 16);
    offset += 16;

    // 计算Stream Properties大小: 32(header) + 16(stream_type) + 16(error_correction) + 8(time_offset) + 4(type_specific_size) + 4(error_correction_size) + 2(flags) + 4(reserved) + 18(audio format data) = 104
    write_u64_le(asf_data + offset, 104);
    offset += 8;

    write_u64_le(asf_data + offset, 0);
    offset += 8;

    // 流类型：音频
    memcpy(asf_data + offset, ASF_AUDIO_STREAM_GUID, 16);
    offset += 16;

    // 错误纠正类型GUID
    uint8_t error_correction_guid[16] = {0};
    memcpy(asf_data + offset, error_correction_guid, 16);
    offset += 16;

    // 时间偏移：0
    write_u64_le(asf_data + offset, 0);
    offset += 8;

    // 类型特定数据大小：18（ASFAudioStreamFormatData最小大小）
    write_u32_le(asf_data + offset, 18);
    offset += 4;

    // 错误纠正数据大小：0
    write_u32_le(asf_data + offset, 0);
    offset += 4;

    // 流标志：启用
    write_u16_le(asf_data + offset, ASF_STREAM_FLAG_ENABLED);
    offset += 2;

    // 保留字段
    write_u32_le(asf_data + offset, 0);
    offset += 4;

    // 音频流格式数据
    // 编解码器ID：0x0161（WMA）
    write_u16_le(asf_data + offset, 0x0161);
    offset += 2;

    // 声道数：2
    write_u16_le(asf_data + offset, 2);
    offset += 2;

    // 采样率：44100 Hz
    write_u32_le(asf_data + offset, 44100);
    offset += 4;

    // 平均字节率：128000 bps / 8 = 16000 B/s
    write_u32_le(asf_data + offset, 16000);
    offset += 4;

    // 块对齐：4
    write_u16_le(asf_data + offset, 4);
    offset += 2;

    // 每采样位数：16
    write_u16_le(asf_data + offset, 16);
    offset += 2;

    // 编解码器特定数据大小：0
    write_u16_le(asf_data + offset, 0);
    offset += 2;

    // 回填Header Object大小
    write_u64_le(asf_data + header_size_offset, (uint64_t)offset);

    uint8_t output[1024];

    // 解码数据
    size_t result = decoder_decode(decoder, asf_data, offset,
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

    // 空数据
    size_t result = decoder_decode(decoder, nullptr, 0,
                                   false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    // 空指针数据
    result = decoder_decode(decoder, nullptr, 100,
                            false, output, sizeof(output));
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试协议名称获取
TEST(WmvDecoderTest, ProtocolName) {
    Decoder* decoder = wmv_decoder_create();
    ASSERT_NE(decoder, nullptr);

    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "wmv");

    // 多次调用应返回相同结果
    EXPECT_STREQ(decoder_get_protocol(decoder), "wmv");

    decoder_destroy(decoder);
}