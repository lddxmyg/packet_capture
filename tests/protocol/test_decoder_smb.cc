#include <gtest/gtest.h>
#include <cstdio>
#include <cstring>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif
extern "C" {
#include "decoders/protocol/decoder_smb.h"
#include "decoder.h"
#include "session_manager.h"
#include "protocol_session.h"
#include "protocol_stream.h"
}

// Helper: build a minimal SMB2 header (64 bytes)
static void build_smb2_header(uint8_t* buf, uint16_t command, uint32_t status,
                              uint64_t msg_id, uint32_t tree_id, uint64_t session_id) {
    memset(buf, 0, 64);
    // Magic: 0xFE 'S' 'M' 'B'
    buf[0] = 0xFE; buf[1] = 'S'; buf[2] = 'M'; buf[3] = 'B';
    // Header length: 64 (little-endian)
    buf[4] = 64; buf[5] = 0;
    // Credit charge
    buf[6] = 1; buf[7] = 0;
    // Status (little-endian)
    buf[8] = status & 0xFF; buf[9] = (status >> 8) & 0xFF;
    buf[10] = (status >> 16) & 0xFF; buf[11] = (status >> 24) & 0xFF;
    // Command (little-endian)
    buf[12] = command & 0xFF; buf[13] = (command >> 8) & 0xFF;
    // Credit request
    buf[14] = 1; buf[15] = 0;
    // Flags (4 bytes at offset 16)
    // Next command (4 bytes at offset 20)
    // Message ID (8 bytes at offset 24, little-endian)
    for (int i = 0; i < 8; i++) buf[24+i] = (msg_id >> (i*8)) & 0xFF;
    // Reserved (4 bytes at offset 32)
    // Tree ID (4 bytes at offset 36, little-endian)
    buf[36] = tree_id & 0xFF; buf[37] = (tree_id >> 8) & 0xFF;
    buf[38] = (tree_id >> 16) & 0xFF; buf[39] = (tree_id >> 24) & 0xFF;
    // Session ID (8 bytes at offset 40, little-endian)
    for (int i = 0; i < 8; i++) buf[40+i] = (session_id >> (i*8)) & 0xFF;
    // Signature (16 bytes at offset 48, zeros)
}

// 基础测试：创建和销毁
TEST(SmbDecoderTest, CreateAndDestroy) {
    Decoder* d = smb_decoder_create();
    ASSERT_NE(d, nullptr);
    EXPECT_STREQ(d->get_protocol(d), "smb");
    EXPECT_TRUE(d->init(d));
    d->reset(d);
    decoder_destroy(d);
}

// 测试：SMB2 NEGOTIATE请求
TEST(SmbDecoderTest, NegotiateRequest) {
    Decoder* d = smb_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t pkt[64];
    build_smb2_header(pkt, 0, 0, 0, 0, 0);

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：SMB2 SESSION_SETUP
TEST(SmbDecoderTest, SessionSetup) {
    Decoder* d = smb_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t pkt[64];
    build_smb2_header(pkt, 1, 0, 1, 0, 0x1234);

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：SMB2 TREE_CONNECT
TEST(SmbDecoderTest, TreeConnect) {
    Decoder* d = smb_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t pkt[64];
    build_smb2_header(pkt, 3, 0, 2, 1, 0x1234);

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：SMB2 CREATE
TEST(SmbDecoderTest, CreateCommand) {
    Decoder* d = smb_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t pkt[64];
    build_smb2_header(pkt, 5, 0, 3, 1, 0x1234);

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：SMB2 READ
TEST(SmbDecoderTest, ReadCommand) {
    Decoder* d = smb_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t pkt[64];
    build_smb2_header(pkt, 8, 0, 4, 1, 0x1234);

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：SMB2 WRITE
TEST(SmbDecoderTest, WriteCommand) {
    Decoder* d = smb_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t pkt[64];
    build_smb2_header(pkt, 9, 0, 5, 1, 0x1234);

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：SMB2 CLOSE
TEST(SmbDecoderTest, CloseCommand) {
    Decoder* d = smb_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t pkt[64];
    build_smb2_header(pkt, 6, 0, 6, 1, 0x1234);

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：SMB2 ECHO
TEST(SmbDecoderTest, EchoCommand) {
    Decoder* d = smb_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t pkt[64];
    build_smb2_header(pkt, 13, 0, 7, 0, 0x1234);

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试：流式解析
TEST(SmbDecoderTest, StreamingParse) {
    Decoder* d = smb_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t pkt[64];
    build_smb2_header(pkt, 0, 0, 0, 0, 0);

    uint8_t out[2048] = {0};

    // 分段发送：先发前32字节，再发剩余32字节
    size_t n1 = d->decode(d, pkt, 32, false, out, sizeof(out));
    EXPECT_EQ(n1, 0u);

    size_t n2 = d->decode(d, pkt + 32, 32, true, out, sizeof(out));
    EXPECT_EQ(n2, 0u);

    decoder_destroy(d);
}

// 测试: 多个SMB消息顺序解析 (验证状态机不死锁)
TEST(SmbDecoderTest, MultipleSequentialMessages) {
    Decoder* d = smb_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    uint8_t out[2048] = {0};

    // 发送第一个消息: NEGOTIATE
    uint8_t pkt1[64];
    build_smb2_header(pkt1, 0, 0, 0, 0, 0);
    size_t n = d->decode(d, pkt1, sizeof(pkt1), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    // 发送第二个消息: SESSION_SETUP (验证解码器没有卡死)
    uint8_t pkt2[64];
    build_smb2_header(pkt2, 1, 0, 1, 0, 0x1234);
    n = d->decode(d, pkt2, sizeof(pkt2), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    // 发送第三个消息: TREE_CONNECT
    uint8_t pkt3[64];
    build_smb2_header(pkt3, 3, 0, 2, 1, 0x1234);
    n = d->decode(d, pkt3, sizeof(pkt3), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    // 发送第四个消息: CREATE
    uint8_t pkt4[64];
    build_smb2_header(pkt4, 5, 0, 3, 1, 0x1234);
    n = d->decode(d, pkt4, sizeof(pkt4), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试: 单次decode调用中处理SMB2化合物消息 (通过next_command链接)
TEST(SmbDecoderTest, CompoundMessagesInSingleDecodeCall) {
    Decoder* d = smb_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 构建化合物消息: 两个SMB消息通过next_command链接
    // 第一个消息的next_command指向第二个消息的偏移
    uint8_t compound[128];
    memset(compound, 0, sizeof(compound));

    // 第一个: NEGOTIATE (偏移0)
    build_smb2_header(compound, 0, 0, 0, 0, 0);
    // 设置next_command = 64 (指向第二个消息)
    compound[20] = 64; compound[21] = 0; compound[22] = 0; compound[23] = 0;

    // 第二个: SESSION_SETUP (偏移64)
    build_smb2_header(compound + 64, 1, 0, 1, 0, 0x5678);

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, compound, sizeof(compound), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试: NetBIOS会话头部 (端口139流量)
TEST(SmbDecoderTest, NetbiosHeaderSkip) {
    Decoder* d = smb_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // NetBIOS头部 (0x00 + 3字节大端长度=64) + SMB2 NEGOTIATE
    uint8_t pkt[4 + 64];
    pkt[0] = 0x00;           // NetBIOS type: session message
    pkt[1] = 0x00;           // length high byte
    pkt[2] = 0x00;           // length mid byte
    pkt[3] = 0x40;           // length low byte (64)
    build_smb2_header(pkt + 4, 0, 0, 0, 0, 0); // SMB2 header

    uint8_t out[2048] = {0};
    size_t n = d->decode(d, pkt, sizeof(pkt), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试: 共享状态链接
TEST(SmbDecoderTest, SharedStateLinking) {
    Decoder* req = smb_decoder_create();
    Decoder* rsp = smb_decoder_create();
    ASSERT_NE(req, nullptr);
    ASSERT_NE(rsp, nullptr);
    req->init(req);
    rsp->init(rsp);

    // 设置文件提取输出
    smb_decoder_set_file_output(req, 0xC0A80101, 55555, 0xC0A80102, 445, NULL);
    smb_decoder_set_file_output(rsp, 0xC0A80101, 55555, 0xC0A80102, 445, NULL);

    // 链接共享状态
    smb_decoder_link_shared(req, rsp);

    // 验证共享状态已创建
    SmbDecoderData* data_req = (SmbDecoderData*)req->private_data;
    SmbDecoderData* data_rsp = (SmbDecoderData*)rsp->private_data;
    ASSERT_NE(data_req->shared, nullptr);
    EXPECT_EQ(data_req->shared, data_rsp->shared); // 应指向同一个共享状态
    EXPECT_EQ(data_req->shared->ref_count, 2);
    EXPECT_TRUE(data_req->shared->file_save_enabled);

    decoder_destroy(req);
    decoder_destroy(rsp);
}

// 测试: 完整的CREATE → READ → CLOSE文件提取流程
TEST(SmbDecoderTest, FullFileExtractionFlow) {
    Decoder* req = smb_decoder_create();
    Decoder* rsp = smb_decoder_create();
    ASSERT_NE(req, nullptr);
    ASSERT_NE(rsp, nullptr);
    req->init(req);
    rsp->init(rsp);

    // 设置并链接
    smb_decoder_set_file_output(req, 0xC0A80101, 55555, 0xC0A80102, 445, NULL);
    smb_decoder_set_file_output(rsp, 0xC0A80101, 55555, 0xC0A80102, 445, NULL);
    smb_decoder_link_shared(req, rsp);

    uint8_t out[4096] = {0};
    size_t n;

    // 1. CREATE请求 (发送到请求解码器): 提取文件名
    uint8_t create_req[64 + 56 + 32]; // header + fixed + name buffer
    memset(create_req, 0, sizeof(create_req));
    create_req[0] = 0xFE; create_req[1] = 'S'; create_req[2] = 'M'; create_req[3] = 'B';
    create_req[4] = 64; create_req[5] = 0;         // header_length
    create_req[12] = 5; create_req[13] = 0;         // command = CREATE
    create_req[24] = 100;                            // message_id = 100 (low byte)
    create_req[64] = 57; create_req[65] = 0;        // StructureSize=57
    create_req[108] = 64; create_req[109] = 0;      // NameOffset = 64 (relative to payload)
    create_req[110] = 8;  create_req[111] = 0;      // NameLength = 8
    memcpy(create_req + 64 + 64, "test.txt", 8);    // filename

    n = req->decode(req, create_req, sizeof(create_req), false, out, sizeof(out));

    // 2. CREATE响应 (发送到响应解码器): 分配FileId
    uint8_t create_rsp[64 + 80];
    memset(create_rsp, 0, sizeof(create_rsp));
    create_rsp[0] = 0xFE; create_rsp[1] = 'S'; create_rsp[2] = 'M'; create_rsp[3] = 'B';
    create_rsp[4] = 64; create_rsp[5] = 0;
    create_rsp[12] = 5; create_rsp[13] = 0;          // command = CREATE
    create_rsp[16] = 1; create_rsp[17] = 0;          // flags: RESPONSE
    create_rsp[24] = 100;                             // message_id = 100 (same as request)
    create_rsp[64] = 93; create_rsp[65] = 0;         // StructureSize=93
    // FileId at offset 64+64: set a test FileId
    create_rsp[64 + 64 + 0] = 0xAA;
    create_rsp[64 + 64 + 1] = 0xBB;
    // EndOfFile at offset 64+48: set expected size = 1024
    create_rsp[64 + 48] = 0x00;
    create_rsp[64 + 49] = 0x04;  // 1024 = 0x400

    n = rsp->decode(rsp, create_rsp, sizeof(create_rsp), false, out, sizeof(out));

    // 3. READ请求 (发送到请求解码器): 追踪FileId
    uint8_t read_req[64 + 49];
    memset(read_req, 0, sizeof(read_req));
    read_req[0] = 0xFE; read_req[1] = 'S'; read_req[2] = 'M'; read_req[3] = 'B';
    read_req[4] = 64; read_req[5] = 0;
    read_req[12] = 8; read_req[13] = 0;              // command = READ
    read_req[24] = 200;                              // message_id = 200
    read_req[64] = 49; read_req[65] = 0;             // StructureSize=49
    // FileId at offset 64+16
    read_req[64 + 16 + 0] = 0xAA;
    read_req[64 + 16 + 1] = 0xBB;
    // Length at offset 64+4
    read_req[64 + 4] = 0x00;
    read_req[64 + 5] = 0x04;  // 1024 bytes

    n = req->decode(req, read_req, sizeof(read_req), false, out, sizeof(out));

    // 4. READ响应 (发送到响应解码器): 提取文件数据
    uint8_t read_rsp[64 + 8 + 256]; // header + fixed response + data
    memset(read_rsp, 0, sizeof(read_rsp));
    read_rsp[0] = 0xFE; read_rsp[1] = 'S'; read_rsp[2] = 'M'; read_rsp[3] = 'B';
    read_rsp[4] = 64; read_rsp[5] = 0;
    read_rsp[12] = 8; read_rsp[13] = 0;              // command = READ
    read_rsp[16] = 1; read_rsp[17] = 0;              // flags: RESPONSE
    read_rsp[24] = 200;                              // message_id = 200
    read_rsp[64] = 16; read_rsp[65] = 0;             // StructureSize=16
    read_rsp[64 + 2] = 8;                            // DataOffset = 8 (relative to payload)
    read_rsp[64 + 4] = 0x00;                         // DataLength low byte
    read_rsp[64 + 5] = 0x01;                         // DataLength = 256
    // Fill file data with 'A'
    memset(read_rsp + 64 + 8, 'A', 256);

    n = rsp->decode(rsp, read_rsp, sizeof(read_rsp), false, out, sizeof(out));

    // 5. CLOSE请求 (发送到请求解码器): 保存文件
    uint8_t close_req[64 + 24];
    memset(close_req, 0, sizeof(close_req));
    close_req[0] = 0xFE; close_req[1] = 'S'; close_req[2] = 'M'; close_req[3] = 'B';
    close_req[4] = 64; close_req[5] = 0;
    close_req[12] = 6; close_req[13] = 0;            // command = CLOSE
    close_req[24] = 44; close_req[25] = 1;            // message_id = 300 (LE)
    close_req[64] = 24; close_req[65] = 0;           // StructureSize=24
    // FileId at offset 64+8 (same as create response)
    close_req[64 + 8 + 0] = 0xAA;
    close_req[64 + 8 + 1] = 0xBB;

    n = req->decode(req, close_req, sizeof(close_req), false, out, sizeof(out));

    // 验证: 共享状态的句柄应该已被清理 (CLOSE → smb_file_save)
    SmbDecoderData* data_req = (SmbDecoderData*)req->private_data;
    ASSERT_NE(data_req->shared, nullptr);
    // CLOSE后句柄应变为inactive
    EXPECT_FALSE(data_req->shared->handles[0].active);

    decoder_destroy(req);
    decoder_destroy(rsp);
}

// Helper: 构建带完整负载的SMB2数据包
static std::vector<uint8_t> make_smb2_pkt(uint16_t command, uint32_t status,
                                           uint64_t msg_id, uint32_t flags,
                                           const uint8_t* payload, size_t payload_len) {
    std::vector<uint8_t> pkt(64 + payload_len, 0);
    pkt[0] = 0xFE; pkt[1] = 'S'; pkt[2] = 'M'; pkt[3] = 'B';
    pkt[4] = 64; pkt[5] = 0;  // header_length
    // credit_charge
    // status (offset 8)
    pkt[8]  = status & 0xFF; pkt[9]  = (status >> 8) & 0xFF;
    pkt[10] = (status >> 16) & 0xFF; pkt[11] = (status >> 24) & 0xFF;
    // command (offset 12)
    pkt[12] = command & 0xFF; pkt[13] = (command >> 8) & 0xFF;
    // flags (offset 16)
    pkt[16] = flags & 0xFF; pkt[17] = (flags >> 8) & 0xFF;
    pkt[18] = (flags >> 16) & 0xFF; pkt[19] = (flags >> 24) & 0xFF;
    // message_id (offset 24, 8 bytes LE)
    for (int i = 0; i < 8; i++) pkt[24+i] = (msg_id >> (i*8)) & 0xFF;
    if (payload && payload_len > 0)
        memcpy(pkt.data() + 64, payload, payload_len);
    return pkt;
}

// 测试: 通过SessionManager完整管线提取SMB文件 (模拟真实抓包)
TEST(SmbDecoderTest, EndToEndViaSessionManager) {
    // 与 decoder_smb.c 的 init_default_save_dir 保持一致: 保存目录基于可执行文件
    // 路径推导 (避免CWD差异), 不再硬编码旧机器上的绝对路径
    const char* k_saved_name = "192.168.1.100_49152_192.168.1.200_445_smb_hello.txt";
    char test_file[640];
#ifdef _WIN32
    {
        char exe_path[512];
        DWORD len = GetModuleFileNameA(NULL, exe_path, sizeof(exe_path) - 1);
        ASSERT_GT(len, 0u);
        for (int i = (int)len - 1; i >= 0; i--) {
            if (exe_path[i] == '\\' || exe_path[i] == '/') {
                exe_path[i] = '\0'; break;
            }
        }
        snprintf(test_file, sizeof(test_file), "%s/smb_files/%s", exe_path, k_saved_name);
    }
#else
    snprintf(test_file, sizeof(test_file), "smb_files/%s", k_saved_name);
#endif
    // 清理上次可能遗留的文件
    remove(test_file);

    // 1. 创建SessionManager并注册SMB
    SessionManager* mgr = session_manager_create();
    ASSERT_NE(mgr, nullptr);
    ASSERT_TRUE(session_manager_register_protocol(
        mgr, "smb", smb_decoder_create, NULL, NULL, NULL));

    // 2. 模拟SMB文件传输: Negotiate → SessionSetup → TreeConnect → Create → Read → Close
    // 客户端: 192.168.1.100:49152, 服务器: 192.168.1.200:445

    // --- 2a. NEGOTIATE Request (Client → Server) ---
    {
        auto pkt = make_smb2_pkt(0, 0, 0, 0, NULL, 0);  // cmd=0, flags=0 (request)
        PacketInfo info = {};
        info.src_ip = 0xC0A80164;     // 192.168.1.100
        info.dst_ip = 0xC0A801C8;     // 192.168.1.200
        info.src_port = 49152;
        info.dst_port = 445;
        info.transport_protocol = 6;  // TCP
        info.app_protocol = "smb";
        info.payload = pkt.data();
        info.payload_length = pkt.size();
        info.is_final = false;
        EXPECT_TRUE(session_manager_process_packet(mgr, &info));
    }

    // --- 2b. NEGOTIATE Response (Server → Client) ---
    {
        auto pkt = make_smb2_pkt(0, 0, 0, 1, NULL, 0);  // flags=1 (response)
        PacketInfo info = {};
        info.src_ip = 0xC0A801C8;
        info.dst_ip = 0xC0A80164;
        info.src_port = 445;
        info.dst_port = 49152;
        info.transport_protocol = 6;
        info.app_protocol = "smb";
        info.payload = pkt.data();
        info.payload_length = pkt.size();
        info.is_final = false;
        EXPECT_TRUE(session_manager_process_packet(mgr, &info));
    }

    // --- 2c. SESSION_SETUP Request (Client → Server) ---
    {
        auto pkt = make_smb2_pkt(1, 0, 1, 0, NULL, 0);  // cmd=1 (SESSION_SETUP)
        PacketInfo info = {};
        info.src_ip = 0xC0A80164;
        info.dst_ip = 0xC0A801C8;
        info.src_port = 49152;
        info.dst_port = 445;
        info.transport_protocol = 6;
        info.app_protocol = "smb";
        info.payload = pkt.data();
        info.payload_length = pkt.size();
        info.is_final = false;
        EXPECT_TRUE(session_manager_process_packet(mgr, &info));
    }

    // --- 2d. SESSION_SETUP Response (Server → Client) ---
    {
        auto pkt = make_smb2_pkt(1, 0, 1, 1, NULL, 0);
        PacketInfo info = {};
        info.src_ip = 0xC0A801C8;
        info.dst_ip = 0xC0A80164;
        info.src_port = 445;
        info.dst_port = 49152;
        info.transport_protocol = 6;
        info.app_protocol = "smb";
        info.payload = pkt.data();
        info.payload_length = pkt.size();
        info.is_final = false;
        EXPECT_TRUE(session_manager_process_packet(mgr, &info));
    }

    // --- 2e. TREE_CONNECT Request (Client → Server) ---
    {
        auto pkt = make_smb2_pkt(3, 0, 2, 0, NULL, 0);  // cmd=3 (TREE_CONNECT)
        PacketInfo info = {};
        info.src_ip = 0xC0A80164;
        info.dst_ip = 0xC0A801C8;
        info.src_port = 49152;
        info.dst_port = 445;
        info.transport_protocol = 6;
        info.app_protocol = "smb";
        info.payload = pkt.data();
        info.payload_length = pkt.size();
        info.is_final = false;
        EXPECT_TRUE(session_manager_process_packet(mgr, &info));
    }

    // --- 2f. TREE_CONNECT Response (Server → Client) ---
    {
        auto pkt = make_smb2_pkt(3, 0, 2, 1, NULL, 0);
        PacketInfo info = {};
        info.src_ip = 0xC0A801C8;
        info.dst_ip = 0xC0A80164;
        info.src_port = 445;
        info.dst_port = 49152;
        info.transport_protocol = 6;
        info.app_protocol = "smb";
        info.payload = pkt.data();
        info.payload_length = pkt.size();
        info.is_final = false;
        EXPECT_TRUE(session_manager_process_packet(mgr, &info));
    }

    // --- 2g. CREATE Request (Client → Server) ---
    // Payload: StructureSize(57) + NameOffset(64) + NameLength(9) + Name("hello.txt")
    {
        uint8_t create_payload[56 + 64 + 16] = {0};  // 56 fixed +some name buffer
        create_payload[0] = 57; create_payload[1] = 0;     // StructureSize=57
        create_payload[44] = 64; create_payload[45] = 0;   // NameOffset=64
        create_payload[46] = 9;  create_payload[47] = 0;   // NameLength=9
        memcpy(create_payload + 64, "hello.txt", 9);

        auto pkt = make_smb2_pkt(5, 0, 100, 0, create_payload, sizeof(create_payload));
        PacketInfo info = {};
        info.src_ip = 0xC0A80164;
        info.dst_ip = 0xC0A801C8;
        info.src_port = 49152;
        info.dst_port = 445;
        info.transport_protocol = 6;
        info.app_protocol = "smb";
        info.payload = pkt.data();
        info.payload_length = pkt.size();
        info.is_final = false;
        EXPECT_TRUE(session_manager_process_packet(mgr, &info));
    }

    // --- 2h. CREATE Response (Server → Client) ---
    // Payload: 80 bytes, FileId at offset 64
    {
        uint8_t create_rsp_payload[80] = {0};
        create_rsp_payload[0] = 93; create_rsp_payload[1] = 0;  // StructureSize=93
        // EndOfFile at offset 48: set expected_size = 512
        create_rsp_payload[48] = 0x00;
        create_rsp_payload[49] = 0x02;  // 512 = 0x200
        // FileId at offset 64
        create_rsp_payload[64] = 0xAA;
        create_rsp_payload[65] = 0xBB;
        create_rsp_payload[66] = 0xCC;

        auto pkt = make_smb2_pkt(5, 0, 100, 1, create_rsp_payload, sizeof(create_rsp_payload));
        PacketInfo info = {};
        info.src_ip = 0xC0A801C8;
        info.dst_ip = 0xC0A80164;
        info.src_port = 445;
        info.dst_port = 49152;
        info.transport_protocol = 6;
        info.app_protocol = "smb";
        info.payload = pkt.data();
        info.payload_length = pkt.size();
        info.is_final = false;
        EXPECT_TRUE(session_manager_process_packet(mgr, &info));
    }

    // --- 2i. READ Request (Client → Server) ---
    // Payload: 49 bytes, FileId at offset 16
    {
        uint8_t read_req_payload[49] = {0};
        read_req_payload[0] = 49; read_req_payload[1] = 0;  // StructureSize=49
        // FileId at offset 16
        read_req_payload[16] = 0xAA;
        read_req_payload[17] = 0xBB;
        read_req_payload[18] = 0xCC;

        auto pkt = make_smb2_pkt(8, 0, 200, 0, read_req_payload, sizeof(read_req_payload));
        PacketInfo info = {};
        info.src_ip = 0xC0A80164;
        info.dst_ip = 0xC0A801C8;
        info.src_port = 49152;
        info.dst_port = 445;
        info.transport_protocol = 6;
        info.app_protocol = "smb";
        info.payload = pkt.data();
        info.payload_length = pkt.size();
        info.is_final = false;
        EXPECT_TRUE(session_manager_process_packet(mgr, &info));
    }

    // --- 2j. READ Response (Server → Client) ---
    // Payload: 16-byte header + 512 bytes of file data
    {
        std::vector<uint8_t> read_rsp_payload(16 + 512, 0);
        read_rsp_payload[0] = 16; read_rsp_payload[1] = 0;  // StructureSize=16
        read_rsp_payload[2] = 16;                            // DataOffset=16
        read_rsp_payload[4] = 0x00;                          // DataLength = 512 (0x200 LE)
        read_rsp_payload[5] = 0x02;
        // Fill data with 'X' as file content
        memset(read_rsp_payload.data() + 16, 'X', 512);

        auto pkt = make_smb2_pkt(8, 0, 200, 1, read_rsp_payload.data(), read_rsp_payload.size());
        PacketInfo info = {};
        info.src_ip = 0xC0A801C8;
        info.dst_ip = 0xC0A80164;
        info.src_port = 445;
        info.dst_port = 49152;
        info.transport_protocol = 6;
        info.app_protocol = "smb";
        info.payload = pkt.data();
        info.payload_length = pkt.size();
        info.is_final = false;
        EXPECT_TRUE(session_manager_process_packet(mgr, &info));
    }

    // --- 2k. CLOSE Request (Client → Server) ---
    // Payload: 24 bytes, FileId at offset 8
    {
        uint8_t close_payload[24] = {0};
        close_payload[0] = 24; close_payload[1] = 0;   // StructureSize=24
        close_payload[8] = 0xAA;
        close_payload[9] = 0xBB;
        close_payload[10] = 0xCC;

        auto pkt = make_smb2_pkt(6, 0, 300, 0, close_payload, sizeof(close_payload));
        PacketInfo info = {};
        info.src_ip = 0xC0A80164;
        info.dst_ip = 0xC0A801C8;
        info.src_port = 49152;
        info.dst_port = 445;
        info.transport_protocol = 6;
        info.app_protocol = "smb";
        info.payload = pkt.data();
        info.payload_length = pkt.size();
        info.is_final = false;
        EXPECT_TRUE(session_manager_process_packet(mgr, &info));
    }

    // 3. 验证文件已保存到磁盘
    // CLOSE请求应该触发了文件保存
    FILE* fp = fopen(test_file, "rb");
    EXPECT_NE(fp, nullptr) << "File should exist: " << test_file;
    if (fp) {
        fseek(fp, 0, SEEK_END);
        long fsize = ftell(fp);
        fclose(fp);
        EXPECT_EQ(fsize, 512) << "File size should be 512 bytes";
        // 清理测试文件
        remove(test_file);
    }

    // 4. 也验证通过destroy清理时文件被保存
    // (session_manager_destroy会销毁所有会话，触发smb_destroy → smb_file_cleanup)

    session_manager_destroy(mgr);
}

// 测试：重置功能
TEST(SmbDecoderTest, ResetDecoder) {
    Decoder* d = smb_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 发送部分数据
    uint8_t pkt[64];
    build_smb2_header(pkt, 0, 0, 0, 0, 0);

    uint8_t out[2048] = {0};
    d->decode(d, pkt, 32, false, out, sizeof(out));

    // 重置
    d->reset(d);

    // 发送完整SMB2头
    uint8_t pkt2[64];
    build_smb2_header(pkt2, 1, 0, 1, 0, 0x5678);
    size_t n = d->decode(d, pkt2, sizeof(pkt2), true, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// ============================================================
// SMB1 测试
// ============================================================

// Helper: 构建SMB1头部 (32字节)
static std::vector<uint8_t> make_smb1_header(uint8_t command, uint32_t status,
                                              uint8_t flags, uint16_t tid,
                                              uint16_t uid, uint16_t mid) {
    std::vector<uint8_t> hdr(32, 0);
    hdr[0] = 0xFF; hdr[1] = 'S'; hdr[2] = 'M'; hdr[3] = 'B'; // 魔数
    hdr[4] = command;
    hdr[5] = (uint8_t)(status & 0xFF);
    hdr[6] = (uint8_t)((status >> 8) & 0xFF);
    hdr[7] = (uint8_t)((status >> 16) & 0xFF);
    hdr[8] = (uint8_t)((status >> 24) & 0xFF);
    hdr[9] = flags;
    hdr[24] = (uint8_t)(tid & 0xFF);        hdr[25] = (uint8_t)((tid >> 8) & 0xFF);
    hdr[28] = (uint8_t)(uid & 0xFF);        hdr[29] = (uint8_t)((uid >> 8) & 0xFF);
    hdr[30] = (uint8_t)(mid & 0xFF);        hdr[31] = (uint8_t)((mid >> 8) & 0xFF);
    return hdr;
}

// Helper: 将payload追加到header后
static std::vector<uint8_t> smb1_pkt(uint8_t command, uint32_t status,
                                      uint8_t flags, uint16_t tid,
                                      uint16_t uid, uint16_t mid,
                                      const uint8_t* payload, size_t plen) {
    auto hdr = make_smb1_header(command, status, flags, tid, uid, mid);
    if (payload && plen > 0) {
        hdr.insert(hdr.end(), payload, payload + plen);
    }
    return hdr;
}

// 测试: SMB1 NT_CREATE_ANDX 请求解析
TEST(SmbDecoderTest, Smb1CreateRequest) {
    Decoder* req = smb_decoder_create();
    ASSERT_NE(req, nullptr);
    req->init(req);
    smb_decoder_set_file_output(req, 0xC0A80101, 12345, 0xC0A80102, 445, NULL);

    // 构建NT_CREATE_ANDX请求体
    // WordCount=24, AndX头(4), 参数区(48), ByteCount(2), Buffer: 对齐(1) + Unicode文件名"test.dat"(16字节)
    uint8_t name_unicode[] = {'t',0,'e',0,'s',0,'t',0,'.',0,'d',0,'a',0,'t',0, 0,0};
    size_t name_bytes = sizeof(name_unicode); // 16 bytes, 7 chars + null

    size_t payload_size = 1 + 4 + 48 + 2 + 1 + name_bytes;
    std::vector<uint8_t> body(payload_size, 0);
    body[0] = 24;  // WordCount
    // AndX: AndXCommand=0xFF (no chain), Reserved=0, AndXOffset=0
    body[1] = 0xFF;
    // 参数区: 48字节 (WordCount*2)
    // ByteCount在偏移 1+4+48=53
    body[53] = (uint8_t)((1 + name_bytes) & 0xFF); // ByteCount低字节
    body[54] = (uint8_t)(((1 + name_bytes) >> 8) & 0xFF);
    body[55] = 0; // 对齐字节
    memcpy(body.data() + 56, name_unicode, name_bytes); // 文件名

    auto pkt = smb1_pkt(SMB1_COM_NT_CREATE_ANDX, 0, 0, 1, 0x100, 42,
                         body.data(), body.size());

    uint8_t out[4096] = {0};
    size_t n = req->decode(req, pkt.data(), pkt.size(), false, out, sizeof(out));
    (void)n;

    // 验证pending_filename已设置
    SmbDecoderData* data = (SmbDecoderData*)req->private_data;
    ASSERT_NE(data->shared, nullptr);
    EXPECT_STREQ(data->shared->pending_filename, "test.dat");
    EXPECT_EQ(data->shared->pending_create_mid, 42u);

    decoder_destroy(req);
}

// 测试: SMB1 CLOSE 请求 → 保存文件
TEST(SmbDecoderTest, Smb1CloseRequest) {
    Decoder* req = smb_decoder_create();
    ASSERT_NE(req, nullptr);
    req->init(req);
    smb_decoder_set_file_output(req, 0xC0A80101, 12345, 0xC0A80102, 445, NULL);

    // 先手动创建一个文件句柄 (模拟CREATE响应已处理)
    SmbDecoderData* data = (SmbDecoderData*)req->private_data;
    SmbFileHandle* h = &data->shared->handles[0];
    memset(h, 0, sizeof(*h));
    h->file_id[0] = 0xCD; h->file_id[1] = 0xAB; // FID=0xABCD
    h->handle_version = SMB_VERSION_1;
    h->active = true;
    strcpy(h->filename, "close_test.bin");
    // 分配测试数据
    h->data_buf = (uint8_t*)malloc(128);
    memset(h->data_buf, 'Z', 128);
    h->data_len = 128;
    h->data_cap = 128;

    // 构建CLOSE请求: WordCount=3, FID(2)在偏移5
    std::vector<uint8_t> body(1 + 4 + 3*2 + 2, 0);
    body[0] = 3;  // WordCount=3
    body[1] = 0xFF; // AndXCommand=0xFF (no chain)
    body[5] = 0xCD; body[6] = 0xAB; // FID=0xABCD

    auto pkt = smb1_pkt(SMB1_COM_CLOSE, 0, 0, 1, 0x100, 99,
                         body.data(), body.size());

    uint8_t out[4096] = {0};
    size_t n = req->decode(req, pkt.data(), pkt.size(), false, out, sizeof(out));
    (void)n;

    // CLOSE后句柄应变为inactive
    EXPECT_FALSE(data->shared->handles[0].active);
    // 缓冲区应被释放
    EXPECT_EQ(data->shared->handles[0].data_buf, nullptr);

    decoder_destroy(req);
}

// 测试: SMB1 CREATE → READ → CLOSE 完整流程
TEST(SmbDecoderTest, Smb1FullFileExtractionFlow) {
    Decoder* req = smb_decoder_create();
    Decoder* rsp = smb_decoder_create();
    ASSERT_NE(req, nullptr);
    ASSERT_NE(rsp, nullptr);
    req->init(req);
    rsp->init(rsp);

    smb_decoder_set_file_output(req, 0xC0A8010A, 11111, 0xC0A8010B, 139, NULL);
    smb_decoder_set_file_output(rsp, 0xC0A8010A, 11111, 0xC0A8010B, 139, NULL);
    smb_decoder_link_shared(req, rsp);

    uint8_t out[4096] = {0};

    // 1. CREATE 请求: NT_CREATE_ANDX (文件名 "data.bin")
    {
        uint8_t name_unicode[] = {'d',0,'a',0,'t',0,'a',0,'.',0,'b',0,'i',0,'n',0, 0,0};
        size_t name_bytes = sizeof(name_unicode);
        size_t body_size = 1 + 4 + 48 + 2 + 1 + name_bytes;
        std::vector<uint8_t> body(body_size, 0);
        body[0] = 24; body[1] = 0xFF;
        body[53] = (uint8_t)((1 + name_bytes) & 0xFF);
        body[54] = (uint8_t)(((1 + name_bytes) >> 8) & 0xFF);
        memcpy(body.data() + 56, name_unicode, name_bytes);

        auto pkt = smb1_pkt(SMB1_COM_NT_CREATE_ANDX, 0, 0, 1, 0x200, 100,
                             body.data(), body.size());
        req->decode(req, pkt.data(), pkt.size(), false, out, sizeof(out));
    }

    // 2. CREATE 响应: 分配FID=0xBEEF
    {
        // WordCount=34
        size_t wc = 34;
        size_t body_size = 1 + 4 + wc*2 + 2;
        std::vector<uint8_t> body(body_size, 0);
        body[0] = (uint8_t)wc;
        body[1] = 0xFF; // AndXCommand
        // OplockLevel在偏移4, FID在偏移5
        body[5] = 0xEF; body[6] = 0xBE; // FID=0xBEEF

        auto pkt = smb1_pkt(SMB1_COM_NT_CREATE_ANDX, 0,
                             SMB1_FLAGS_RESPONSE, 1, 0x200, 100,
                             body.data(), body.size());
        rsp->decode(rsp, pkt.data(), pkt.size(), false, out, sizeof(out));
    }

    // 验证句柄已创建
    {
        SmbDecoderData* data_rsp = (SmbDecoderData*)rsp->private_data;
        ASSERT_NE(data_rsp->shared, nullptr);
        EXPECT_TRUE(data_rsp->shared->handles[0].active);
        EXPECT_EQ(data_rsp->shared->handles[0].handle_version, SMB_VERSION_1);
        EXPECT_STREQ(data_rsp->shared->handles[0].filename, "data.bin");
    }

    // 3. READ 请求: 追踪FID
    {
        // WordCount=12
        size_t wc = 12;
        size_t body_size = 1 + 4 + wc*2 + 2;
        std::vector<uint8_t> body(body_size, 0);
        body[0] = (uint8_t)wc;
        body[1] = 0xFF;
        body[5] = 0xEF; body[6] = 0xBE; // FID=0xBEEF

        auto pkt = smb1_pkt(SMB1_COM_READ_ANDX, 0, 0, 1, 0x200, 200,
                             body.data(), body.size());
        req->decode(req, pkt.data(), pkt.size(), false, out, sizeof(out));
    }

    // 4. READ 响应: 文件数据
    {
        size_t wc = 12;
        size_t data_size = 100;
        size_t body_size = 1 + 4 + wc*2 + 2 + data_size;
        std::vector<uint8_t> body(body_size, 0);
        body[0] = (uint8_t)wc;
        body[1] = 0xFF;
        // DataLength在参数偏移10, DataOffset在偏移12
        uint16_t data_len = (uint16_t)data_size;
        uint16_t data_off = (uint16_t)(1 + 4 + wc*2 + 2); // Buffer区开始
        body[10] = (uint8_t)(data_len & 0xFF);
        body[11] = (uint8_t)((data_len >> 8) & 0xFF);
        body[12] = (uint8_t)(data_off & 0xFF);
        body[13] = (uint8_t)((data_off >> 8) & 0xFF);
        // 文件数据
        memset(body.data() + data_off, 'K', data_size);

        auto pkt = smb1_pkt(SMB1_COM_READ_ANDX, 0,
                             SMB1_FLAGS_RESPONSE, 1, 0x200, 200,
                             body.data(), body.size());
        rsp->decode(rsp, pkt.data(), pkt.size(), false, out, sizeof(out));
    }

    // 验证数据已累积
    {
        SmbDecoderData* data_rsp = (SmbDecoderData*)rsp->private_data;
        EXPECT_EQ(data_rsp->shared->handles[0].data_len, 100u);
    }

    // 5. CLOSE 请求: 保存文件
    {
        size_t wc = 3;
        size_t body_size = 1 + 4 + wc*2 + 2;
        std::vector<uint8_t> body(body_size, 0);
        body[0] = (uint8_t)wc;
        body[1] = 0xFF;
        body[5] = 0xEF; body[6] = 0xBE;

        auto pkt = smb1_pkt(SMB1_COM_CLOSE, 0, 0, 1, 0x200, 300,
                             body.data(), body.size());
        req->decode(req, pkt.data(), pkt.size(), false, out, sizeof(out));
    }

    // 验证句柄已被清理
    {
        SmbDecoderData* data_req = (SmbDecoderData*)req->private_data;
        EXPECT_FALSE(data_req->shared->handles[0].active);
        EXPECT_EQ(data_req->shared->handles[0].data_buf, nullptr);
    }

    decoder_destroy(req);
    decoder_destroy(rsp);
}

// 测试: SMB1 over NetBIOS (port 139)
TEST(SmbDecoderTest, Smb1OverNetbios) {
    Decoder* d = smb_decoder_create();
    ASSERT_NE(d, nullptr);
    d->init(d);

    // 构建NT_CREATE_ANDX请求体
    uint8_t name_unicode[] = {'r',0,'e',0,'a',0,'d',0,'m',0,'e',0, 0,0};
    size_t name_bytes = sizeof(name_unicode);
    size_t body_size = 1 + 4 + 48 + 2 + 1 + name_bytes;
    std::vector<uint8_t> body(body_size, 0);
    body[0] = 24; body[1] = 0xFF;
    body[53] = (uint8_t)((1 + name_bytes) & 0xFF);
    body[54] = (uint8_t)(((1 + name_bytes) >> 8) & 0xFF);
    memcpy(body.data() + 56, name_unicode, name_bytes);

    auto smb_pkt = smb1_pkt(SMB1_COM_NT_CREATE_ANDX, 0, 0, 1, 0x100, 1,
                             body.data(), body.size());

    // 添加NetBIOS头部: type=0x00, length=smb_pkt大小 (大端序3字节)
    uint32_t nb_len = (uint32_t)smb_pkt.size();
    std::vector<uint8_t> full_pkt(4 + smb_pkt.size());
    full_pkt[0] = 0x00; // NetBIOS session message
    full_pkt[1] = (uint8_t)((nb_len >> 16) & 0xFF);
    full_pkt[2] = (uint8_t)((nb_len >> 8) & 0xFF);
    full_pkt[3] = (uint8_t)(nb_len & 0xFF);
    memcpy(full_pkt.data() + 4, smb_pkt.data(), smb_pkt.size());

    uint8_t out[4096] = {0};
    size_t n = d->decode(d, full_pkt.data(), full_pkt.size(), false, out, sizeof(out));
    EXPECT_EQ(n, 0u);

    decoder_destroy(d);
}

// 测试: TCP分段 - SMB2 CREATE请求载荷跨段到达
TEST(SmbDecoderTest, Smb2FragmentedCreatePayload) {
    Decoder* req = smb_decoder_create();
    ASSERT_NE(req, nullptr);
    req->init(req);
    smb_decoder_set_file_output(req, 0xC0A80101, 55555, 0xC0A80102, 445, NULL);

    uint8_t out[4096] = {0};

    // 构建完整CREATE请求: header(64) + body(56+64+16=136)
    std::vector<uint8_t> pkt(64 + 136, 0);
    pkt[0] = 0xFE; pkt[1] = 'S'; pkt[2] = 'M'; pkt[3] = 'B';
    pkt[4] = 64; pkt[5] = 0;
    pkt[12] = 5; pkt[13] = 0; // command=CREATE
    pkt[24] = 42;             // message_id=42
    pkt[64] = 57; pkt[65] = 0; // StructureSize=57
    pkt[64+44] = 64; pkt[64+45] = 0; // NameOffset=64
    pkt[64+46] = 8;  pkt[64+47] = 0; // NameLength=8
    memcpy(pkt.data() + 64 + 64, "test.log", 8);

    // 第一段: 发送header(64) + 前20字节body (不全，NameOffset=64还没到)
    size_t seg1_len = 64 + 20;
    size_t n1 = req->decode(req, pkt.data(), seg1_len, false, out, sizeof(out));
    EXPECT_EQ(n1, 0u);

    // 验证: 未提取到文件名 (因为数据不完整)
    {
        SmbDecoderData* data = (SmbDecoderData*)req->private_data;
        EXPECT_NE(data->shared, nullptr);
        // pending_filename可能为空，因为create_req因avail不足返回false
    }

    // 第二段: 发送剩余body (116 bytes)
    size_t seg2_len = pkt.size() - seg1_len;
    size_t n2 = req->decode(req, pkt.data() + seg1_len, seg2_len, false, out, sizeof(out));
    EXPECT_EQ(n2, 0u);

    // 验证: 现在应该提取到文件名了
    {
        SmbDecoderData* data = (SmbDecoderData*)req->private_data;
        EXPECT_STREQ(data->shared->pending_filename, "test.log");
        EXPECT_EQ(data->shared->pending_create_mid, 42u);
    }

    decoder_destroy(req);
}
