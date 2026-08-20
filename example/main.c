#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "framework.h"
#include "decoders/decoders.h"
#include "decoder.h"
#include "memory_stats.h"
#include "language_mode.h"

// 所有支持的格式
typedef struct {
    const char* name;
    ProtocolType protocol_type;
    const char* test_data;
} FormatInfo;

// 格式信息表
static const FormatInfo format_info[] = {
    // 图片格式
    {"jpeg", PROTOCOL_JPEG, "JPEG image data - FF D8 FF E0 END"},
    {"png", PROTOCOL_PNG, "PNG image data - 89 50 4E 47 END"},
    {"gif", PROTOCOL_GIF, "GIF image data - GIF89a END"},
    {"bmp", PROTOCOL_BMP, "BMP image data - BM END"},
    {"tiff", PROTOCOL_UNKNOWN, "TIFF image data END"},
    {"webp", PROTOCOL_UNKNOWN, "WebP image data END"},
    {"svg", PROTOCOL_UNKNOWN, "SVG image data END"},
    {"ico", PROTOCOL_UNKNOWN, "ICO image data END"},
    {"heic", PROTOCOL_UNKNOWN, "HEIC image data END"},

    // 音频格式
    {"mp3", PROTOCOL_MP3, "MP3 audio data - Frame sync END"},
    {"wav", PROTOCOL_UNKNOWN, "WAV audio data - RIFF WAVE END"},
    {"flac", PROTOCOL_UNKNOWN, "FLAC audio data END"},
    {"aac", PROTOCOL_AAC, "AAC audio data - ADTS frame END"},
    {"ogg", PROTOCOL_UNKNOWN, "OGG audio data END"},
    {"m4a", PROTOCOL_UNKNOWN, "M4A audio data END"},
    {"wma", PROTOCOL_UNKNOWN, "WMA audio data END"},
    {"amr", PROTOCOL_UNKNOWN, "AMR audio data END"},

    // 视频格式
    {"mp4", PROTOCOL_UNKNOWN, "MP4 video data - ftyp END"},
    {"avi", PROTOCOL_UNKNOWN, "AVI video data - RIFF AVI END"},
    {"mov", PROTOCOL_UNKNOWN, "MOV video data - ftyp END"},
    {"mkv", PROTOCOL_UNKNOWN, "MKV video data - EBML END"},
    {"flv", PROTOCOL_UNKNOWN, "FLV video data - FLV END"},
    {"wmv", PROTOCOL_UNKNOWN, "WMV video data - ASF END"},
    {"mpeg", PROTOCOL_UNKNOWN, "MPEG video data - seq header END"},
    {"rmvb", PROTOCOL_UNKNOWN, "RMVB video data END"},
    {"webm", PROTOCOL_UNKNOWN, "WebM video data - EBML END"},
};

static const size_t num_formats = sizeof(format_info) / sizeof(format_info[0]);

// 示例协议检测函数
static ProtocolType example_detector(const uint8_t* data, size_t length) {
    if (length < 4) return PROTOCOL_UNKNOWN;

    // 检查常见魔数
    // JPEG
    if (data[0] == 0xFF && data[1] == 0xD8) return PROTOCOL_JPEG;

    // PNG
    if (length >= 8 && data[0] == 0x89 && data[1] == 0x50 &&
        data[2] == 0x4E && data[3] == 0x47 &&
        data[4] == 0x0D && data[5] == 0x0A &&
        data[6] == 0x1A && data[7] == 0x0A) return PROTOCOL_PNG;

    // GIF
    if (length >= 6 && data[0] == 'G' && data[1] == 'I' && data[2] == 'F' &&
        data[3] == '8' && (data[4] == '7' || data[4] == '9') && data[5] == 'a') return PROTOCOL_GIF;

    // BMP
    if (data[0] == 'B' && data[1] == 'M') return PROTOCOL_BMP;

    // H.264 NALU
    if (length >= 4 && data[0] == 0x00 && data[1] == 0x00 &&
        data[2] == 0x00 && data[3] == 0x01) return PROTOCOL_H264;

    // AAC ADTS
    if (length >= 2 && data[0] == 0xFF && (data[1] & 0xF0) == 0xF0) return PROTOCOL_AAC;

    // MP3帧同步（简化）
    if (length >= 2 && (data[0] == 0xFF && (data[1] & 0xE0) == 0xE0)) return PROTOCOL_MP3;

    // 检查字符串标识
    if (length >= 4) {
        if (memcmp(data, "RIFF", 4) == 0) {
            if (length >= 12 && memcmp(data + 8, "WAVE", 4) == 0) {
                // WAV
                return PROTOCOL_UNKNOWN; // 没有专门的WAV类型，使用UNKNOWN
            } else if (length >= 12 && memcmp(data + 8, "AVI ", 4) == 0) {
                // AVI
                return PROTOCOL_UNKNOWN;
            }
        } else if (memcmp(data, "ftyp", 4) == 0) {
            // MP4/MOV等
            return PROTOCOL_UNKNOWN;
        } else if (memcmp(data + 4, "ftyp", 4) == 0 && length >= 8) {
            // 有偏移的ftyp
            return PROTOCOL_UNKNOWN;
        }
    }

    return PROTOCOL_UNKNOWN;
}

// 创建测试数据包
static uint8_t* create_test_packet(const char* protocol, size_t* packet_size) {
    // 查找格式信息
    const char* test_data = "Generic media data END";

    for (size_t i = 0; i < num_formats; i++) {
        if (strcmp(format_info[i].name, protocol) == 0) {
            test_data = format_info[i].test_data;
            break;
        }
    }

    size_t size = strlen(test_data);
    uint8_t* packet = (uint8_t*)malloc(size);
    if (packet) {
        memcpy(packet, test_data, size);
        *packet_size = size;
    }

    return packet;
}

// 注册所有解码器
static void register_all_decoders(DecoderManager* manager) {
    printf("Registering decoders...\n");

    // 图片解码器
    decoder_manager_register(manager, "jpeg", jpeg_decoder_create);
    decoder_manager_register(manager, "png", png_decoder_create);
    decoder_manager_register(manager, "gif", gif_decoder_create);
    decoder_manager_register(manager, "bmp", bmp_decoder_create);
    decoder_manager_register(manager, "tiff", tiff_decoder_create);
    decoder_manager_register(manager, "webp", webp_decoder_create);
    decoder_manager_register(manager, "svg", svg_decoder_create);
    decoder_manager_register(manager, "ico", ico_decoder_create);
    decoder_manager_register(manager, "heic", heic_decoder_create);

    // 音频解码器
    decoder_manager_register(manager, "mp3", mp3_decoder_create);
    decoder_manager_register(manager, "wav", wav_decoder_create);
    decoder_manager_register(manager, "flac", flac_decoder_create);
    decoder_manager_register(manager, "aac", aac_decoder_create);
    decoder_manager_register(manager, "ogg", ogg_decoder_create);
    decoder_manager_register(manager, "m4a", m4a_decoder_create);
    decoder_manager_register(manager, "wma", wma_decoder_create);
    decoder_manager_register(manager, "amr", amr_decoder_create);

    // 视频解码器
    decoder_manager_register(manager, "mp4", mp4_decoder_create);
    decoder_manager_register(manager, "avi", avi_decoder_create);
    decoder_manager_register(manager, "mov", mov_decoder_create);
    decoder_manager_register(manager, "mkv", mkv_decoder_create);
    decoder_manager_register(manager, "flv", flv_decoder_create);
    decoder_manager_register(manager, "wmv", wmv_decoder_create);
    decoder_manager_register(manager, "mpeg", mpeg_decoder_create);
    decoder_manager_register(manager, "rmvb", rmvb_decoder_create);
    decoder_manager_register(manager, "webm", webm_decoder_create);

    printf("✓ Registered %zu decoders\n", num_formats);
}

// 主函数
int main(int argc, char* argv[]) {
    // 设置默认语言模式
    LanguageMode language_mode = LANGUAGE_MODE_ENGLISH;

    // 检查命令行参数设置语言
    if (argc > 1) {
        if (strcmp(argv[1], "--chinese") == 0 || strcmp(argv[1], "-c") == 0) {
            language_mode = LANGUAGE_MODE_CHINESE;
        } else if (strcmp(argv[1], "--english") == 0 || strcmp(argv[1], "-e") == 0) {
            language_mode = LANGUAGE_MODE_ENGLISH;
        } else if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
            printf("Usage: decoder_example [options]\n");
            printf("Options:\n");
            printf("  --english, -e    Use English output (default)\n");
            printf("  --chinese, -c    Use Chinese output\n");
            printf("  --help, -h       Show this help message\n");
            return 0;
        }
    }

    // 设置语言模式
    set_language_mode(language_mode);

    // 初始化内存统计系统
    memory_stats_init();
    memory_stats_enable_tracking(true);
    memory_stats_enable_leak_detection(true);

    if (is_english_mode()) {
        printf("=== Streaming Media Decoder Framework Demo ===\n");
        printf("=== Memory Statistics Module Enabled ===\n");
    } else {
        printf("=== 流式音视频解码框架演示 ===\n");
        printf("=== 内存统计模块已启用 ===\n");
    }
    printf("\n");

    // 打印初始内存统计
    memory_stats_print_stats();
    printf("\n");

    if (is_english_mode()) {
        printf("Supported %zu formats:\n", num_formats);
    } else {
        printf("支持 %zu 种格式:\n", num_formats);
    }

    // 打印支持的格式
    printf("  Images: ");
    for (size_t i = 0; i < 9; i++) {
        printf("%s ", format_info[i].name);
    }
    printf("\n");

    printf("  Audio: ");
    for (size_t i = 9; i < 17; i++) {
        printf("%s ", format_info[i].name);
    }
    printf("\n");

    printf("  Video: ");
    for (size_t i = 17; i < num_formats; i++) {
        printf("%s ", format_info[i].name);
    }
    printf("\n\n");

    // 1. 创建解码器管理器
    DecoderManager* manager = decoder_manager_create();
    if (!manager) {
        printf("Error: Failed to create decoder manager\n");
        return 1;
    }
    printf("✓ Created decoder manager\n");

    // 2. 注册所有解码器
    register_all_decoders(manager);

    // 3. 创建解码器框架
    DecoderFramework* framework = framework_create(manager);
    if (!framework) {
        printf("Error: Failed to create decoder framework\n");
        decoder_manager_destroy(manager);
        return 1;
    }
    printf("✓ Created decoder framework\n");

    // 4. 注册协议检测器
    framework_register_detector(framework, example_detector);
    printf("✓ Registered protocol detector\n\n");

    // 5. 测试部分格式（避免测试所有格式，节省时间）
    const char* test_protocols[] = {"jpeg", "png", "wav", "mp3", "mp4"};
    size_t num_test_protocols = sizeof(test_protocols) / sizeof(test_protocols[0]);

    printf("Starting TCP data stream simulation (testing %zu formats)...\n", num_test_protocols);
    printf("========================================\n");

    for (size_t i = 0; i < num_test_protocols; i++) {
        printf("\nTesting format: %s\n", test_protocols[i]);
        printf("----------------------------------------\n");

        // 模拟TCP分段：将数据分成3个包
        size_t total_packet_size;
        uint8_t* full_packet = create_test_packet(test_protocols[i], &total_packet_size);

        if (!full_packet) {
            printf("Error: Failed to create test packet\n");
            continue;
        }

        // 模拟3个TCP分段
        size_t segment_size = total_packet_size / 3;
        if (segment_size == 0) segment_size = 1;

        DataFrame* decoded_frame = NULL;

        for (int segment = 0; segment < 3; segment++) {
            size_t offset = segment * segment_size;
            size_t this_segment_size = segment_size;

            // 最后一个分段包含剩余数据
            if (segment == 2) {
                this_segment_size = total_packet_size - offset;
            }

            if (offset >= total_packet_size) break;

            printf("  Segment %d: %zu bytes (offset: %zu)\n",
                   segment + 1, this_segment_size, offset);

            // 处理数据包
            decoded_frame = framework_process_packet(
                framework,
                full_packet + offset,
                this_segment_size,
                PROTOCOL_UNKNOWN  // 让框架自动检测协议
            );

            if (decoded_frame) {
                printf("  ✓ Decoded successfully! Frame ID: %u, size: %zu bytes\n",
                       decoded_frame->frame_id, decoded_frame->length);
                framework_free_dataframe(decoded_frame);
                decoded_frame = NULL;
            }
        }

        free(full_packet);

        if (!decoded_frame) {
            printf("  ⚠ No complete decoded frame produced (data may be incomplete or decoder is simulated)\n");
        }
    }

    printf("\n========================================\n");
    printf("Simulation complete\n\n");

    // 6. 清理资源
    framework_destroy(framework);
    decoder_manager_destroy(manager);

    printf("✓ Freed all resources\n");

    // 打印最终内存统计
    printf("\n=== Memory Statistics Report ===\n");
    memory_stats_print_stats();
    memory_stats_print_by_category();
    memory_stats_report_leaks();

    // 关闭内存统计系统
    memory_stats_shutdown();

    printf("\n=== Demo Finished ===\n");
    printf("\nNote: Current decoders are template implementations; actual parsing logic needs to be implemented per format.\n");
    printf("Detailed implementations for each decoder are located in the src/decoders/ directory.\n");

    return 0;
}