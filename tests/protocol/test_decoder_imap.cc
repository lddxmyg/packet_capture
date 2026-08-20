#include <gtest/gtest.h>
extern "C" {
#include "decoders/protocol/decoder_imap.h"
#include "decoder.h"
}

// 基础测试：创建和销毁
TEST(ImapDecoderTest, CreateAndDestroy) {
    Decoder* d = imap_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "imap");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

// 测试：LOGIN命令
TEST(ImapDecoderTest, LoginCommand) {
    Decoder* d = imap_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* cmd = "A001 LOGIN user password\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)cmd, strlen(cmd), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：SELECT命令
TEST(ImapDecoderTest, SelectCommand) {
    Decoder* d = imap_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* cmd = "A002 SELECT INBOX\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)cmd, strlen(cmd), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：OK响应
TEST(ImapDecoderTest, OkResponse) {
    Decoder* d = imap_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* resp = "A001 OK LOGIN completed\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)resp, strlen(resp), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：未标记响应
TEST(ImapDecoderTest, UntaggedResponse) {
    Decoder* d = imap_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* resp = "* OK IMAP4rev1 Service Ready\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)resp, strlen(resp), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：EXISTS响应
TEST(ImapDecoderTest, ExistsResponse) {
    Decoder* d = imap_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* resp = "* 172 EXISTS\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)resp, strlen(resp), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：FETCH命令
TEST(ImapDecoderTest, FetchCommand) {
    Decoder* d = imap_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* cmd = "A003 FETCH 1 (FLAGS BODY[HEADER])\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)cmd, strlen(cmd), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：LIST响应
TEST(ImapDecoderTest, ListResponse) {
    Decoder* d = imap_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* resp = "* LIST (\\HasNoChildren) \".\" INBOX\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)resp, strlen(resp), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：NO响应
TEST(ImapDecoderTest, NoResponse) {
    Decoder* d = imap_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* resp = "A004 NO [AUTHENTICATIONFAILED] Authentication failed\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)resp, strlen(resp), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：LOGOUT序列
TEST(ImapDecoderTest, LogoutSequence) {
    Decoder* d = imap_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* cmd = "A005 LOGOUT\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)cmd, strlen(cmd), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    // 重置后发送服务器响应
    d->reset(d);

    const char* resp = "* BYE IMAP4rev1 Server logging out\r\nA005 OK LOGOUT completed\r\n";
    n = d->decode(d, (const uint8_t*)resp, strlen(resp), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：续行响应
TEST(ImapDecoderTest, ContinuationResponse) {
    Decoder* d = imap_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* resp = "+ Ready for additional command text\r\n";
    uint8_t out[2048] = {0};
    size_t n = d->decode(d, (const uint8_t*)resp, strlen(resp), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：流式解析
TEST(ImapDecoderTest, StreamingParse) {
    Decoder* d = imap_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* full = "A002 SELECT INBOX\r\n";
    size_t full_len = strlen(full);
    uint8_t out[2048] = {0};

    // 分段发送
    size_t n1 = d->decode(d, (const uint8_t*)full, 10, false, out, sizeof(out));
    EXPECT_EQ(n1, 0u);

    size_t n2 = d->decode(d, (const uint8_t*)full + 10, full_len - 10, true, out, sizeof(out));
    EXPECT_EQ(n2, 0u);

    decoder_destroy(d);
}

// 测试：重置功能
TEST(ImapDecoderTest, ResetDecoder) {
    Decoder* d = imap_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 发送部分数据
    const char* part = "A001 LOG";
    uint8_t out[2048] = {0};
    d->decode(d, (const uint8_t*)part, strlen(part), false, out, sizeof(out));

    // 重置
    d->reset(d);

    // 发送完整命令
    const char* cmd = "A002 SELECT INBOX\r\n";
    size_t n = d->decode(d, (const uint8_t*)cmd, strlen(cmd), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// ============================================================
// IMAP 附件提取测试
// ============================================================

// 辅助：通过 FETCH 字面量发送邮件内容
static ImapDecoderData* imap_send_fetch_literal(Decoder* d, const char* mail_body) {
    // 构造 "* 1 FETCH (BODY[] {NNN}\r\n" + mail_body + ")\r\n"
    size_t mail_len = strlen(mail_body);
    char header[256];
    snprintf(header, sizeof(header), "* 1 FETCH (BODY[] {%zu}\r\n", mail_len);

    uint8_t out[4096] = {0};
    // 发送 FETCH 响应头（包含字面量标记）
    d->decode(d, (const uint8_t*)header, strlen(header), false, out, sizeof(out));
    // 发送邮件体（字面量数据）
    d->decode(d, (const uint8_t*)mail_body, mail_len, false, out, sizeof(out));
    // 发送字面量后的闭合行
    const char* closing = ")\r\n";
    d->decode(d, (const uint8_t*)closing, strlen(closing), false, out, sizeof(out));

    return (ImapDecoderData*)d->private_data;
}

TEST(ImapDecoderTest, Base64Decode) {
    Decoder* d = imap_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // "Hello World" Base64 = "SGVsbG8gV29ybGQ="
    const char* mail =
        "Content-Type: application/octet-stream; name=\"test.bin\"\r\n"
        "Content-Disposition: attachment; filename=\"test.bin\"\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "SGVsbG8gV29ybGQ=\r\n";

    ImapDecoderData* data = imap_send_fetch_literal(d, mail);
    EXPECT_EQ(data->fetch_count, 1u);

    decoder_destroy(d);
}

TEST(ImapDecoderTest, QPDecode) {
    Decoder* d = imap_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    const char* mail =
        "Content-Type: text/plain; name=\"hello.txt\"\r\n"
        "Content-Disposition: attachment; filename=\"hello.txt\"\r\n"
        "Content-Transfer-Encoding: quoted-printable\r\n"
        "\r\n"
        "=48=65=6C=6C=6F\r\n";

    ImapDecoderData* data = imap_send_fetch_literal(d, mail);
    EXPECT_EQ(data->fetch_count, 1u);

    decoder_destroy(d);
}

TEST(ImapDecoderTest, FetchBase64Attachment) {
    Decoder* d = imap_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // multipart 邮件，带 Base64 PNG 附件
    const char* mail =
        "From: sender@example.com\r\n"
        "To: recipient@example.com\r\n"
        "Subject: Test with attachment\r\n"
        "MIME-Version: 1.0\r\n"
        "Content-Type: multipart/mixed; boundary=\"IMAPBOUND\"\r\n"
        "\r\n"
        "--IMAPBOUND\r\n"
        "Content-Type: text/plain\r\n"
        "\r\n"
        "This is the body.\r\n"
        "--IMAPBOUND\r\n"
        "Content-Type: image/png; name=\"test.png\"\r\n"
        "Content-Disposition: attachment; filename=\"test.png\"\r\n"
        "Content-Transfer-Encoding: base64\r\n"
        "\r\n"
        "iVBORw0KGgo=\r\n"
        "--IMAPBOUND--\r\n";

    ImapDecoderData* data = imap_send_fetch_literal(d, mail);
    EXPECT_EQ(data->fetch_count, 1u);

    decoder_destroy(d);
}

TEST(ImapDecoderTest, FetchQPAttachment) {
    Decoder* d = imap_decoder_create();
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
        "--QPBOUND--\r\n";

    ImapDecoderData* data = imap_send_fetch_literal(d, mail);
    EXPECT_EQ(data->fetch_count, 1u);

    decoder_destroy(d);
}

TEST(ImapDecoderTest, FetchMultipleAttachments) {
    Decoder* d = imap_decoder_create();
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
        "--MULTI--\r\n";

    ImapDecoderData* data = imap_send_fetch_literal(d, mail);
    EXPECT_EQ(data->fetch_count, 1u);

    decoder_destroy(d);
}
