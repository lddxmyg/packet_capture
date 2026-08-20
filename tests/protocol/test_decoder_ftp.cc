#include <gtest/gtest.h>
extern "C" {
#include "decoders/protocol/decoder_ftp.h"
#include "decoder.h"
}

// 基础测试：创建和销毁
TEST(FtpDecoderTest, CreateAndDestroy) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "ftp");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

// 测试：服务器欢迎消息
TEST(FtpDecoderTest, WelcomeMessage) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response = "220 Welcome to FTP Server\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：USER命令
TEST(FtpDecoderTest, UserCommand) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "USER anonymous\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：PASS命令
TEST(FtpDecoderTest, PassCommand) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "PASS guest@example.com\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：登录成功响应
TEST(FtpDecoderTest, LoginSuccessResponse) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response = "230 User logged in, proceed\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：需要密码响应
TEST(FtpDecoderTest, NeedPasswordResponse) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response = "331 Password required for anonymous\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：PWD命令
TEST(FtpDecoderTest, PwdCommand) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "PWD\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：PWD响应
TEST(FtpDecoderTest, PwdResponse) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response = "257 \"/home/user\" is current directory\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：CWD命令
TEST(FtpDecoderTest, CwdCommand) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "CWD /pub/files\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：CWD成功响应
TEST(FtpDecoderTest, CwdSuccessResponse) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response = "250 Directory successfully changed\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：PASV命令
TEST(FtpDecoderTest, PasvCommand) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "PASV\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：PASV响应
TEST(FtpDecoderTest, PasvResponse) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response = "227 Entering Passive Mode (192,168,1,1,195,149)\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：LIST命令
TEST(FtpDecoderTest, ListCommand) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "LIST\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：LIST响应
TEST(FtpDecoderTest, ListResponse) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response = "150 Here comes the directory listing\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：RETR命令
TEST(FtpDecoderTest, RetrCommand) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "RETR file.txt\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：STOR命令
TEST(FtpDecoderTest, StorCommand) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "STOR upload.txt\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：DELE命令
TEST(FtpDecoderTest, DeleCommand) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "DELE oldfile.txt\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：MKD命令
TEST(FtpDecoderTest, MkdCommand) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "MKD newdir\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：RMD命令
TEST(FtpDecoderTest, RmdCommand) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "RMD olddir\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：QUIT命令
TEST(FtpDecoderTest, QuitCommand) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "QUIT\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：QUIT响应
TEST(FtpDecoderTest, QuitResponse) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response = "221 Goodbye\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：多行响应
TEST(FtpDecoderTest, MultilineResponse) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response =
        "214-The following commands are recognized:\r\n"
        " USER PASS ACCT CWD CDUP\r\n"
        " SMNT QUIT REIN PORT PASV\r\n"
        "214 Help OK\r\n";

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：SYST命令
TEST(FtpDecoderTest, SystCommand) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "SYST\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：SYST响应
TEST(FtpDecoderTest, SystResponse) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response = "215 UNIX Type: L8\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：TYPE命令
TEST(FtpDecoderTest, TypeCommand) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "TYPE I\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：错误响应
TEST(FtpDecoderTest, ErrorResponse) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response = "550 File not found\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：流式解析
TEST(FtpDecoderTest, StreamingParse) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* part1 = "220 Welcome to ";
    const char* part2 = "FTP Server\r\n";

    uint8_t out[2048] = {0};
    size_t n1 = d->decode(d, (const uint8_t*)part1, strlen(part1), false, out, sizeof(out));
    EXPECT_EQ(n1, 0u);

    size_t n2 = d->decode(d, (const uint8_t*)part2, strlen(part2), true, out, sizeof(out));
    EXPECT_EQ(n2, 0u);

    decoder_destroy(d);
}

// 测试：重置功能
TEST(FtpDecoderTest, ResetDecoder) {
    Decoder* d = ftp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 发送部分数据
    const char* part = "220 Welcome";
    uint8_t out[2048] = {0};
    d->decode(d, (const uint8_t*)part, strlen(part), false, out, sizeof(out));

    // 重置
    d->reset(d);

    // 发送完整消息
    const char* full = "230 User logged in\r\n";
    size_t n = d->decode(d, (const uint8_t*)full, strlen(full), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
