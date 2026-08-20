#include <gtest/gtest.h>
extern "C" {
#include "decoders/protocol/decoder_rdp.h"
#include "decoder.h"
}

// 基础测试：创建和销毁
TEST(RdpDecoderTest, CreateAndDestroy) {
    Decoder* d = rdp_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "rdp");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

// 构造TPKT + X.224 Connection Request
// TPKT: version(3) + reserved(0) + length_be16
// X.224 CR: length + 0xE0 + dst_ref(2) + src_ref(2) + class(1)
static void build_x224_cr(uint8_t* buf, size_t* out_len,
                           uint32_t neg_protocols) {
    // X.224 CR 固定部分: 6字节 (length=6, type=0xE0, dst=0, src=0, class=0)
    // + RDP Negotiation Request: 8字节
    uint8_t x224_payload[] = {
        0x06 + 8,    // X.224 header length (不含自身)
        0xE0,        // Connection Request
        0x00, 0x00,  // dst_ref
        0x00, 0x01,  // src_ref
        0x00,        // class & option
        // RDP Negotiation Request
        0x01,        // type = RDP_NEG_REQ
        0x00,        // flags
        0x08, 0x00,  // length = 8 (LE)
        (uint8_t)(neg_protocols & 0xFF),
        (uint8_t)((neg_protocols >> 8) & 0xFF),
        (uint8_t)((neg_protocols >> 16) & 0xFF),
        (uint8_t)((neg_protocols >> 24) & 0xFF),
    };

    uint16_t tpkt_len = TPKT_HEADER_LEN + sizeof(x224_payload);
    buf[0] = TPKT_VERSION;
    buf[1] = 0;
    buf[2] = (uint8_t)(tpkt_len >> 8);
    buf[3] = (uint8_t)(tpkt_len & 0xFF);
    memcpy(buf + 4, x224_payload, sizeof(x224_payload));
    *out_len = tpkt_len;
}

// 构造TPKT + X.224 Connection Confirm
static void build_x224_cc(uint8_t* buf, size_t* out_len,
                           uint32_t neg_protocols) {
    uint8_t x224_payload[] = {
        0x06 + 8,    // X.224 header length
        0xD0,        // Connection Confirm
        0x00, 0x00,  // dst_ref
        0x00, 0x01,  // src_ref
        0x00,        // class & option
        // RDP Negotiation Response
        0x02,        // type = RDP_NEG_RSP
        0x00,        // flags
        0x08, 0x00,  // length = 8 (LE)
        (uint8_t)(neg_protocols & 0xFF),
        (uint8_t)((neg_protocols >> 8) & 0xFF),
        (uint8_t)((neg_protocols >> 16) & 0xFF),
        (uint8_t)((neg_protocols >> 24) & 0xFF),
    };

    uint16_t tpkt_len = TPKT_HEADER_LEN + sizeof(x224_payload);
    buf[0] = TPKT_VERSION;
    buf[1] = 0;
    buf[2] = (uint8_t)(tpkt_len >> 8);
    buf[3] = (uint8_t)(tpkt_len & 0xFF);
    memcpy(buf + 4, x224_payload, sizeof(x224_payload));
    *out_len = tpkt_len;
}

// 构造TPKT + X.224 DT + MCS Connect-Initial (BER 0x7F 0x65)
static void build_mcs_connect_initial(uint8_t* buf, size_t* out_len) {
    // X.224 DT header: length(1)=2, type(1)=0xF0, EOT(1)=0x80
    // MCS Connect-Initial: 0x7F 0x65 + BER length + dummy data
    uint8_t payload[] = {
        0x02, 0xF0, 0x80,           // X.224 DT
        0x7F, 0x65,                  // MCS Connect-Initial tag
        0x05,                        // BER length (short form)
        0x01, 0x02, 0x03, 0x04, 0x05 // dummy GCC data
    };

    uint16_t tpkt_len = TPKT_HEADER_LEN + sizeof(payload);
    buf[0] = TPKT_VERSION;
    buf[1] = 0;
    buf[2] = (uint8_t)(tpkt_len >> 8);
    buf[3] = (uint8_t)(tpkt_len & 0xFF);
    memcpy(buf + 4, payload, sizeof(payload));
    *out_len = tpkt_len;
}

// 构造TPKT + X.224 DT + MCS Connect-Response (BER 0x7F 0x66)
static void build_mcs_connect_response(uint8_t* buf, size_t* out_len) {
    uint8_t payload[] = {
        0x02, 0xF0, 0x80,           // X.224 DT
        0x7F, 0x66,                  // MCS Connect-Response tag
        0x05,                        // BER length
        0x01, 0x02, 0x03, 0x04, 0x05
    };

    uint16_t tpkt_len = TPKT_HEADER_LEN + sizeof(payload);
    buf[0] = TPKT_VERSION;
    buf[1] = 0;
    buf[2] = (uint8_t)(tpkt_len >> 8);
    buf[3] = (uint8_t)(tpkt_len & 0xFF);
    memcpy(buf + 4, payload, sizeof(payload));
    *out_len = tpkt_len;
}

// 测试：X.224 Connection Request 解析
TEST(RdpDecoderTest, X224ConnectionRequest) {
    Decoder* d = rdp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t buf[256];
    size_t len;
    build_x224_cr(buf, &len, RDP_PROTOCOL_HYBRID);

    uint8_t out[4096] = {0};
    d->decode(d, buf, len, true, out, sizeof(out));

    // 验证事务ID递增
    uint32_t txn_id = 0;
    EXPECT_TRUE(rdp_get_transaction_id(d, &txn_id));
    EXPECT_EQ(txn_id, 1u);

    decoder_destroy(d);
}

// 测试：X.224 Connection Confirm 解析
TEST(RdpDecoderTest, X224ConnectionConfirm) {
    Decoder* d = rdp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t buf[256];
    size_t len;
    build_x224_cc(buf, &len, RDP_PROTOCOL_SSL);

    uint8_t out[4096] = {0};
    d->decode(d, buf, len, true, out, sizeof(out));

    uint32_t txn_id = 0;
    EXPECT_TRUE(rdp_get_transaction_id(d, &txn_id));
    EXPECT_EQ(txn_id, 1u);

    decoder_destroy(d);
}

// 测试：MCS Connect-Initial
TEST(RdpDecoderTest, MCSConnectInitial) {
    Decoder* d = rdp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t buf[256];
    size_t len;
    build_mcs_connect_initial(buf, &len);

    uint8_t out[4096] = {0};
    d->decode(d, buf, len, true, out, sizeof(out));

    uint32_t txn_id = 0;
    EXPECT_TRUE(rdp_get_transaction_id(d, &txn_id));
    EXPECT_EQ(txn_id, 1u);

    decoder_destroy(d);
}

// 测试：MCS Connect-Response
TEST(RdpDecoderTest, MCSConnectResponse) {
    Decoder* d = rdp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t buf[256];
    size_t len;
    build_mcs_connect_response(buf, &len);

    uint8_t out[4096] = {0};
    d->decode(d, buf, len, true, out, sizeof(out));

    uint32_t txn_id = 0;
    EXPECT_TRUE(rdp_get_transaction_id(d, &txn_id));
    EXPECT_EQ(txn_id, 1u);

    decoder_destroy(d);
}

// 测试：完整RDP握手序列 (CR + CC + MCS CI + MCS CR)
TEST(RdpDecoderTest, FullHandshakeSequence) {
    Decoder* d = rdp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t buf[256];
    size_t len;
    uint8_t out[4096] = {0};

    // 1. X.224 Connection Request
    build_x224_cr(buf, &len, RDP_PROTOCOL_HYBRID);
    d->decode(d, buf, len, false, out, sizeof(out));

    // 2. X.224 Connection Confirm
    build_x224_cc(buf, &len, RDP_PROTOCOL_SSL);
    d->decode(d, buf, len, false, out, sizeof(out));

    // 3. MCS Connect-Initial
    build_mcs_connect_initial(buf, &len);
    d->decode(d, buf, len, false, out, sizeof(out));

    // 4. MCS Connect-Response
    build_mcs_connect_response(buf, &len);
    d->decode(d, buf, len, false, out, sizeof(out));

    // 应该有4个事务
    uint32_t txn_id = 0;
    EXPECT_TRUE(rdp_get_transaction_id(d, &txn_id));
    EXPECT_EQ(txn_id, 4u);

    decoder_destroy(d);
}

// 测试：无效TPKT版本
TEST(RdpDecoderTest, InvalidTpktVersion) {
    Decoder* d = rdp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 版本号不是3，也不是Fast-Path
    uint8_t bad_tpkt[] = {0x05, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x00};

    uint8_t out[4096] = {0};
    d->decode(d, bad_tpkt, sizeof(bad_tpkt), true, out, sizeof(out));

    // 应该进入错误状态
    uint32_t txn_id = 0;
    EXPECT_FALSE(rdp_get_transaction_id(d, &txn_id));

    decoder_destroy(d);
}

// 测试：重置功能
TEST(RdpDecoderTest, ResetDecoder) {
    Decoder* d = rdp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t buf[256];
    size_t len;
    uint8_t out[4096] = {0};

    // 发送一个CR
    build_x224_cr(buf, &len, RDP_PROTOCOL_RDP);
    d->decode(d, buf, len, false, out, sizeof(out));

    // 重置
    d->reset(d);

    // 重新发送
    build_x224_cc(buf, &len, RDP_PROTOCOL_RDP);
    d->decode(d, buf, len, true, out, sizeof(out));

    decoder_destroy(d);
}

// 测试：X.224 Disconnect Request
TEST(RdpDecoderTest, X224DisconnectRequest) {
    Decoder* d = rdp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // TPKT + X.224 DR
    uint8_t dr_payload[] = {
        0x06,        // X.224 header length
        0x80,        // Disconnect Request
        0x00, 0x00,  // dst_ref
        0x00, 0x01,  // src_ref
        0x00,        // reason
    };
    uint16_t tpkt_len = TPKT_HEADER_LEN + sizeof(dr_payload);
    uint8_t buf[32];
    buf[0] = TPKT_VERSION;
    buf[1] = 0;
    buf[2] = (uint8_t)(tpkt_len >> 8);
    buf[3] = (uint8_t)(tpkt_len & 0xFF);
    memcpy(buf + 4, dr_payload, sizeof(dr_payload));

    uint8_t out[4096] = {0};
    d->decode(d, buf, tpkt_len, true, out, sizeof(out));

    uint32_t txn_id = 0;
    EXPECT_TRUE(rdp_get_transaction_id(d, &txn_id));
    EXPECT_EQ(txn_id, 1u);

    decoder_destroy(d);
}

// 测试：流式解析 (分段发送TPKT)
TEST(RdpDecoderTest, StreamingParse) {
    Decoder* d = rdp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t buf[256];
    size_t len;
    build_x224_cr(buf, &len, RDP_PROTOCOL_SSL);

    uint8_t out[4096] = {0};

    // 先发送TPKT头部
    d->decode(d, buf, 2, false, out, sizeof(out));
    // 再发送剩余
    d->decode(d, buf + 2, len - 2, true, out, sizeof(out));

    uint32_t txn_id = 0;
    EXPECT_TRUE(rdp_get_transaction_id(d, &txn_id));
    EXPECT_EQ(txn_id, 1u);

    decoder_destroy(d);
}

// 测试：协议名称
TEST(RdpDecoderTest, ProtocolName) {
    Decoder* d = rdp_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "rdp");
    decoder_destroy(d);
}
