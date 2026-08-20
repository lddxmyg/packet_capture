#include <gtest/gtest.h>
#include <cstdint>
#include <cstring>

extern "C" {
#include "decoder.h"
#include "decoders/decoders.h"
#include "decoders/protocol/decoder_dhcp.h"
#include "decoders/protocol/decoder_dns.h"
#include "decoders/protocol/decoder_ftp.h"
#include "decoders/protocol/decoder_http.h"
#include "decoders/protocol/decoder_imap.h"
#include "decoders/protocol/decoder_pop3.h"
#include "decoders/protocol/decoder_smb.h"
#include "decoders/protocol/decoder_smtp.h"
#include "decoders/protocol/decoder_snmp.h"
#include "decoders/protocol/decoder_ssh.h"
#include "decoders/protocol/decoder_telnet.h"
#include "decoders/protocol/decoder_tftp.h"
#include "decoders/protocol/decoder_tls.h"
}

// ============================================================
// 全解码器健壮性测试:
// 遍历所有解码器工厂, 喂入空输入/垃圾字节/随机缓冲, 断言全程不崩溃。
// (get_metadata 由 decoder_get_metadata 包装, 无实现时返回 "Unknown" 默认
// 结构, 因此每个解码器都可安全调用并释放。)
// ============================================================

struct DecoderFactoryEntry {
    const char* name;
    DecoderFactoryFunc factory;
};

// 所有解码器工厂注册表 (53 个)
static const DecoderFactoryEntry kDecoders[] = {
    // 图片
    {"jpeg", jpeg_decoder_create},
    {"png", png_decoder_create},
    {"gif", gif_decoder_create},
    {"bmp", bmp_decoder_create},
    {"tiff", tiff_decoder_create},
    {"webp", webp_decoder_create},
    {"svg", svg_decoder_create},
    {"ico", ico_decoder_create},
    {"heic", heic_decoder_create},
    // 音频
    {"mp3", mp3_decoder_create},
    {"wav", wav_decoder_create},
    {"flac", flac_decoder_create},
    {"aac", aac_decoder_create},
    {"ogg", ogg_decoder_create},
    {"m4a", m4a_decoder_create},
    {"wma", wma_decoder_create},
    {"amr", amr_decoder_create},
    // 视频
    {"mp4", mp4_decoder_create},
    {"avi", avi_decoder_create},
    {"mov", mov_decoder_create},
    {"mkv", mkv_decoder_create},
    {"flv", flv_decoder_create},
    {"wmv", wmv_decoder_create},
    {"mpeg", mpeg_decoder_create},
    {"rmvb", rmvb_decoder_create},
    {"webm", webm_decoder_create},
    // IoT
    {"modbus_tcp", modbus_tcp_decoder_create},
    {"modbus_rtu", modbus_rtu_decoder_create},
    {"iec104", iec104_decoder_create},
    {"dnp3", dnp3_decoder_create},
    {"ethernet_ip", ethernet_ip_decoder_create},
    {"profinet", profinet_decoder_create},
    {"ethercat", ethercat_decoder_create},
    {"canopen", canopen_decoder_create},
    {"devicenet", devicenet_decoder_create},
    {"cc_link", cc_link_decoder_create},
    {"powerlink", powerlink_decoder_create},
    {"opcua", opcua_decoder_create},
    {"profibus_dp", profibus_dp_decoder_create},
    // 网络协议
    {"rdp", rdp_decoder_create},
    {"dhcp", dhcp_decoder_create},
    {"dns", dns_decoder_create},
    {"ftp", ftp_decoder_create},
    {"http", http_decoder_create},
    {"imap", imap_decoder_create},
    {"pop3", pop3_decoder_create},
    {"smb", smb_decoder_create},
    {"smtp", smtp_decoder_create},
    {"snmp", snmp_decoder_create},
    {"ssh", ssh_decoder_create},
    {"telnet", telnet_decoder_create},
    {"tftp", tftp_decoder_create},
    {"tls", tls_decoder_create},
};

static const size_t kDecoderCount =
    sizeof(kDecoders) / sizeof(kDecoders[0]);

// 确定性 PRNG (xorshift64), 避免随机输入导致测试不稳定
static uint64_t g_seed = 0x9E3779B97F4A7C15ULL;
static uint64_t next_rand(void) {
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 7;
    g_seed ^= g_seed << 17;
    return g_seed;
}

// 生命周期: create/init/get_protocol/get_metadata/destroy
TEST(DecoderRobustnessTest, BasicLifecycle) {
    for (size_t i = 0; i < kDecoderCount; i++) {
        Decoder* dec = kDecoders[i].factory();
        ASSERT_NE(dec, nullptr) << "create failed for " << kDecoders[i].name;

        EXPECT_TRUE(decoder_init(dec)) << "init failed for " << kDecoders[i].name;
        EXPECT_NE(decoder_get_protocol(dec), nullptr)
            << "get_protocol returned NULL for " << kDecoders[i].name;

        DecoderMetadata* meta = decoder_get_metadata(dec);
        EXPECT_NE(meta, nullptr) << "get_metadata returned NULL for "
                                 << kDecoders[i].name;
        if (meta) decoder_free_metadata(meta);

        decoder_destroy(dec);
    }
}

// 空输入 (0 字节): 分片 + final
TEST(DecoderRobustnessTest, EmptyInput) {
    for (size_t i = 0; i < kDecoderCount; i++) {
        Decoder* dec = kDecoders[i].factory();
        ASSERT_NE(dec, nullptr);
        ASSERT_TRUE(decoder_init(dec));

        uint8_t out[256];
        // 空分片不 final
        decoder_decode(dec, nullptr, 0, false, out, sizeof(out));
        // 空分片 final (文件结束)
        decoder_decode(dec, nullptr, 0, true, out, sizeof(out));

        DecoderMetadata* meta = decoder_get_metadata(dec);
        if (meta) decoder_free_metadata(meta);
        decoder_destroy(dec);
    }
}

// 单字节垃圾
TEST(DecoderRobustnessTest, GarbageByte) {
    uint8_t garbage = 0xFF;
    for (size_t i = 0; i < kDecoderCount; i++) {
        Decoder* dec = kDecoders[i].factory();
        ASSERT_NE(dec, nullptr);
        ASSERT_TRUE(decoder_init(dec));

        uint8_t out[256];
        decoder_decode(dec, &garbage, 1, false, out, sizeof(out));
        decoder_decode(dec, &garbage, 1, true, out, sizeof(out));

        decoder_destroy(dec);
    }
}

// 随机缓冲 (长度 0-512): 中间 reset, 末尾 final
TEST(DecoderRobustnessTest, RandomInputs) {
    const int kIters = 25;
    for (size_t i = 0; i < kDecoderCount; i++) {
        Decoder* dec = kDecoders[i].factory();
        ASSERT_NE(dec, nullptr);
        ASSERT_TRUE(decoder_init(dec));

        uint8_t buf[512];
        uint8_t out[512];
        for (int iter = 0; iter < kIters; iter++) {
            size_t len = (size_t)(next_rand() % sizeof(buf));
            for (size_t b = 0; b < len; b++) {
                buf[b] = (uint8_t)(next_rand() & 0xFF);
            }
            bool final = ((iter + 1) % 7 == 0);
            decoder_decode(dec, len ? buf : nullptr, len, final,
                           out, sizeof(out));
            if ((iter + 1) % 5 == 0) {
                decoder_reset(dec);
            }
        }
        // final 收尾, 保证所有解码器走到销毁路径
        decoder_decode(dec, nullptr, 0, true, out, sizeof(out));

        decoder_destroy(dec);
    }
}

// 元数据在脏数据之后仍可获取/释放 (不泄漏、不崩溃)
TEST(DecoderRobustnessTest, MetadataAfterGarbage) {
    uint8_t garbage[] = {0x89, 0x50, 0x4E, 0x47, 0xFF, 0x00, 0xAB, 0xCD};
    for (size_t i = 0; i < kDecoderCount; i++) {
        Decoder* dec = kDecoders[i].factory();
        ASSERT_NE(dec, nullptr);
        ASSERT_TRUE(decoder_init(dec));

        decoder_decode(dec, garbage, sizeof(garbage), false, nullptr, 0);
        decoder_decode(dec, garbage, sizeof(garbage), true, nullptr, 0);

        DecoderMetadata* meta = decoder_get_metadata(dec);
        ASSERT_NE(meta, nullptr) << "metadata NULL for " << kDecoders[i].name;
        EXPECT_NE(meta->format_name, nullptr);
        decoder_free_metadata(meta);
        decoder_destroy(dec);
    }
}
