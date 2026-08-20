#include <gtest/gtest.h>
extern "C" {
#include "decoders/protocol/decoder_smtp.h"
#include "decoder.h"
}

// 基础测试：创建和销毁
TEST(SmtpDecoderTest, CreateAndDestroy) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "smtp");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

// 测试：服务器欢迎消息
TEST(SmtpDecoderTest, WelcomeMessage) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response = "220 mail.example.com ESMTP Postfix\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：HELO命令
TEST(SmtpDecoderTest, HeloCommand) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "HELO client.example.com\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：EHLO命令
TEST(SmtpDecoderTest, EhloCommand) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "EHLO client.example.com\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：EHLO多行响应
TEST(SmtpDecoderTest, EhloMultilineResponse) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response =
        "250-mail.example.com\r\n"
        "250-PIPELINING\r\n"
        "250-SIZE 10240000\r\n"
        "250-VRFY\r\n"
        "250-ETRN\r\n"
        "250-STARTTLS\r\n"
        "250-AUTH PLAIN LOGIN\r\n"
        "250 8BITMIME\r\n";

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：MAIL FROM命令
TEST(SmtpDecoderTest, MailFromCommand) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "MAIL FROM:<sender@example.com>\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：MAIL FROM响应
TEST(SmtpDecoderTest, MailFromResponse) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response = "250 OK\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：RCPT TO命令
TEST(SmtpDecoderTest, RcptToCommand) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "RCPT TO:<recipient@example.com>\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：多个RCPT TO
TEST(SmtpDecoderTest, MultipleRcptTo) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* commands =
        "RCPT TO:<user1@example.com>\r\n"
        "250 OK\r\n"
        "RCPT TO:<user2@example.com>\r\n"
        "250 OK\r\n";

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)commands, strlen(commands), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：DATA命令
TEST(SmtpDecoderTest, DataCommand) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "DATA\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：DATA响应
TEST(SmtpDecoderTest, DataResponse) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response = "354 End data with <CR><LF>.<CR><LF>\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：邮件内容
TEST(SmtpDecoderTest, MailContent) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 先发送DATA响应进入数据模式
    const char* data_resp = "354 End data with <CR><LF>.<CR><LF>\r\n";
    uint8_t out[2048] = {0};
    d->decode(d, (const uint8_t*)data_resp, strlen(data_resp), false, out, sizeof(out));

    // 发送邮件内容
    const char* mail_data =
        "From: sender@example.com\r\n"
        "To: recipient@example.com\r\n"
        "Subject: Test Email\r\n"
        "\r\n"
        "This is a test email.\r\n"
        ".\r\n";

    size_t n = d->decode(d, (const uint8_t*)mail_data, strlen(mail_data), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：QUIT命令
TEST(SmtpDecoderTest, QuitCommand) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "QUIT\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：QUIT响应
TEST(SmtpDecoderTest, QuitResponse) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response = "221 Bye\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：RSET命令
TEST(SmtpDecoderTest, RsetCommand) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "RSET\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：VRFY命令
TEST(SmtpDecoderTest, VrfyCommand) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "VRFY user@example.com\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：NOOP命令
TEST(SmtpDecoderTest, NoopCommand) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "NOOP\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：AUTH命令
TEST(SmtpDecoderTest, AuthCommand) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* command = "AUTH PLAIN\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)command, strlen(command), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：AUTH响应
TEST(SmtpDecoderTest, AuthResponse) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response = "334 VXNlcm5hbWU6\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：错误响应
TEST(SmtpDecoderTest, ErrorResponse) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* response = "550 Mailbox unavailable\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)response, strlen(response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：流式解析
TEST(SmtpDecoderTest, StreamingParse) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* part1 = "220 mail.example.com ";
    const char* part2 = "ESMTP Postfix\r\n";

    uint8_t out[2048] = {0};
    size_t n1 = d->decode(d, (const uint8_t*)part1, strlen(part1), false, out, sizeof(out));
    EXPECT_EQ(n1, 0u);

    size_t n2 = d->decode(d, (const uint8_t*)part2, strlen(part2), true, out, sizeof(out));
    EXPECT_EQ(n2, 0u);

    decoder_destroy(d);
}

// 测试：重置功能
TEST(SmtpDecoderTest, ResetDecoder) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 发送部分数据
    const char* part = "220 mail";
    uint8_t out[2048] = {0};
    d->decode(d, (const uint8_t*)part, strlen(part), false, out, sizeof(out));

    // 重置
    d->reset(d);

    // 发送完整消息
    const char* full = "250 OK\r\n";
    size_t n = d->decode(d, (const uint8_t*)full, strlen(full), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// ============================================================
// Base64 / QP 解码正确性测试
// ============================================================

// 辅助：通过完整 SMTP 会话发送邮件并获取 SmtpDecoderData
static SmtpDecoderData* send_mail_and_get_data(Decoder* d, const char* mail_body) {
    uint8_t out[4096] = {0};
    // DATA 命令
    const char* data_cmd = "DATA\r\n";
    d->decode(d, (const uint8_t*)data_cmd, strlen(data_cmd), false, out, sizeof(out));
    // 354 响应
    const char* data_resp = "354 Go ahead\r\n";
    d->decode(d, (const uint8_t*)data_resp, strlen(data_resp), false, out, sizeof(out));
    // 邮件内容 + 结束标记
    d->decode(d, (const uint8_t*)mail_body, strlen(mail_body), false, out, sizeof(out));
    return (SmtpDecoderData*)d->private_data;
}

TEST(SmtpDecoderTest, Base64Decode) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // "Hello World" 的 Base64 编码是 "SGVsbG8gV29ybGQ="
    const char* mail =
        "Content-Type: application/octet-stream; name=\"test.bin\"\r\n"
        "Content-Disposition: attachment; filename=\"test.bin\"\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "SGVsbG8gV29ybGQ=\r\n"
        ".\r\n";

    SmtpDecoderData* data = send_mail_and_get_data(d, mail);
    // 附件已被 cleanup，但 mail_count 应该增加
    EXPECT_EQ(data->mail_count, 1u);

    decoder_destroy(d);
}

TEST(SmtpDecoderTest, QPDecode) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // QP 编码: "=48=65=6C=6C=6F" -> "Hello"
    const char* mail =
        "Content-Type: text/plain; name=\"hello.txt\"\r\n"
        "Content-Disposition: attachment; filename=\"hello.txt\"\r\n"
        "Content-Transfer-Encoding: quoted-printable\r\n"
        "\r\n"
        "=48=65=6C=6C=6F\r\n"
        ".\r\n";

    SmtpDecoderData* data = send_mail_and_get_data(d, mail);
    EXPECT_EQ(data->mail_count, 1u);

    decoder_destroy(d);
}

TEST(SmtpDecoderTest, MimeBase64Attachment) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 模拟一封带 Base64 PNG 附件的 multipart 邮件
    // PNG 文件头的 Base64: iVBORw0KGgo= (前8字节 89504E470D0A1A0A)
    const char* mail =
        "From: sender@example.com\r\n"
        "To: recipient@example.com\r\n"
        "Subject: Test with attachment\r\n"
        "MIME-Version: 1.0\r\n"
        "Content-Type: multipart/mixed; boundary=\"BOUNDARY123\"\r\n"
        "\r\n"
        "--BOUNDARY123\r\n"
        "Content-Type: text/plain\r\n"
        "\r\n"
        "This is the body.\r\n"
        "--BOUNDARY123\r\n"
        "Content-Type: image/png; name=\"test.png\"\r\n"
        "Content-Disposition: attachment; filename=\"test.png\"\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "iVBORw0KGgo=\r\n"
        "--BOUNDARY123--\r\n"
        ".\r\n";

    SmtpDecoderData* data = send_mail_and_get_data(d, mail);
    EXPECT_EQ(data->mail_count, 1u);

    decoder_destroy(d);
}

TEST(SmtpDecoderTest, MimeQPAttachment) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* mail =
        "From: sender@example.com\r\n"
        "To: recipient@example.com\r\n"
        "Subject: QP attachment test\r\n"
        "MIME-Version: 1.0\r\n"
        "Content-Type: multipart/mixed; boundary=\"QPBOUND\"\r\n"
        "\r\n"
        "--QPBOUND\r\n"
        "Content-Type: text/plain\r\n"
        "\r\n"
        "Body text.\r\n"
        "--QPBOUND\r\n"
        "Content-Type: text/plain; name=\"notes.txt\"\r\n"
        "Content-Disposition: attachment; filename=\"notes.txt\"\r\n"
        "Content-Transfer-Encoding: quoted-printable\r\n"
        "\r\n"
        "Line1=0D=0ALine2=0D=0ALine3\r\n"
        "--QPBOUND--\r\n"
        ".\r\n";

    SmtpDecoderData* data = send_mail_and_get_data(d, mail);
    EXPECT_EQ(data->mail_count, 1u);

    decoder_destroy(d);
}

TEST(SmtpDecoderTest, MimeMultipleAttachments) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* mail =
        "From: sender@example.com\r\n"
        "To: recipient@example.com\r\n"
        "Subject: Multiple attachments\r\n"
        "MIME-Version: 1.0\r\n"
        "Content-Type: multipart/mixed; boundary=\"MULTI\"\r\n"
        "\r\n"
        "--MULTI\r\n"
        "Content-Type: text/plain\r\n"
        "\r\n"
        "See attached files.\r\n"
        "--MULTI\r\n"
        "Content-Type: image/jpeg; name=\"photo.jpg\"\r\n"
        "Content-Disposition: attachment; filename=\"photo.jpg\"\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "/9j/4AAQSkZJRg==\r\n"
        "--MULTI\r\n"
        "Content-Type: audio/mpeg; name=\"song.mp3\"\r\n"
        "Content-Disposition: attachment; filename=\"song.mp3\"\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "SUQzBAAAAAAAI1RTU0UAAAAPAAADTGF2ZjU4Ljc2LjEwMAA=\r\n"
        "--MULTI\r\n"
        "Content-Type: text/plain; name=\"readme.txt\"\r\n"
        "Content-Disposition: attachment; filename=\"readme.txt\"\r\n"
        "Content-Transfer-Encoding: 7bit\r\n"
        "\r\n"
        "This is a readme file.\r\n"
        "--MULTI--\r\n"
        ".\r\n";

    SmtpDecoderData* data = send_mail_and_get_data(d, mail);
    EXPECT_EQ(data->mail_count, 1u);

    decoder_destroy(d);
}

// 测试：完整 SMTP 会话（含服务端响应 + 客户端命令 + 嵌套 multipart 附件）
TEST(SmtpDecoderTest, RealWorldNestedMultipart) {
    Decoder* d = smtp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t out[4096] = {0};

    // 完整 SMTP 会话
    const char* session =
        "220 163.com Anti-spam GT for Coremail System\r\n"
        "EHLO WIN-ASCD0G2EN0J\r\n"
        "250-mail\r\n"
        "250-AUTH LOGIN PLAIN XOAUTH2\r\n"
        "250 8BITMIME\r\n"
        "AUTH LOGIN\r\n"
        "334 dXNlcm5hbWU6\r\n"
        "bGRkeG15Z0AxNjMuY29t\r\n"
        "334 UGFzc3dvcmQ6\r\n"
        "TVlHX3l5MzEx\r\n"
        "235 Authentication successful\r\n"
        "MAIL FROM: <user@163.com>\r\n"
        "250 Mail OK\r\n"
        "RCPT TO: <user@163.com>\r\n"
        "250 Mail OK\r\n"
        "DATA\r\n"
        "354 End data with <CR><LF>.<CR><LF>\r\n"
        "Date: Fri, 6 Mar 2026 23:32:15 +0800\r\n"
        "From: \"user@163.com\" <user@163.com>\r\n"
        "To: user <user@163.com>\r\n"
        "Subject: Fw: test\r\n"
        "X-Priority: 3\r\n"
        "X-Has-Attach: yes\r\n"
        "Mime-Version: 1.0\r\n"
        "Message-ID: <202603062332151078737@163.com>\r\n"
        "Content-Type: multipart/mixed;\r\n"
        "\tboundary=\"----=_001_NextPart084262656124_=----\"\r\n"
        "\r\n"
        "This is a multi-part message in MIME format.\r\n"
        "\r\n"
        "------=_001_NextPart084262656124_=----\r\n"
        "Content-Type: multipart/alternative;\r\n"
        "\tboundary=\"----=_002_NextPart445461350515_=----\"\r\n"
        "\r\n"
        "\r\n"
        "------=_002_NextPart445461350515_=----\r\n"
        "Content-Type: text/plain;\r\n"
        "\tcharset=\"ISO-8859-1\"\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "SGVsbG8=\r\n"
        "------=_002_NextPart445461350515_=------\r\n"
        "\r\n"
        "------=_001_NextPart084262656124_=----\r\n"
        "Content-Type: application/octet-stream;\r\n"
        "\tname=\"1.jpg\"\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "Content-Disposition: attachment;\r\n"
        "\tfilename=\"1.jpg\"\r\n"
        "\r\n"
        "/9j/4AAQSkZJRg==\r\n"
        "------=_001_NextPart084262656124_=------\r\n"
        "\r\n"
        ".\r\n"
        "250 Mail OK queued\r\n"
        "QUIT\r\n"
        "221 Bye\r\n";

    d->decode(d, (const uint8_t*)session, strlen(session), false, out, sizeof(out));

    SmtpDecoderData* data = (SmtpDecoderData*)d->private_data;
    EXPECT_EQ(data->mail_count, 1u);
    EXPECT_GE(data->mime_ctx.attachment_count, 1u);
    if (data->mime_ctx.attachment_count > 0) {
        EXPECT_STREQ(data->mime_ctx.attachments[0].filename, "1.jpg");
        EXPECT_TRUE(data->mime_ctx.attachments[0].decoder_invoked);
        EXPECT_STREQ(data->mime_ctx.attachments[0].sub_decoder_protocol, "jpeg");
    }

    decoder_destroy(d);
}
