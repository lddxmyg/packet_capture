#include <gtest/gtest.h>
extern "C" {
#include "decoders/protocol/decoder_http.h"
#include "decoder.h"
}

// 基础测试：创建和销毁
TEST(HttpDecoderTest, CreateAndDestroy) {
    Decoder* d = http_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "http");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

// 测试：简单GET请求
TEST(HttpDecoderTest, SimpleGetRequest) {
    Decoder* d = http_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* request =
        "GET /index.html HTTP/1.1\r\n"
        "Host: www.example.com\r\n"
        "User-Agent: Mozilla/5.0\r\n"
        "Accept: text/html\r\n"
        "\r\n";

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)request, strlen(request), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：POST请求with body
TEST(HttpDecoderTest, PostRequestWithBody) {
    Decoder* d = http_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* request =
        "POST /api/users HTTP/1.1\r\n"
        "Host: api.example.com\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: 27\r\n"
        "\r\n"
        "{\"name\":\"John\",\"age\":30}";

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)request, strlen(request), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：HTTP响应
TEST(HttpDecoderTest, HttpResponse) {
    Decoder* d = http_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: text/html\r\n"
        "Content-Length: 13\r\n"
        "Connection: close\r\n"
        "\r\n"
        "Hello, World!";

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：404响应
TEST(HttpDecoderTest, NotFoundResponse) {
    Decoder* d = http_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response =
        "HTTP/1.1 404 Not Found\r\n"
        "Content-Type: text/html\r\n"
        "Content-Length: 9\r\n"
        "\r\n"
        "Not Found";

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：Chunked编码
TEST(HttpDecoderTest, ChunkedEncoding) {
    Decoder* d = http_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response =
        "HTTP/1.1 200 OK\r\n"
        "Transfer-Encoding: chunked\r\n"
        "\r\n"
        "5\r\n"
        "Hello\r\n"
        "7\r\n"
        ", World\r\n"
        "1\r\n"
        "!\r\n"
        "0\r\n"
        "\r\n";

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：多个头部
TEST(HttpDecoderTest, MultipleHeaders) {
    Decoder* d = http_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* request =
        "GET /api/data HTTP/1.1\r\n"
        "Host: api.example.com\r\n"
        "User-Agent: TestClient/1.0\r\n"
        "Accept: application/json\r\n"
        "Accept-Encoding: gzip, deflate\r\n"
        "Accept-Language: en-US,en;q=0.9\r\n"
        "Connection: keep-alive\r\n"
        "Cookie: session=abc123\r\n"
        "Authorization: Bearer token123\r\n"
        "\r\n";

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)request, strlen(request), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：流式解析
TEST(HttpDecoderTest, StreamingParse) {
    Decoder* d = http_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* part1 = "GET /index.html HTTP/1.1\r\n";
    const char* part2 = "Host: www.example.com\r\n";
    const char* part3 = "User-Agent: Mozilla/5.0\r\n\r\n";

    uint8_t out[2048] = {0};

    size_t n1 = d->decode(d, (const uint8_t*)part1, strlen(part1), false, out, sizeof(out));
    EXPECT_EQ(n1, 0u);

    size_t n2 = d->decode(d, (const uint8_t*)part2, strlen(part2), false, out, sizeof(out));
    EXPECT_EQ(n2, 0u);

    size_t n3 = d->decode(d, (const uint8_t*)part3, strlen(part3), true, out, sizeof(out));
    EXPECT_EQ(n3, 0u);

    decoder_destroy(d);
}

// 测试：HTTP Pipeline（多个请求）
TEST(HttpDecoderTest, HttpPipeline) {
    Decoder* d = http_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* requests =
        "GET /page1.html HTTP/1.1\r\n"
        "Host: www.example.com\r\n"
        "\r\n"
        "GET /page2.html HTTP/1.1\r\n"
        "Host: www.example.com\r\n"
        "\r\n";

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)requests, strlen(requests), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：PUT请求
TEST(HttpDecoderTest, PutRequest) {
    Decoder* d = http_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* request =
        "PUT /api/users/123 HTTP/1.1\r\n"
        "Host: api.example.com\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: 27\r\n"
        "\r\n"
        "{\"name\":\"Jane\",\"age\":25}";

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)request, strlen(request), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：DELETE请求
TEST(HttpDecoderTest, DeleteRequest) {
    Decoder* d = http_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* request =
        "DELETE /api/users/123 HTTP/1.1\r\n"
        "Host: api.example.com\r\n"
        "Authorization: Bearer token456\r\n"
        "\r\n";

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)request, strlen(request), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：500错误响应
TEST(HttpDecoderTest, InternalServerError) {
    Decoder* d = http_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response =
        "HTTP/1.1 500 Internal Server Error\r\n"
        "Content-Type: text/plain\r\n"
        "Content-Length: 21\r\n"
        "\r\n"
        "Internal Server Error";

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：重置功能
TEST(HttpDecoderTest, ResetDecoder) {
    Decoder* d = http_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 发送部分数据
    const char* part1 = "GET /index.html HTTP/1.1\r\n";
    uint8_t out[2048] = {0};
    d->decode(d, (const uint8_t*)part1, strlen(part1), false, out, sizeof(out));

    // 重置解码器
    d->reset(d);

    // 发送完整请求
    const char* request =
        "GET /page.html HTTP/1.1\r\n"
        "Host: www.example.com\r\n"
        "\r\n";
    size_t n = d->decode(d, (const uint8_t*)request, strlen(request), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
