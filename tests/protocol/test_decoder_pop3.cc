#include <gtest/gtest.h>
extern "C" {
#include "decoders/protocol/decoder_pop3.h"
#include "decoder.h"
}

// 基础测试：创建和销毁
TEST(Pop3DecoderTest, CreateAndDestroy) {
    Decoder* d = pop3_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "pop3");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

// 测试：简单命令
TEST(Pop3DecoderTest, SimpleCommand) {
    Decoder* d = pop3_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* data = "USER testuser\r\n";

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)data, strlen(data), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：OK响应
TEST(Pop3DecoderTest, OkResponse) {
    Decoder* d = pop3_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* data = "+OK POP3 server ready\r\n";

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)data, strlen(data), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：ERR响应
TEST(Pop3DecoderTest, ErrResponse) {
    Decoder* d = pop3_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* data = "-ERR Authentication failed\r\n";

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)data, strlen(data), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：登录序列
TEST(Pop3DecoderTest, LoginSequence) {
    Decoder* d = pop3_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t out[2048] = {0};

    // USER命令
    const char* user_cmd = "USER testuser\r\n";
    size_t n = d->decode(d, (const uint8_t*)user_cmd, strlen(user_cmd), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    d->reset(d);

    // OK响应
    const char* ok_resp = "+OK\r\n";
    n = d->decode(d, (const uint8_t*)ok_resp, strlen(ok_resp), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    d->reset(d);

    // PASS命令
    const char* pass_cmd = "PASS testpass\r\n";
    n = d->decode(d, (const uint8_t*)pass_cmd, strlen(pass_cmd), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    d->reset(d);

    // 登录成功响应
    const char* login_ok = "+OK Logged in\r\n";
    n = d->decode(d, (const uint8_t*)login_ok, strlen(login_ok), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：STAT命令
TEST(Pop3DecoderTest, StatCommand) {
    Decoder* d = pop3_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t out[2048] = {0};

    const char* stat_cmd = "STAT\r\n";
    size_t n = d->decode(d, (const uint8_t*)stat_cmd, strlen(stat_cmd), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    d->reset(d);

    const char* stat_resp = "+OK 2 320\r\n";
    n = d->decode(d, (const uint8_t*)stat_resp, strlen(stat_resp), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：LIST多行响应
TEST(Pop3DecoderTest, ListMultiline) {
    Decoder* d = pop3_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t out[2048] = {0};

    const char* list_cmd = "LIST\r\n";
    size_t n = d->decode(d, (const uint8_t*)list_cmd, strlen(list_cmd), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    d->reset(d);

    const char* list_resp = "+OK 2 messages\r\n1 120\r\n2 200\r\n.\r\n";
    n = d->decode(d, (const uint8_t*)list_resp, strlen(list_resp), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：RETR获取邮件
TEST(Pop3DecoderTest, RetrMessage) {
    Decoder* d = pop3_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t out[2048] = {0};

    const char* retr_cmd = "RETR 1\r\n";
    size_t n = d->decode(d, (const uint8_t*)retr_cmd, strlen(retr_cmd), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    d->reset(d);

    const char* retr_resp =
        "+OK 120 octets\r\n"
        "From: sender@example.com\r\n"
        "To: receiver@example.com\r\n"
        "Subject: Test\r\n"
        "\r\n"
        "Hello World\r\n"
        ".\r\n";
    n = d->decode(d, (const uint8_t*)retr_resp, strlen(retr_resp), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：QUIT命令
TEST(Pop3DecoderTest, QuitCommand) {
    Decoder* d = pop3_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t out[2048] = {0};

    const char* quit_cmd = "QUIT\r\n";
    size_t n = d->decode(d, (const uint8_t*)quit_cmd, strlen(quit_cmd), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    d->reset(d);

    const char* quit_resp = "+OK Bye\r\n";
    n = d->decode(d, (const uint8_t*)quit_resp, strlen(quit_resp), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：流式解析
TEST(Pop3DecoderTest, StreamingParse) {
    Decoder* d = pop3_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* data = "USER testuser\r\n";

    uint8_t out[2048] = {0};

    // 分段发送
    size_t n1 = d->decode(d, (const uint8_t*)data, 8, false, out, sizeof(out));
    EXPECT_EQ(n1, 0u);

    size_t n2 = d->decode(d, (const uint8_t*)data + 8, strlen(data) - 8, true, out, sizeof(out));
    EXPECT_EQ(n2, 0u);

    decoder_destroy(d);
}

// 测试：重置功能
TEST(Pop3DecoderTest, ResetDecoder) {
    Decoder* d = pop3_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 发送部分数据
    const char* part = "USER tes";
    uint8_t out[2048] = {0};
    d->decode(d, (const uint8_t*)part, strlen(part), false, out, sizeof(out));

    // 重置
    d->reset(d);

    // 发送完整命令
    const char* full = "STAT\r\n";
    size_t n = d->decode(d, (const uint8_t*)full, strlen(full), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
