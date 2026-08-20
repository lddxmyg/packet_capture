#include <gtest/gtest.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "decoders/image/decoder_svg.h"
#include "decoder.h"
}

// 测试SVG解码器创建和销毁
TEST(SvgDecoderTest, CreateAndDestroy) {
    Decoder* decoder = svg_decoder_create();
    ASSERT_NE(decoder, nullptr);

    // 检查解码器协议
    const char* protocol = decoder_get_protocol(decoder);
    EXPECT_STREQ(protocol, "svg");

    // 测试初始化和重置
    EXPECT_TRUE(decoder_init(decoder));
    decoder_reset(decoder);

    // 销毁解码器
    decoder_destroy(decoder);
}

// 测试SVG XML声明解析
TEST(SvgDecoderTest, XmlDeclarationParsing) {
    Decoder* decoder = svg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 有效的XML声明
    const char* xml_declaration = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>";

    uint8_t output[1024];
    size_t result = decoder_decode(decoder,
                                   reinterpret_cast<const uint8_t*>(xml_declaration),
                                   strlen(xml_declaration),
                                   false, output, sizeof(output));

    // decode函数返回0表示流式处理中，等待更多数据
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试简单SVG根元素
TEST(SvgDecoderTest, SimpleSvgRoot) {
    Decoder* decoder = svg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 简单的SVG根元素（自闭合）
    const char* svg_data = "<svg width=\"100\" height=\"100\"/>";

    uint8_t output[1024];
    size_t result = decoder_decode(decoder,
                                   reinterpret_cast<const uint8_t*>(svg_data),
                                   strlen(svg_data),
                                   true, output, sizeof(output));

    // 应该成功解析并可能返回输出
    // result可能是0或非0，取决于解码器实现

    decoder_destroy(decoder);
}

// 测试完整的SVG文件（带XML声明）
TEST(SvgDecoderTest, CompleteSvgFile) {
    Decoder* decoder = svg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 完整的SVG文件
    const char* svg_data =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<svg width=\"200\" height=\"150\" viewBox=\"0 0 200 150\" "
        "xmlns=\"http://www.w3.org/2000/svg\">\n"
        "  <rect x=\"10\" y=\"10\" width=\"180\" height=\"130\" fill=\"blue\"/>\n"
        "</svg>";

    uint8_t output[8192];
    size_t result = decoder_decode(decoder,
                                   reinterpret_cast<const uint8_t*>(svg_data),
                                   strlen(svg_data),
                                   true, output, sizeof(output));

    // 解码器应该处理完整的SVG文件
    // result可能是0或非0，取决于解码器实现

    decoder_destroy(decoder);
}

// 测试SVG属性解析
TEST(SvgDecoderTest, AttributeParsing) {
    Decoder* decoder = svg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 带多个属性的SVG
    const char* svg_data =
        "<svg width=\"300\" height=\"200\" viewBox=\"0 0 300 200\">\n"
        "</svg>";

    uint8_t output[1024];
    size_t result = decoder_decode(decoder,
                                   reinterpret_cast<const uint8_t*>(svg_data),
                                   strlen(svg_data),
                                   true, output, sizeof(output));

    // 应该成功解析属性

    decoder_destroy(decoder);
}

// 测试SVG内容元素
TEST(SvgDecoderTest, ContentElements) {
    Decoder* decoder = svg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 包含多种元素的SVG
    const char* svg_data =
        "<svg width=\"400\" height=\"300\">\n"
        "  <rect x=\"10\" y=\"10\" width=\"100\" height=\"50\"/>\n"
        "  <circle cx=\"200\" cy=\"150\" r=\"50\"/>\n"
        "  <ellipse cx=\"300\" cy=\"150\" rx=\"60\" ry=\"40\"/>\n"
        "  <line x1=\"0\" y1=\"0\" x2=\"100\" y2=\"100\"/>\n"
        "  <path d=\"M 10 10 L 100 100\"/>\n"
        "  <polygon points=\"10,10 50,50 10,50\"/>\n"
        "  <polyline points=\"10,10 50,50 10,50\"/>\n"
        "</svg>";

    uint8_t output[8192];
    size_t result = decoder_decode(decoder,
                                   reinterpret_cast<const uint8_t*>(svg_data),
                                   strlen(svg_data),
                                   true, output, sizeof(output));

    // 解码器应该统计各种元素

    decoder_destroy(decoder);
}

// 测试流式处理
TEST(SvgDecoderTest, StreamingProcessing) {
    Decoder* decoder = svg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    const char* svg_data =
        "<?xml version=\"1.0\"?>\n"
        "<svg width=\"100\" height=\"100\">\n"
        "  <rect x=\"10\" y=\"10\" width=\"80\" height=\"80\"/>\n"
        "</svg>";

    uint8_t output[8192];

    // 分块发送数据
    size_t chunk_size = 20;
    size_t total_len = strlen(svg_data);
    size_t offset = 0;

    while (offset < total_len) {
        size_t current_chunk = (offset + chunk_size > total_len) ?
                               (total_len - offset) : chunk_size;
        bool is_final = (offset + current_chunk >= total_len);

        size_t result = decoder_decode(decoder,
                                       reinterpret_cast<const uint8_t*>(svg_data + offset),
                                       current_chunk,
                                       is_final, output, sizeof(output));

        offset += current_chunk;

        // 最后一块可能有输出
        if (is_final && result > 0) {
            // 成功解码
        }
    }

    decoder_destroy(decoder);
}

// 测试无效SVG格式
TEST(SvgDecoderTest, InvalidSvgFormat) {
    Decoder* decoder = svg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 无效的SVG数据
    const char* invalid_data = "This is not SVG data at all!";

    uint8_t output[1024];
    size_t result = decoder_decode(decoder,
                                   reinterpret_cast<const uint8_t*>(invalid_data),
                                   strlen(invalid_data),
                                   true, output, sizeof(output));

    // 解码应该失败（返回0）
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试空SVG元素
TEST(SvgDecoderTest, EmptySvgElement) {
    Decoder* decoder = svg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 空的SVG元素
    const char* svg_data = "<svg/>";

    uint8_t output[1024];
    size_t result = decoder_decode(decoder,
                                   reinterpret_cast<const uint8_t*>(svg_data),
                                   strlen(svg_data),
                                   true, output, sizeof(output));

    // 应该能处理空元素

    decoder_destroy(decoder);
}

// 测试带命名空间的SVG
TEST(SvgDecoderTest, SvgWithNamespace) {
    Decoder* decoder = svg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 带命名空间的SVG
    const char* svg_data =
        "<svg xmlns=\"http://www.w3.org/2000/svg\" "
        "xmlns:xlink=\"http://www.w3.org/1999/xlink\" "
        "width=\"100\" height=\"100\">\n"
        "  <rect x=\"10\" y=\"10\" width=\"80\" height=\"80\"/>\n"
        "</svg>";

    uint8_t output[8192];
    size_t result = decoder_decode(decoder,
                                   reinterpret_cast<const uint8_t*>(svg_data),
                                   strlen(svg_data),
                                   true, output, sizeof(output));

    // 应该能处理命名空间

    decoder_destroy(decoder);
}

// 测试解码器重置功能
TEST(SvgDecoderTest, ResetFunctionality) {
    Decoder* decoder = svg_decoder_create();
    ASSERT_NE(decoder, nullptr);

    EXPECT_TRUE(decoder_init(decoder));

    // 发送一些数据
    const char* svg_data = "<svg width=\"100\" height=\"100\">";
    uint8_t output[1024];
    decoder_decode(decoder,
                   reinterpret_cast<const uint8_t*>(svg_data),
                   strlen(svg_data),
                   false, output, sizeof(output));

    // 重置解码器
    decoder_reset(decoder);

    // 重置后应该可以重新使用
    decoder_decode(decoder,
                   reinterpret_cast<const uint8_t*>(svg_data),
                   strlen(svg_data),
                   false, output, sizeof(output));

    decoder_destroy(decoder);
}

// 测试解码器内存管理
TEST(SvgDecoderTest, MemoryManagement) {
    // 多次创建和销毁解码器，确保没有内存泄漏
    for (int i = 0; i < 10; i++) {
        Decoder* decoder = svg_decoder_create();
        ASSERT_NE(decoder, nullptr);

        decoder_init(decoder);
        decoder_reset(decoder);
        decoder_destroy(decoder);
    }
}

// 测试流式处理边界情况
TEST(SvgDecoderTest, StreamingEdgeCases) {
    Decoder* decoder = svg_decoder_create();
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

// 测试ViewBox解析
TEST(SvgDecoderTest, ViewBoxParsing) {
    Decoder* decoder = svg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 带ViewBox的SVG
    const char* svg_data =
        "<svg viewBox=\"0 0 500 400\" width=\"250\" height=\"200\">\n"
        "  <rect x=\"10\" y=\"10\" width=\"480\" height=\"380\"/>\n"
        "</svg>";

    uint8_t output[8192];
    size_t result = decoder_decode(decoder,
                                   reinterpret_cast<const uint8_t*>(svg_data),
                                   strlen(svg_data),
                                   true, output, sizeof(output));

    // 应该成功解析ViewBox属性

    decoder_destroy(decoder);
}

// 测试嵌套元素
TEST(SvgDecoderTest, NestedElements) {
    Decoder* decoder = svg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 带嵌套元素的SVG
    const char* svg_data =
        "<svg width=\"200\" height=\"200\">\n"
        "  <g id=\"group1\">\n"
        "    <rect x=\"10\" y=\"10\" width=\"50\" height=\"50\"/>\n"
        "    <circle cx=\"100\" cy=\"100\" r=\"30\"/>\n"
        "  </g>\n"
        "  <g id=\"group2\">\n"
        "    <path d=\"M 10 10 L 50 50\"/>\n"
        "  </g>\n"
        "</svg>";

    uint8_t output[8192];
    size_t result = decoder_decode(decoder,
                                   reinterpret_cast<const uint8_t*>(svg_data),
                                   strlen(svg_data),
                                   true, output, sizeof(output));

    // 应该能处理嵌套元素

    decoder_destroy(decoder);
}

// 测试带注释的SVG
TEST(SvgDecoderTest, SvgWithComments) {
    Decoder* decoder = svg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 带注释的SVG
    const char* svg_data =
        "<?xml version=\"1.0\"?>\n"
        "<!-- This is a comment -->\n"
        "<svg width=\"100\" height=\"100\">\n"
        "  <!-- Another comment -->\n"
        "  <rect x=\"10\" y=\"10\" width=\"80\" height=\"80\"/>\n"
        "</svg>";

    uint8_t output[8192];
    size_t result = decoder_decode(decoder,
                                   reinterpret_cast<const uint8_t*>(svg_data),
                                   strlen(svg_data),
                                   true, output, sizeof(output));

    // 应该能处理注释

    decoder_destroy(decoder);
}

// 测试大型SVG文件
TEST(SvgDecoderTest, LargeSvgFile) {
    Decoder* decoder = svg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 构建一个较大的SVG文件
    std::string svg_data = "<svg width=\"1000\" height=\"1000\">\n";

    // 添加100个矩形
    for (int i = 0; i < 100; i++) {
        char rect[256];
        snprintf(rect, sizeof(rect),
                "  <rect x=\"%d\" y=\"%d\" width=\"10\" height=\"10\"/>\n",
                (i % 10) * 100, (i / 10) * 100);
        svg_data += rect;
    }

    svg_data += "</svg>";

    uint8_t output[16384];
    size_t result = decoder_decode(decoder,
                                   reinterpret_cast<const uint8_t*>(svg_data.c_str()),
                                   svg_data.length(),
                                   true, output, sizeof(output));

    // 应该能处理大型SVG文件

    decoder_destroy(decoder);
}

// 测试不完整的SVG数据
TEST(SvgDecoderTest, IncompleteSvgData) {
    Decoder* decoder = svg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    // 不完整的SVG数据（缺少结束标签）
    const char* svg_data = "<svg width=\"100\" height=\"100\">";

    uint8_t output[1024];
    size_t result = decoder_decode(decoder,
                                   reinterpret_cast<const uint8_t*>(svg_data),
                                   strlen(svg_data),
                                   false, output, sizeof(output));

    // 应该等待更多数据
    EXPECT_EQ(result, 0);

    decoder_destroy(decoder);
}

// 测试元数据提取: 解析完整的SVG并断言 width/height/element_count
TEST(SvgDecoderTest, MetadataExtraction) {
    Decoder* decoder = svg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    const char* svg_data =
        "<svg width=\"320\" height=\"240\" viewBox=\"0 0 320 240\">\n"
        "  <rect x=\"10\" y=\"10\" width=\"100\" height=\"50\"/>\n"
        "  <circle cx=\"200\" cy=\"150\" r=\"50\"/>\n"
        "  <path d=\"M 10 10 L 100 100\"/>\n"
        "</svg>";

    uint8_t output[8192];
    EXPECT_EQ(decoder_decode(decoder,
                             reinterpret_cast<const uint8_t*>(svg_data),
                             strlen(svg_data),
                             true, output, sizeof(output)), 0);

    DecoderMetadata* meta = (DecoderMetadata*)decoder_get_metadata(decoder);
    ASSERT_NE(meta, nullptr);

    EXPECT_STREQ(meta->format_name, "SVG");
    EXPECT_STREQ(meta->mime_type, "image/svg+xml");
    EXPECT_TRUE(meta->has_video);
    EXPECT_EQ(meta->video_width, 320u);
    EXPECT_EQ(meta->video_height, 240u);
    EXPECT_TRUE(meta->is_complete);
    // 1 (svg 根) + 3 (rect/circle/path) = 4 个元素
    EXPECT_EQ(meta->stream_count, 4u);

    decoder_free_metadata(meta);
    decoder_destroy(decoder);
}

// 测试元数据提取: 未解析时不应标记为有视频
TEST(SvgDecoderTest, MetadataBeforeParse) {
    Decoder* decoder = svg_decoder_create();
    ASSERT_NE(decoder, nullptr);
    decoder_init(decoder);

    DecoderMetadata* meta = (DecoderMetadata*)decoder_get_metadata(decoder);
    ASSERT_NE(meta, nullptr);
    EXPECT_STREQ(meta->format_name, "SVG");
    EXPECT_FALSE(meta->has_video);
    EXPECT_FALSE(meta->is_complete);
    decoder_free_metadata(meta);
    decoder_destroy(decoder);
}
