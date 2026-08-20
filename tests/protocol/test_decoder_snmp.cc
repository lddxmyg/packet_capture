#include <gtest/gtest.h>
extern "C" {
#include "decoders/protocol/decoder_snmp.h"
#include "decoder.h"
}

// 基础测试：创建和销毁
TEST(SnmpDecoderTest, CreateAndDestroy) {
    Decoder* d = snmp_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "snmp");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

// 测试：SNMPv1 GetRequest (sysDescr.0)
TEST(SnmpDecoderTest, SimpleGetRequest) {
    Decoder* d = snmp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // SNMPv1 GetRequest: community="public", OID=1.3.6.1.2.1.1.1.0 (sysDescr.0)
    // SEQUENCE { INTEGER(version=0), OCTET_STRING("public"),
    //   GetRequest-PDU { INTEGER(request-id=1), INTEGER(error-status=0),
    //     INTEGER(error-index=0), SEQUENCE { SEQUENCE { OID(1.3.6.1.2.1.1.1.0), NULL } } } }
    const uint8_t get_request[] = {
        0x30, 0x29,              // SEQUENCE, length 41
        0x02, 0x01, 0x00,       // INTEGER: version = 0 (SNMPv1)
        0x04, 0x06, 0x70, 0x75, 0x62, 0x6C, 0x69, 0x63,  // OCTET STRING: "public"
        0xA0, 0x1C,              // GetRequest-PDU, length 28
        0x02, 0x04, 0x00, 0x00, 0x00, 0x01,  // INTEGER: request-id = 1
        0x02, 0x01, 0x00,       // INTEGER: error-status = 0
        0x02, 0x01, 0x00,       // INTEGER: error-index = 0
        0x30, 0x0E,              // SEQUENCE (varbind list)
        0x30, 0x0C,              // SEQUENCE (varbind)
        0x06, 0x08, 0x2B, 0x06, 0x01, 0x02, 0x01, 0x01, 0x01, 0x00,  // OID: 1.3.6.1.2.1.1.1.0
        0x05, 0x00               // NULL
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, get_request, sizeof(get_request), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：SNMPv1 GetResponse (sysDescr值)
TEST(SnmpDecoderTest, GetResponse) {
    Decoder* d = snmp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // SNMPv1 GetResponse: community="public", sysDescr.0 = "Linux Server"
    const uint8_t get_response[] = {
        0x30, 0x37,              // SEQUENCE, length 55
        0x02, 0x01, 0x00,       // INTEGER: version = 0 (SNMPv1)
        0x04, 0x06, 0x70, 0x75, 0x62, 0x6C, 0x69, 0x63,  // OCTET STRING: "public"
        0xA2, 0x2A,              // GetResponse-PDU, length 42
        0x02, 0x04, 0x00, 0x00, 0x00, 0x01,  // INTEGER: request-id = 1
        0x02, 0x01, 0x00,       // INTEGER: error-status = 0
        0x02, 0x01, 0x00,       // INTEGER: error-index = 0
        0x30, 0x1C,              // SEQUENCE (varbind list)
        0x30, 0x1A,              // SEQUENCE (varbind)
        0x06, 0x08, 0x2B, 0x06, 0x01, 0x02, 0x01, 0x01, 0x01, 0x00,  // OID: 1.3.6.1.2.1.1.1.0
        0x04, 0x0E, 0x4C, 0x69, 0x6E, 0x75, 0x78, 0x20,  // OCTET STRING: "Linux Server"
        0x53, 0x65, 0x72, 0x76, 0x65, 0x72
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, get_response, sizeof(get_response), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：SNMPv1 SetRequest
TEST(SnmpDecoderTest, SetRequest) {
    Decoder* d = snmp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // SNMPv1 SetRequest: community="private", sysName.0 = "NewName"
    const uint8_t set_request[] = {
        0x30, 0x31,              // SEQUENCE, length 49
        0x02, 0x01, 0x00,       // INTEGER: version = 0 (SNMPv1)
        0x04, 0x07, 0x70, 0x72, 0x69, 0x76, 0x61, 0x74, 0x65,  // OCTET STRING: "private"
        0xA3, 0x23,              // SetRequest-PDU, length 35
        0x02, 0x04, 0x00, 0x00, 0x00, 0x02,  // INTEGER: request-id = 2
        0x02, 0x01, 0x00,       // INTEGER: error-status = 0
        0x02, 0x01, 0x00,       // INTEGER: error-index = 0
        0x30, 0x15,              // SEQUENCE (varbind list)
        0x30, 0x13,              // SEQUENCE (varbind)
        0x06, 0x08, 0x2B, 0x06, 0x01, 0x02, 0x01, 0x01, 0x05, 0x00,  // OID: 1.3.6.1.2.1.1.5.0
        0x04, 0x07, 0x4E, 0x65, 0x77, 0x4E, 0x61, 0x6D, 0x65  // OCTET STRING: "NewName"
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, set_request, sizeof(set_request), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：SNMPv2c GetBulkRequest
TEST(SnmpDecoderTest, SNMPv2cGetBulk) {
    Decoder* d = snmp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // SNMPv2c GetBulkRequest: community="public", OID=1.3.6.1.2.1.2.2.1.1.0 (ifIndex)
    const uint8_t getbulk[] = {
        0x30, 0x2B,              // SEQUENCE, length 43
        0x02, 0x01, 0x01,       // INTEGER: version = 1 (SNMPv2c)
        0x04, 0x06, 0x70, 0x75, 0x62, 0x6C, 0x69, 0x63,  // OCTET STRING: "public"
        0xA5, 0x1E,              // GetBulkRequest-PDU, length 30
        0x02, 0x04, 0x00, 0x00, 0x00, 0x03,  // INTEGER: request-id = 3
        0x02, 0x01, 0x00,       // INTEGER: non-repeaters = 0
        0x02, 0x01, 0x0A,       // INTEGER: max-repetitions = 10
        0x30, 0x10,              // SEQUENCE (varbind list)
        0x30, 0x0E,              // SEQUENCE (varbind)
        0x06, 0x0A, 0x2B, 0x06, 0x01, 0x02, 0x01, 0x02, 0x02, 0x01, 0x01, 0x00,  // OID: 1.3.6.1.2.1.2.2.1.1.0
        0x05, 0x00               // NULL
    };

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, getbulk, sizeof(getbulk), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：流式解析
TEST(SnmpDecoderTest, StreamingParse) {
    Decoder* d = snmp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 使用SimpleGetRequest的数据，分两段发送
    const uint8_t snmp_msg[] = {
        0x30, 0x29,
        0x02, 0x01, 0x00,
        0x04, 0x06, 0x70, 0x75, 0x62, 0x6C, 0x69, 0x63,
        0xA0, 0x1C,
        0x02, 0x04, 0x00, 0x00, 0x00, 0x01,
        0x02, 0x01, 0x00,
        0x02, 0x01, 0x00,
        0x30, 0x0E,
        0x30, 0x0C,
        0x06, 0x08, 0x2B, 0x06, 0x01, 0x02, 0x01, 0x01, 0x01, 0x00,
        0x05, 0x00
    };

    uint8_t out[2048] = {0};

    // 分段发送：前12字节
    size_t n1 = d->decode(d, snmp_msg, 12, false, out, sizeof(out));
    EXPECT_EQ(n1, 0u);

    // 发送剩余部分
    size_t n2 = d->decode(d, snmp_msg + 12, sizeof(snmp_msg) - 12, true, out, sizeof(out));
    EXPECT_EQ(n2, 0u);

    decoder_destroy(d);
}

// 测试：重置功能
TEST(SnmpDecoderTest, ResetDecoder) {
    Decoder* d = snmp_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 发送部分数据
    const uint8_t part[] = {0x30, 0x29, 0x02, 0x01};
    uint8_t out[2048] = {0};
    d->decode(d, part, sizeof(part), false, out, sizeof(out));

    // 重置
    d->reset(d);

    // 发送完整消息
    const uint8_t snmp_msg[] = {
        0x30, 0x29,
        0x02, 0x01, 0x00,
        0x04, 0x06, 0x70, 0x75, 0x62, 0x6C, 0x69, 0x63,
        0xA0, 0x1C,
        0x02, 0x04, 0x00, 0x00, 0x00, 0x01,
        0x02, 0x01, 0x00,
        0x02, 0x01, 0x00,
        0x30, 0x0E,
        0x30, 0x0C,
        0x06, 0x08, 0x2B, 0x06, 0x01, 0x02, 0x01, 0x01, 0x01, 0x00,
        0x05, 0x00
    };
    size_t n = d->decode(d, snmp_msg, sizeof(snmp_msg), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}
