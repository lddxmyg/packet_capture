#include <gtest/gtest.h>
extern "C" {
#include "session_manager.h"
#include "protocol_session.h"
#include "protocol_stream.h"
#include "decoders/protocol/decoder_dns.h"
#include "decoder.h"
}

// ============================================================
// 测试辅助: 事务完成计数器
// ============================================================
struct TxnCounter {
    int matched;
    int timeout;
    uint32_t last_txn_id;
};

static void txn_complete_callback(ProtocolTransaction* txn, void* user_data) {
    TxnCounter* counter = (TxnCounter*)user_data;
    if (txn->state == TXN_STATE_MATCHED) {
        counter->matched++;
        counter->last_txn_id = txn->transaction_id;
    } else if (txn->state == TXN_STATE_TIMEOUT) {
        counter->timeout++;
    }
}

// ============================================================
// 测试辅助: 构建DNS数据包
// ============================================================

// 构建DNS查询包 (www.example.com A记录)
static void build_dns_query(uint16_t txid, uint8_t* buf, size_t* len) {
    uint8_t query[] = {
        (uint8_t)(txid >> 8), (uint8_t)(txid & 0xFF),  // Transaction ID
        0x01, 0x00,  // Flags: 标准查询
        0x00, 0x01,  // Questions: 1
        0x00, 0x00,  // Answer RRs: 0
        0x00, 0x00,  // Authority RRs: 0
        0x00, 0x00,  // Additional RRs: 0
        // Question: www.example.com
        0x03, 'w', 'w', 'w',
        0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e',
        0x03, 'c', 'o', 'm',
        0x00,        // End of name
        0x00, 0x01,  // Type: A
        0x00, 0x01   // Class: IN
    };
    memcpy(buf, query, sizeof(query));
    *len = sizeof(query);
}

// 构建DNS响应包 (www.example.com -> 93.184.216.34)
static void build_dns_response(uint16_t txid, uint8_t* buf, size_t* len) {
    uint8_t response[] = {
        (uint8_t)(txid >> 8), (uint8_t)(txid & 0xFF),  // Transaction ID
        0x81, 0x80,  // Flags: 标准响应, 无错误
        0x00, 0x01,  // Questions: 1
        0x00, 0x01,  // Answer RRs: 1
        0x00, 0x00,  // Authority RRs: 0
        0x00, 0x00,  // Additional RRs: 0
        // Question
        0x03, 'w', 'w', 'w',
        0x07, 'e', 'x', 'a', 'm', 'p', 'l', 'e',
        0x03, 'c', 'o', 'm',
        0x00,
        0x00, 0x01,  // Type: A
        0x00, 0x01,  // Class: IN
        // Answer
        0xC0, 0x0C,  // Name: 压缩指针
        0x00, 0x01,  // Type: A
        0x00, 0x01,  // Class: IN
        0x00, 0x00, 0x0E, 0x10,  // TTL: 3600
        0x00, 0x04,  // Data length: 4
        0x5D, 0xB8, 0xD8, 0x22   // IP: 93.184.216.34
    };
    memcpy(buf, response, sizeof(response));
    *len = sizeof(response);
}

// ============================================================
// SessionKey 测试
// ============================================================
TEST(SessionKeyTest, NormalizationSymmetric) {
    SessionKey k1 = session_key_build(0x0A000001, 0x0A000002, 1234, 53, 17);
    SessionKey k2 = session_key_build(0x0A000002, 0x0A000001, 53, 1234, 17);
    EXPECT_TRUE(session_key_equal(&k1, &k2));
    EXPECT_EQ(session_key_hash(&k1), session_key_hash(&k2));
}

TEST(SessionKeyTest, DifferentSessionsNotEqual) {
    SessionKey k1 = session_key_build(0x0A000001, 0x0A000002, 1234, 53, 17);
    SessionKey k2 = session_key_build(0x0A000001, 0x0A000003, 1234, 53, 17);
    EXPECT_FALSE(session_key_equal(&k1, &k2));
}

// ============================================================
// ProtocolStream 测试
// ============================================================
TEST(ProtocolStreamTest, CreateAndDestroy) {
    ProtocolStream* stream = protocol_stream_create("dns", dns_decoder_create);
    ASSERT_NE(stream, nullptr);
    EXPECT_STREQ(stream->protocol_name, "dns");
    EXPECT_NE(stream->decoders[0], nullptr);
    EXPECT_NE(stream->decoders[1], nullptr);
    protocol_stream_destroy(stream);
}

TEST(ProtocolStreamTest, DnsTransactionMatching) {
    ProtocolStream* stream = protocol_stream_create("dns", dns_decoder_create);
    ASSERT_NE(stream, nullptr);

    TxnCounter counter = {0, 0, 0};
    dns_stream_setup(stream, txn_complete_callback, &counter);

    // 发送DNS查询
    uint8_t buf[512];
    size_t len;
    build_dns_query(0x1234, buf, &len);
    protocol_stream_feed(stream, STREAM_DIR_REQUEST, buf, len, true);

    EXPECT_EQ(protocol_stream_pending_count(stream), 1u);
    EXPECT_EQ(counter.matched, 0);

    // 发送DNS响应 (匹配txid)
    build_dns_response(0x1234, buf, &len);
    protocol_stream_feed(stream, STREAM_DIR_RESPONSE, buf, len, true);

    EXPECT_EQ(counter.matched, 1);
    EXPECT_EQ(counter.last_txn_id, 0x1234u);

    protocol_stream_destroy(stream);
}

// ============================================================
// ProtocolSession 测试
// ============================================================
TEST(ProtocolSessionTest, CreateAndDirection) {
    SessionKey key = session_key_build(0x0A000001, 0x0A000002, 1234, 53, 17);
    ProtocolSession* session = protocol_session_create(&key, 0x0A000001, 1234);
    ASSERT_NE(session, nullptr);

    // 发起方 → REQUEST
    EXPECT_EQ(protocol_session_get_direction(session, 0x0A000001, 1234),
              STREAM_DIR_REQUEST);
    // 对端 → RESPONSE
    EXPECT_EQ(protocol_session_get_direction(session, 0x0A000002, 53),
              STREAM_DIR_RESPONSE);

    protocol_session_destroy(session);
}

TEST(ProtocolSessionTest, GetStreamCreatesOnce) {
    SessionKey key = session_key_build(0x0A000001, 0x0A000002, 1234, 53, 17);
    ProtocolSession* session = protocol_session_create(&key, 0x0A000001, 1234);
    ASSERT_NE(session, nullptr);

    ProtocolStream* s1 = protocol_session_get_stream(session, "dns",
                                                      dns_decoder_create);
    ProtocolStream* s2 = protocol_session_get_stream(session, "dns",
                                                      dns_decoder_create);
    EXPECT_EQ(s1, s2);  // 同一个流

    protocol_session_destroy(session);
}

// ============================================================
// SessionManager 集成测试: DNS双向关联
// ============================================================
TEST(SessionManagerTest, DnsBidirectionalCorrelation) {
    SessionManager* mgr = session_manager_create();
    ASSERT_NE(mgr, nullptr);

    TxnCounter counter = {0, 0, 0};

    // 注册DNS协议
    EXPECT_TRUE(session_manager_register_protocol(
        mgr, "dns", dns_decoder_create,
        dns_get_transaction_id, txn_complete_callback, &counter));

    // 构建DNS查询包
    uint8_t buf[512];
    size_t len;
    build_dns_query(0xABCD, buf, &len);

    PacketInfo query_pkt = {};
    query_pkt.src_ip = 0x0A000001;   // 10.0.0.1
    query_pkt.dst_ip = 0x0A000002;   // 10.0.0.2
    query_pkt.src_port = 12345;
    query_pkt.dst_port = 53;
    query_pkt.transport_protocol = 17; // UDP
    query_pkt.app_protocol = "dns";
    query_pkt.payload = buf;
    query_pkt.payload_length = len;
    query_pkt.is_final = true;

    EXPECT_TRUE(session_manager_process_packet(mgr, &query_pkt));
    EXPECT_EQ(session_manager_session_count(mgr), 1u);
    EXPECT_EQ(counter.matched, 0);

    // 构建DNS响应包 (方向反转)
    build_dns_response(0xABCD, buf, &len);

    PacketInfo resp_pkt = {};
    resp_pkt.src_ip = 0x0A000002;    // 响应来自服务器
    resp_pkt.dst_ip = 0x0A000001;
    resp_pkt.src_port = 53;
    resp_pkt.dst_port = 12345;
    resp_pkt.transport_protocol = 17;
    resp_pkt.app_protocol = "dns";
    resp_pkt.payload = buf;
    resp_pkt.payload_length = len;
    resp_pkt.is_final = true;

    EXPECT_TRUE(session_manager_process_packet(mgr, &resp_pkt));
    EXPECT_EQ(session_manager_session_count(mgr), 1u); // 同一会话
    EXPECT_EQ(counter.matched, 1);
    EXPECT_EQ(counter.last_txn_id, 0xABCDu);

    session_manager_destroy(mgr);
}

// ============================================================
// 多会话隔离测试
// ============================================================
TEST(SessionManagerTest, MultiSessionIsolation) {
    SessionManager* mgr = session_manager_create();
    ASSERT_NE(mgr, nullptr);

    TxnCounter counter = {0, 0, 0};
    EXPECT_TRUE(session_manager_register_protocol(
        mgr, "dns", dns_decoder_create,
        dns_get_transaction_id, txn_complete_callback, &counter));

    uint8_t buf[512];
    size_t len;

    // 会话1: 10.0.0.1:1111 → 10.0.0.2:53, txid=0x0001
    build_dns_query(0x0001, buf, &len);
    PacketInfo pkt1 = {};
    pkt1.src_ip = 0x0A000001; pkt1.dst_ip = 0x0A000002;
    pkt1.src_port = 1111; pkt1.dst_port = 53;
    pkt1.transport_protocol = 17; pkt1.app_protocol = "dns";
    pkt1.payload = buf; pkt1.payload_length = len; pkt1.is_final = true;
    EXPECT_TRUE(session_manager_process_packet(mgr, &pkt1));

    // 会话2: 10.0.0.3:2222 → 10.0.0.4:53, txid=0x0002
    build_dns_query(0x0002, buf, &len);
    PacketInfo pkt2 = {};
    pkt2.src_ip = 0x0A000003; pkt2.dst_ip = 0x0A000004;
    pkt2.src_port = 2222; pkt2.dst_port = 53;
    pkt2.transport_protocol = 17; pkt2.app_protocol = "dns";
    pkt2.payload = buf; pkt2.payload_length = len; pkt2.is_final = true;
    EXPECT_TRUE(session_manager_process_packet(mgr, &pkt2));

    EXPECT_EQ(session_manager_session_count(mgr), 2u);

    // 会话2的响应
    build_dns_response(0x0002, buf, &len);
    PacketInfo resp2 = {};
    resp2.src_ip = 0x0A000004; resp2.dst_ip = 0x0A000003;
    resp2.src_port = 53; resp2.dst_port = 2222;
    resp2.transport_protocol = 17; resp2.app_protocol = "dns";
    resp2.payload = buf; resp2.payload_length = len; resp2.is_final = true;
    EXPECT_TRUE(session_manager_process_packet(mgr, &resp2));

    EXPECT_EQ(counter.matched, 1);
    EXPECT_EQ(counter.last_txn_id, 0x0002u);

    // 会话1的响应
    build_dns_response(0x0001, buf, &len);
    PacketInfo resp1 = {};
    resp1.src_ip = 0x0A000002; resp1.dst_ip = 0x0A000001;
    resp1.src_port = 53; resp1.dst_port = 1111;
    resp1.transport_protocol = 17; resp1.app_protocol = "dns";
    resp1.payload = buf; resp1.payload_length = len; resp1.is_final = true;
    EXPECT_TRUE(session_manager_process_packet(mgr, &resp1));

    EXPECT_EQ(counter.matched, 2);
    EXPECT_EQ(counter.last_txn_id, 0x0001u);

    session_manager_destroy(mgr);
}

// ============================================================
// 会话清理测试
// ============================================================
TEST(SessionManagerTest, SessionCleanup) {
    SessionManager* mgr = session_manager_create();
    ASSERT_NE(mgr, nullptr);

    EXPECT_TRUE(session_manager_register_protocol(
        mgr, "dns", dns_decoder_create, NULL, NULL, NULL));

    uint8_t buf[512];
    size_t len;
    build_dns_query(0x0001, buf, &len);

    PacketInfo pkt = {};
    pkt.src_ip = 0x0A000001; pkt.dst_ip = 0x0A000002;
    pkt.src_port = 1111; pkt.dst_port = 53;
    pkt.transport_protocol = 17; pkt.app_protocol = "dns";
    pkt.payload = buf; pkt.payload_length = len; pkt.is_final = true;
    EXPECT_TRUE(session_manager_process_packet(mgr, &pkt));
    EXPECT_EQ(session_manager_session_count(mgr), 1u);

    // 设置极短超时并清理
    session_manager_set_timeout(mgr, 0);
    size_t cleaned = session_manager_cleanup(mgr);
    EXPECT_EQ(cleaned, 1u);
    EXPECT_EQ(session_manager_session_count(mgr), 0u);

    session_manager_destroy(mgr);
}

// ============================================================
// TCP 连接状态测试 (FIN -> CLOSING, RST/双向FIN -> CLOSED)
// ============================================================
static PacketInfo make_tcp_packet(uint32_t sip, uint16_t sport,
                                  uint32_t dip, uint16_t dport,
                                  uint8_t flags,
                                  const uint8_t* payload, size_t len) {
    PacketInfo pkt = {};
    pkt.src_ip = sip;
    pkt.dst_ip = dip;
    pkt.src_port = sport;
    pkt.dst_port = dport;
    pkt.transport_protocol = 6;   // TCP
    pkt.tcp_flags = flags;
    pkt.app_protocol = "dns";
    pkt.payload = payload;
    pkt.payload_length = len;
    pkt.is_final = true;
    return pkt;
}

TEST(SessionManagerTest, TcpFinSetsClosingThenClosed) {
    SessionManager* mgr = session_manager_create();
    ASSERT_NE(mgr, nullptr);
    EXPECT_TRUE(session_manager_register_protocol(
        mgr, "dns", dns_decoder_create, NULL, NULL, NULL));

    uint8_t buf[512];
    size_t len;
    build_dns_query(0x1234, buf, &len);

    // 带载荷的 TCP 数据包创建会话 (ACK)
    PacketInfo pkt = make_tcp_packet(0x0A000001, 12345, 0x0A000002, 53,
                                     0x10, buf, len);
    EXPECT_TRUE(session_manager_process_packet(mgr, &pkt));
    EXPECT_EQ(session_manager_session_count(mgr), 1u);

    SessionKey key = session_key_build(0x0A000001, 0x0A000002, 12345, 53, 6);

    // 首个 FIN -> CLOSING (会话保留, SHM 可见)
    PacketInfo fin = make_tcp_packet(0x0A000001, 12345, 0x0A000002, 53,
                                     0x11, nullptr, 0); // FIN|ACK
    EXPECT_TRUE(session_manager_process_packet(mgr, &fin));
    EXPECT_EQ(session_manager_session_count(mgr), 1u);
    ProtocolSession* s = session_manager_find_session(mgr, &key);
    ASSERT_NE(s, nullptr);
    EXPECT_EQ(s->state, SESSION_STATE_CLOSING);

    // 第二个 FIN (另一方向) -> CLOSED
    PacketInfo fin2 = make_tcp_packet(0x0A000002, 53, 0x0A000001, 12345,
                                     0x11, nullptr, 0); // FIN|ACK
    EXPECT_TRUE(session_manager_process_packet(mgr, &fin2));
    EXPECT_EQ(session_manager_session_count(mgr), 1u);
    s = session_manager_find_session(mgr, &key);
    ASSERT_NE(s, nullptr);
    EXPECT_EQ(s->state, SESSION_STATE_CLOSED);

    // cleanup 回收 CLOSED 会话
    size_t cleaned = session_manager_cleanup(mgr);
    EXPECT_EQ(cleaned, 1u);
    EXPECT_EQ(session_manager_session_count(mgr), 0u);

    session_manager_destroy(mgr);
}

TEST(SessionManagerTest, TcpRstClosesAndTupleReuse) {
    SessionManager* mgr = session_manager_create();
    ASSERT_NE(mgr, nullptr);
    EXPECT_TRUE(session_manager_register_protocol(
        mgr, "dns", dns_decoder_create, NULL, NULL, NULL));

    uint8_t buf[512];
    size_t len;
    build_dns_query(0x5678, buf, &len);

    PacketInfo pkt = make_tcp_packet(0x0A000001, 12345, 0x0A000002, 53,
                                     0x10, buf, len);
    EXPECT_TRUE(session_manager_process_packet(mgr, &pkt));
    EXPECT_EQ(session_manager_session_count(mgr), 1u);

    SessionKey key = session_key_build(0x0A000001, 0x0A000002, 12345, 53, 6);

    // RST -> CLOSED
    PacketInfo rst = make_tcp_packet(0x0A000001, 12345, 0x0A000002, 53,
                                     0x14, nullptr, 0); // RST|ACK
    EXPECT_TRUE(session_manager_process_packet(mgr, &rst));
    EXPECT_EQ(session_manager_session_count(mgr), 1u);
    ProtocolSession* s = session_manager_find_session(mgr, &key);
    ASSERT_NE(s, nullptr);
    EXPECT_EQ(s->state, SESSION_STATE_CLOSED);

    // 同一 5 元组复用: 新连接应创建全新会话 (ACTIVE)
    build_dns_query(0x5679, buf, &len);
    PacketInfo pkt2 = make_tcp_packet(0x0A000001, 12345, 0x0A000002, 53,
                                      0x12, buf, len); // SYN|ACK + payload
    EXPECT_TRUE(session_manager_process_packet(mgr, &pkt2));
    EXPECT_EQ(session_manager_session_count(mgr), 1u);
    s = session_manager_find_session(mgr, &key);
    ASSERT_NE(s, nullptr);
    EXPECT_EQ(s->state, SESSION_STATE_ACTIVE);

    session_manager_destroy(mgr);
}

// ============================================================
// 重复注册测试
// ============================================================
TEST(SessionManagerTest, DuplicateRegistration) {
    SessionManager* mgr = session_manager_create();
    ASSERT_NE(mgr, nullptr);

    EXPECT_TRUE(session_manager_register_protocol(
        mgr, "dns", dns_decoder_create, NULL, NULL, NULL));
    // 重复注册应失败
    EXPECT_FALSE(session_manager_register_protocol(
        mgr, "dns", dns_decoder_create, NULL, NULL, NULL));

    session_manager_destroy(mgr);
}
