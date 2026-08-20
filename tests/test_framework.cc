#include <gtest/gtest.h>
#include <cstring>

extern "C" {
#include "framework.h"
#include "dummy_decoder.h"
}

// 测试解码器管理器
TEST(FrameworkTest, DecoderManager) {
    DecoderManager* manager = decoder_manager_create();
    ASSERT_NE(manager, nullptr);

    // 注册解码器
    bool registered = decoder_manager_register(manager, "jpeg", jpeg_decoder_create);
    EXPECT_TRUE(registered);

    registered = decoder_manager_register(manager, "h264", h264_decoder_create);
    EXPECT_TRUE(registered);

    // 创建解码器
    Decoder* jpeg_decoder = decoder_manager_create_decoder(manager, "jpeg");
    ASSERT_NE(jpeg_decoder, nullptr);
    EXPECT_STREQ(decoder_get_protocol(jpeg_decoder), "jpeg");

    Decoder* h264_decoder = decoder_manager_create_decoder(manager, "h264");
    ASSERT_NE(h264_decoder, nullptr);
    EXPECT_STREQ(decoder_get_protocol(h264_decoder), "h264");

    // 测试未知协议
    Decoder* unknown_decoder = decoder_manager_create_decoder(manager, "unknown");
    EXPECT_EQ(unknown_decoder, nullptr);

    // 清理
    decoder_destroy(jpeg_decoder);
    decoder_destroy(h264_decoder);
    decoder_manager_destroy(manager);
}

// 测试框架基本功能
TEST(FrameworkTest, FrameworkBasic) {
    // 创建管理器并注册解码器
    DecoderManager* manager = decoder_manager_create();
    decoder_manager_register(manager, "jpeg", jpeg_decoder_create);
    decoder_manager_register(manager, "png", png_decoder_create);

    // 创建框架
    DecoderFramework* framework = framework_create(manager);
    ASSERT_NE(framework, nullptr);

    // 测试数据
    uint8_t jpeg_data[] = "JPEG test data END";
    uint8_t png_data[] = "PNG test data END";

    // 处理JPEG数据（指定协议）
    DataFrame* frame = framework_process_packet(
        framework, jpeg_data, sizeof(jpeg_data) - 1, PROTOCOL_JPEG);

    // 注意：模拟解码器可能不会产生输出，这里只检查框架不崩溃
    if (frame) {
        framework_free_dataframe(frame);
    }

    // 处理PNG数据（自动检测）
    frame = framework_process_packet(
        framework, png_data, sizeof(png_data) - 1, PROTOCOL_UNKNOWN);

    if (frame) {
        framework_free_dataframe(frame);
    }

    // 清理
    framework_destroy(framework);
    decoder_manager_destroy(manager);
}

// 测试流式处理
TEST(FrameworkTest, Streaming) {
    DecoderManager* manager = decoder_manager_create();
    decoder_manager_register(manager, "jpeg", jpeg_decoder_create);

    DecoderFramework* framework = framework_create(manager);

    // 模拟TCP分段数据
    const char* full_data = "This is JPEG stream data with END marker";
    size_t full_len = strlen(full_data);

    // 分成3个分段
    size_t segment1 = full_len / 3;
    size_t segment2 = full_len / 3;
    size_t segment3 = full_len - segment1 - segment2;

    // 处理分段1
    DataFrame* frame = framework_process_packet(
        framework, (uint8_t*)full_data, segment1, PROTOCOL_JPEG);
    // 可能没有完整帧，这是预期的

    // 处理分段2
    frame = framework_process_packet(
        framework, (uint8_t*)full_data + segment1, segment2, PROTOCOL_JPEG);

    // 处理分段3（包含END标记）
    frame = framework_process_packet(
        framework, (uint8_t*)full_data + segment1 + segment2, segment3, PROTOCOL_JPEG);
    // 可能产生完整帧

    if (frame) {
        framework_free_dataframe(frame);
    }

    framework_destroy(framework);
    decoder_manager_destroy(manager);
}